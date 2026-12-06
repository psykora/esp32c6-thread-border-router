/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "esp_br_web_access.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

#include "sdkconfig.h"

#include "esp_console.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lwip/ip4_addr.h"
#include "lwip/sockets.h"
#include "nvs.h"

#define ACCESS_TAG "obtr_web"
#define NVS_NAMESPACE "br_web"
#define NVS_KEY "access"
#define MAX_ADDRESSES 8
/* Every address is saved with a separating space */
#define MAX_LIST_TEXT (MAX_ADDRESSES * (IP4ADDR_STRLEN_MAX + 1))
/* A refused client may keep retrying: one line per address and minute */
#define REFUSAL_LOG_INTERVAL_US (60 * 1000 * 1000)

/* ::ffff:0.0.0.0, the form in which the server's IPv6 socket reports an IPv4 peer */
static const uint8_t s_ipv4_mapped_prefix[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};

/* The list, s_lock guards both */
static SemaphoreHandle_t s_lock;
static esp_ip4_addr_t s_addresses[MAX_ADDRESSES];
static size_t s_count;

static bool list_contains(const esp_ip4_addr_t *list, size_t count, const esp_ip4_addr_t *address)
{
    for (size_t i = 0; i < count; i++) {
        if (list[i].addr == address->addr) {
            return true;
        }
    }
    return false;
}

/** Reads the addresses of a saved list, which are separated by spaces. */
static void load_list(const char *text)
{
    char address[IP4ADDR_STRLEN_MAX];
    int used = 0;
    int read = 0;

    while (s_count < MAX_ADDRESSES && sscanf(text + used, "%15s%n", address, &read) == 1) {
        used += read;
        if (esp_netif_str_to_ip4(address, &s_addresses[s_count]) == ESP_OK) {
            s_count++;
        }
    }
}

static esp_err_t save_list(const esp_ip4_addr_t *list, size_t count)
{
    char text[MAX_LIST_TEXT + 1] = "";
    char address[IP4ADDR_STRLEN_MAX];
    nvs_handle_t nvs;
    esp_err_t error;
    size_t length = 0;

    for (size_t i = 0; i < count; i++) {
        length += snprintf(text + length, sizeof(text) - length, "%s ",
                           esp_ip4addr_ntoa(&list[i], address, sizeof(address)));
    }
    error = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (error == ESP_OK) {
        error = nvs_set_str(nvs, NVS_KEY, text);
        if (error == ESP_OK) {
            error = nvs_commit(nvs);
        }
        nvs_close(nvs);
    }
    if (error != ESP_OK) {
        ESP_LOGE(ACCESS_TAG, "Cannot save the access list (%s)", esp_err_to_name(error));
    }
    return error;
}

typedef enum {
    ALLOW_ADDRESS,
    REMOVE_ADDRESS,
    REMOVE_ALL,
} list_change_t;

/** Changes the list. The list in memory follows only when saving the new list worked. */
static esp_err_t change_list(list_change_t change, const esp_ip4_addr_t *address)
{
    esp_ip4_addr_t list[MAX_ADDRESSES];
    size_t count = 0;
    esp_err_t error = ESP_OK;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (change == ALLOW_ADDRESS && list_contains(s_addresses, s_count, address)) {
        /* Already on the list */
    } else if (change == ALLOW_ADDRESS && s_count == MAX_ADDRESSES) {
        error = ESP_ERR_NO_MEM;
    } else {
        for (size_t i = 0; change != REMOVE_ALL && i < s_count; i++) {
            if (change != REMOVE_ADDRESS || s_addresses[i].addr != address->addr) {
                list[count++] = s_addresses[i];
            }
        }
        if (change == ALLOW_ADDRESS) {
            list[count++] = *address;
        } else if (change == REMOVE_ADDRESS && count == s_count) {
            error = ESP_ERR_NOT_FOUND;
        }
        if (error == ESP_OK) {
            error = save_list(list, count);
            if (error == ESP_OK) {
                memcpy(s_addresses, list, count * sizeof(list[0]));
                s_count = count;
            }
        }
    }
    xSemaphoreGive(s_lock);
    return error;
}

/**
 * Writes the address of the peer of a connection to text, and to address when
 * the peer has an IPv4 address.
 */
static bool peer_address(int sockfd, char *text, size_t text_size, esp_ip4_addr_t *address)
{
    struct sockaddr_storage peer;
    socklen_t peer_len = sizeof(peer);
    const uint8_t *ipv6 = NULL;

    memset(text, 0, text_size);
    if (getpeername(sockfd, (struct sockaddr *)&peer, &peer_len) != 0) {
        strlcpy(text, "unknown", text_size);
        return false;
    }
    if (peer.ss_family == AF_INET) {
        memcpy(&address->addr, &((struct sockaddr_in *)&peer)->sin_addr, sizeof(address->addr));
        inet_ntop(AF_INET, &address->addr, text, text_size);
        return true;
    }
    if (peer.ss_family != AF_INET6) {
        strlcpy(text, "unknown", text_size);
        return false;
    }
    ipv6 = ((struct sockaddr_in6 *)&peer)->sin6_addr.s6_addr;
    /* IPv4 clients of the server's IPv6 socket appear as ::ffff:a.b.c.d */
    if (memcmp(ipv6, s_ipv4_mapped_prefix, sizeof(s_ipv4_mapped_prefix)) == 0) {
        memcpy(&address->addr, ipv6 + sizeof(s_ipv4_mapped_prefix), sizeof(address->addr));
        inet_ntop(AF_INET, &address->addr, text, text_size);
        return true;
    }
    inet_ntop(AF_INET6, ipv6, text, text_size);
    return false;
}

