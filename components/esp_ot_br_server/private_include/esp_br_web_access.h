/*
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Load the access list of the web server and add the `web` console command.
 *
 * Call it before the web server can start and before the console starts, so
 * that the command is there from the first prompt. Calling it again has no
 * effect. Without an access list the web server answers everyone.
 */
void esp_br_web_access_init(void);

/**
 * @brief Session opening callback of the web server: closes the connections of
 *        addresses that are not on the access list, before reading the request.
 *
 * @param[in] server The web server
 * @param[in] sockfd The socket of the new connection
 *
 * @return ESP_OK when the connection may use the web server, any other value closes it
 */
esp_err_t esp_br_web_access_open_fn(httpd_handle_t server, int sockfd);

#ifdef __cplusplus
}
#endif