static void log_refusal(const char *peer)
{
    static char s_last_peer[INET6_ADDRSTRLEN];
    static int64_t s_last_time;
    int64_t now = esp_timer_get_time();

    /* A refused client may keep retrying: one line per address and minute. */
    if (strcmp(peer, s_last_peer) != 0 || now - s_last_time > REFUSAL_LOG_INTERVAL_US) {
        ESP_LOGW(ACCESS_TAG, "Refused %s: not on the access list", peer);
        strlcpy(s_last_peer, peer, sizeof(s_last_peer));
        s_last_time = now;
    }
}

esp_err_t esp_br_web_access_open_fn(httpd_handle_t server, int sockfd)
{
    char peer[INET6_ADDRSTRLEN] = "";
    esp_ip4_addr_t address = {0};
    bool allowed = true;

    (void)server;
    /* Nobody called esp_br_web_access_init(): no list, as before there was one. */
    if (s_lock == NULL) {
        return ESP_OK;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_count > 0) {
        allowed = peer_address(sockfd, peer, sizeof(peer), &address) && list_contains(s_addresses, s_count, &address);
    }
    xSemaphoreGive(s_lock);
    if (!allowed) {
        log_refusal(peer);
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

/** Prints the list, one address per line, or a line that says it is empty. */
static void print_list(void)
{
    char address[IP4ADDR_STRLEN_MAX];

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_count == 0) {
        printf("No addresses: the web server answers everyone\n");
    }
    for (size_t i = 0; i < s_count; i++) {
        printf("%s\n", esp_ip4addr_ntoa(&s_addresses[i], address, sizeof(address)));
    }
    xSemaphoreGive(s_lock);
}

/** The `web` command of the console. */
static int process_web_cmd(int argc, char **argv)
{
    esp_ip4_addr_t address;
    esp_err_t error = ESP_OK;

    if (argc == 2 && strcmp(argv[1], "clear") == 0) {
        error = change_list(REMOVE_ALL, NULL);
    } else if (argc == 3 && (strcmp(argv[1], "allow") == 0 || strcmp(argv[1], "remove") == 0)) {
        if (esp_netif_str_to_ip4(argv[2], &address) != ESP_OK) {
            printf("%s is not an IPv4 address\n", argv[2]);
            return 1;
        }
        error = change_list(strcmp(argv[1], "allow") == 0 ? ALLOW_ADDRESS : REMOVE_ADDRESS, &address);
    } else if (argc != 1) {
        printf("Usage: web [allow <ipv4> | remove <ipv4> | clear]\n");
        return 1;
    }

    if (error == ESP_ERR_NOT_FOUND) {
        printf("%s is not on the list\n", argv[2]);
    } else if (error == ESP_ERR_NO_MEM) {
        printf("The list is full: %d addresses\n", MAX_ADDRESSES);
    } else if (error != ESP_OK) {
        printf("Cannot change the list (%s)\n", esp_err_to_name(error));
    }
    if (error != ESP_OK) {
        return 1;
    }
    print_list();
    return 0;
}

static void register_console_command(void)
{
    const esp_console_cmd_t command = {
        .command = "web",
        .help = "Show which addresses may use the web server, or change the list",
        .hint = "[allow <ipv4> | remove <ipv4> | clear]",
        .func = process_web_cmd,
    };
    esp_err_t error = esp_console_cmd_register(&command);

    if (error != ESP_OK) {
        ESP_LOGW(ACCESS_TAG, "Cannot add the web command to the console (%s)", esp_err_to_name(error));
    }
}

void esp_br_web_access_init(void)
{
    nvs_handle_t nvs;
    esp_err_t error;

    if (s_lock != NULL) {
        return;
    }
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        ESP_LOGE(ACCESS_TAG, "Out of memory for the access list of the web server");
        return;
    }
    /* Not found is the normal state: no list has been saved yet. */
    error = nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs);
    if (error == ESP_OK) {
        char text[MAX_LIST_TEXT + 1];
        size_t length = sizeof(text);

        error = nvs_get_str(nvs, NVS_KEY, text, &length);
        nvs_close(nvs);
        if (error == ESP_OK) {
            load_list(text);
        }
    }
    if (error != ESP_OK && error != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(ACCESS_TAG, "Cannot read the access list (%s)", esp_err_to_name(error));
    }
    if (s_count > 0) {
        ESP_LOGI(ACCESS_TAG, "The web server answers only the %u address(es) on its access list", (unsigned)s_count);
    }
    register_console_command();
}
