# ESP32-C6 Thread Border Router (single chip)

Firmware that turns an ESP32-C6 into a complete [Thread](https://threadgroup.org/What-is-Thread)
border router. The C6 has both Wi-Fi and an IEEE 802.15.4 radio, so no Radio
Co-Processor (RCP) is needed. This is the upstream [Basic Thread Border Router
example](README.md) built with the C6's native radio, Wi-Fi as the backbone link
and software coexistence arbitrating between the two.

Intended use: a border router for Home Assistant and Matter-over-Thread devices.

## Status

| | |
| --- | --- |
| ESP-IDF | v6.1.1 |
| Hardware tested | ESP32-C6 (QFN40) with 16 MB flash, console over USB Serial/JTAG |
| Verified on hardware | Boot, Wi-Fi provisioning over serial, automatic start as Thread leader, web UI and REST API, the REST calls Home Assistant makes during setup, Home Assistant listing the border router across a router (OpenWrt), the access list of the web server |
| Not tested | UART console, boards with 4 MB flash, flashing the complete image on a device, joining an existing Thread network, Home Assistant on one network with the device, commissioning a Thread device from Home Assistant |

Wi-Fi and Thread share one antenna and are arbitrated in software, which costs
throughput compared with a two-chip design. See the notes of the ESP-IDF
[ot_br example](https://github.com/espressif/esp-idf/tree/master/examples/openthread/ot_br).

## How it behaves

- **Boot:** connects to the Wi-Fi stored in NVS and starts the Thread network.
  Without stored credentials it stays at the console and prints a hint instead
  of retrying forever.
- **Thread network:** if it has none yet, it forms a new one named
  `ESP-BR-<last two bytes of the MAC>` with a random network key, PSKc and PAN
  ID, and typically becomes its leader. The network is kept across reboots.
- **Web UI and REST API** at `http://<ip>/`, also reachable as
  `http://esp-ot-br.local` through mDNS. Home Assistant uses the REST API.
  Everyone who can reach port 80 can use it, unless an access list is set
  (step 5 of the quick start).
- **Console and OpenThread CLI** on the USB Serial/JTAG port at 115200 baud.
  OpenThread commands take the `ot` prefix. The device's own commands, such as
  `web` and `restart`, take none.

## Quick start

### 1. Get the firmware

Prebuilt firmware is attached to every run of the [firmware workflow] and
published on the Releases page, in two variants that differ only in the
configured flash size:

- `esp_ot_br-esp32c6-16mb-…`: boards with 16 MB flash
- `esp_ot_br-esp32c6-4mb-…`: boards with 4 MB flash (also runs on larger chips)

Each variant comes as `-full.bin`, one complete image, and as a `.zip` with the
individual images. To build the firmware yourself, see
[Building from source](#building-from-source).

### 2. Flash

`PORT` is the board's USB Serial/JTAG port (`/dev/ttyACM0` on Linux).
`esptool.py` comes with ESP-IDF or with `pip install esptool`.

**New board, or starting over.** The complete image (bootloader, partition
table, application, web UI) goes to offset `0x0`:

```
esptool.py --chip esp32c6 -p PORT write_flash 0x0 esp_ot_br-esp32c6-16mb-full.bin
```

It covers the whole firmware area and thereby erases the stored settings: Wi-Fi
credentials and Thread network are gone, and step 3 follows. In Chrome or Edge,
the browser flasher <https://espressif.github.io/esptool-js/> programs the same
file and offers a console tab.

**Updating a configured board.** The individual images leave the settings
intact. Unpack the zip and flash them together:

```
unzip esp_ot_br-esp32c6-16mb.zip && cd esp_ot_br-esp32c6-16mb
esptool.py --chip esp32c6 -p PORT write_flash @flash_args
```

`idf.py flash` from a source build does the same.

### 3. Connect to Wi-Fi (once)

Open a console at 115200 baud and enter the credentials of your Wi-Fi:

```
> ot wifi connect -s <ssid> -p <psk>
ssid: <ssid>
psk: <psk>
wifi sta is connected successfully
Done
```

The credentials are stored in NVS. Power-cycle the device: from now on every
boot connects to Wi-Fi and brings up Thread by itself. The IP address is shown
in the boot log (`example_netif_sta ip: ...`).

Until then Thread is down (`ot state` answers `disabled`). That is expected.

### 4. Home Assistant

Home Assistant has to be able to reach the device on TCP port 80.

1. **Settings → Devices & services → Add integration → OpenThread Border
   Router**, enter `http://<device-ip>` as the URL.
2. Open the Thread panel (**Settings → Connectivity → Thread**). The device's
   network is now listed with its credentials and, if it is the only one,
   becomes the preferred network. Home Assistant adopts the network the border
   router is already running. It only creates or applies one when the router
   has none.
3. Give your phone the Thread credentials: on iOS from the Thread panel with
   **Send credentials to phone**, on Android in the Companion app under
   **Settings → Companion app → Troubleshooting → Sync Thread credentials**.
4. Commission Matter devices with the Home Assistant app.

A network that shows *"No border routers were found. Check your border router
is configured correctly or reset it to factory settings."* means that Home
Assistant reaches the device, it shows the network name, but has not received
the device's mDNS announcement. On one network the cause is on Home
Assistant's side; across a router an mDNS reflector is needed. See
[Home Assistant and the network](HOME_ASSISTANT_NETWORK.md). Do not use
**Reset border router** for this: it creates a new Thread network.

Also see the upstream [Home Assistant codelab](../../docs/en/codelab/home_assistant.rst).

### 5. Limit who can use the web interface

The web UI and REST API have no login. Everyone who can reach the device on
port 80 can read the Thread credentials and change or erase the Thread
network (see [Security notes](#security-notes)). An access list closes the
connection of every address that is not on it, before the device reads the
request. Put the IPv4 addresses of Home Assistant's host and of the computer
you administer from on it:

```
> web allow 192.168.1.10
192.168.1.10
> web allow 192.168.1.20
192.168.1.10
192.168.1.20
> web
192.168.1.10
192.168.1.20
```

- It takes effect at once. Up to eight addresses fit. `web` is a command of
  the console itself, like `restart`: it takes no `ot` prefix, and `help web`
  shows its syntax.
- IPv6 connections are refused while the list has addresses, the ones to the
  device's Thread addresses included. The list holds IPv4 addresses only, so
  Home Assistant has to be entered as `http://<device-ipv4>`.
- The device logs a refused address once a minute:
  `obtr_web: Refused 192.168.1.30: not on the access list`. It is the address
  the device sees: a router that translates addresses on the way lets every
  client behind it appear as one address.
- `web remove <ipv4>` removes one address, `web clear` removes all of them.
  The web server then answers everyone again.
- The list is stored in NVS like the Wi-Fi credentials and survives updates
  and reboots.

### Joining an existing Thread network

If there is already a Thread network (Apple, Google, an IKEA hub, ...), the
border router should join it instead of running its own:

1. Import the credentials of that network into Home Assistant from your phone
   (Thread panel → **Send credentials to Home Assistant**, then
   **Make preferred network**).
2. Put the same network on the border router, either in the web UI
   (**Network → Join**) or with the OpenThread CLI:

   ```
   ot thread stop
   ot dataset networkkey <32 hex digits>
   ot dataset networkname <name>
   ot dataset extpanid <16 hex digits>
   ot dataset panid <decimal>
   ot dataset channel <11-26>
   ot dataset commit active
   ot thread start
   ```

## Building from source

### Toolchain

Any working ESP-IDF v6.1.1 installation will do. To keep everything in the home
directory, without root or Docker (about 4.5 GB under `~/esp`):

```
export IDF_TOOLS_PATH="$HOME/esp/tools"
git clone --depth 1 --shallow-submodules --recurse-submodules -b v6.1.1 \
    https://github.com/espressif/esp-idf.git ~/esp/esp-idf
~/esp/esp-idf/install.sh esp32c6
python3 ~/esp/esp-idf/tools/idf_tools.py install cmake ninja
```

Remove `~/esp` to uninstall.

### Build, flash, monitor

`idf.sh` in the repository root runs `idf.py` for this example with the above
installation. It uses the ESP-IDF of the current shell if one is active.

```
./idf.sh set-target esp32c6                  # once: creates sdkconfig from the sdkconfig.defaults* files
./idf.sh build
./idf.sh -p /dev/ttyACM0 flash monitor       # exit the monitor with Ctrl+]
./idf.sh menuconfig
```

`idf.py -p PORT build flash monitor` inside `examples/basic_thread_border_router`
works as well. Everything is configured by `sdkconfig.defaults` (upstream) and
`sdkconfig.defaults.esp32c6` (this variant):

| Option | Value | Effect |
| --- | --- | --- |
| `OPENTHREAD_RADIO_NATIVE` | on | use the C6's own 802.15.4 radio |
| `ESP_COEX_SW_COEXIST_ENABLE` | on | share the radio between Wi-Fi and Thread |
| `OPENTHREAD_BR_AUTO_START` | on | connect to the stored Wi-Fi and start Thread on boot |
| `OPENTHREAD_BR_START_WEB` | on | web UI and REST API (default of upstream) |
| `EXAMPLE_WIFI_SSID`, `EXAMPLE_WIFI_PASSWORD` | empty | no credentials in the firmware |
| `OPENTHREAD_CONSOLE_TYPE` | USB Serial/JTAG | console and OpenThread CLI |

### Flash size

16 MB is the default. For a board with 4 MB, add `sdkconfig.defaults.4mb` when
the `sdkconfig` is created:

```
FLASH=4MB ./idf.sh set-target esp32c6
```

Without `idf.sh`: `idf.py -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.esp32c6;sdkconfig.defaults.4mb" set-target esp32c6`.
Both variants use the upstream 4 MB partition layout.

### Console on the UART port instead

Boards with a USB-to-UART bridge can use it for the console: set
`CONFIG_ESP_CONSOLE_UART_DEFAULT=y` and `CONFIG_OPENTHREAD_CONSOLE_TYPE_UART=y`
in `sdkconfig.defaults.esp32c6` (or in `menuconfig`).

## Day-to-day

| Task | Command |
| --- | --- |
| Thread role, channel, network name | `ot state`, `ot channel`, `ot networkname` |
| Devices on the mesh | `ot router table`, or the web UI |
| Wi-Fi status | `ot wifi state` |
| Stored Wi-Fi credentials | `ot wifi config` (prints the password) |
| Thread credentials | `ot dataset active -x` (prints the network key) |
| Who may use the web interface | `web` |
| List of commands | `ot` |

All OpenThread commands are described in the [OpenThread CLI reference](https://openthread.io/reference/cli/commands).

- **Other Wi-Fi network:** `ot wifi config clear`, power-cycle, `ot wifi connect ...` again.
- **New Thread network, same Wi-Fi:** `curl -X DELETE http://<device-ip>/node`.
  The device erases its Thread state, reboots and forms a new network. *(read
  from the code, not tested)*
- **Back to a fresh device:** flash the complete image, or run
  `idf.py -p PORT erase-flash`, then start at step 3.

## Network requirements

Home Assistant and the border router do not have to be in the same network, but
three paths have to work:

- **Home Assistant → device, TCP port 80.** Home Assistant always connects to
  the border router. The device never has to connect to Home Assistant.
- **The device's mDNS → Home Assistant.** The Thread panel lists the border
  router only once its announcement has reached Home Assistant. mDNS is
  multicast and stays on its own network.
- **IPv6 from Home Assistant to the Thread devices.** Matter-over-Thread devices
  are reached over IPv6 through the border router. There is no IPv4 path to
  them.

On one network nothing has to be configured (not tested with this firmware).
Across a router, for example between an IoT VLAN and a LAN VLAN, each path
needs something enabled: ICMPv6 accepted by the router on the device's
network, routes to the Thread prefixes, the router announcing itself as IPv6
gateway on Home Assistant's network, an mDNS reflector, and UDP 5353 allowed
to Home Assistant. [Home Assistant and the network](HOME_ASSISTANT_NETWORK.md)
lists each with its symptom and a check, with OpenWrt and NixOS examples.

The device's Wi-Fi network needs IPv6 from the router. Without it the device
falls back to self-generated prefixes, which nothing outside that network can
reach.

**Put the device on a network you trust** (see [Security notes](#security-notes)).

## Security notes

Checked against a running device on 2026-12-05 and 2026-12-06, plus reading the
upstream code involved. Not an exhaustive audit.

**No credentials in the firmware.** The Wi-Fi SSID and password are empty in
the build (the workflow fails otherwise) and are entered over serial. The
Thread network key, PSKc and extended PAN ID are generated randomly on first
start.

**The Wi-Fi network is the trust boundary.** The device authenticates nobody:

| Exposure | From the Wi-Fi network |
| --- | --- |
| Web UI and REST API, TCP 80 | Read the Thread dataset including the network key and PSKc, the topology and diagnostics. Join or form a network, add or remove prefixes and addresses. `DELETE /node` erases the Thread state and reboots the device. |
| DNS-SD, UDP 53 | Read-only service discovery for the Thread devices |
| Thread management (CoAP), UDP 61631 | Answers "pings" only. Management requests from the LAN are rejected by OpenThread. |
| Border Agent, UDP 49191 | Not reachable over IPv4 from the Wi-Fi side |

Home Assistant depends on the first row. Two things limit it:

- **An access list** (step 5 of the quick start) makes the web server answer
  only the listed IPv4 addresses and close every other connection before
  reading the request, IPv6 connections included. It covers the web UI, the
  REST API and the device's Thread side alike. Without a list the web server
  answers everyone, as upstream's does.
- **The network:** keep the device on one whose members you trust, for
  example an IoT network that cannot reach your other networks.

`CONFIG_OPENTHREAD_BR_START_WEB=n` turns the web server off, at the cost of
the web UI and the Home Assistant integration. The access list does not
affect the other rows of the table.

**Physical access is full access.** The console has no authentication, the
flash is not encrypted, and download mode and JTAG are enabled: development
board defaults, as upstream.

**Dependencies.** The registry components (`mdns`, `esp_ot_cli_extension`,
`esp_rcp_update`, ...) resolve to the newest matching release at build time, as
upstream intends. The artifacts include `dependencies.lock` with the exact
versions and hashes. The OpenThread core is compiled from source; ESP-IDF
ships its border-router glue as a prebuilt library.

**One trap in the web UI:** its *Form Network* dialog comes prefilled with the
example key `00112233445566778899aabbccddeeff`. Replace it. Home Assistant
warns about networks using that key.

## Troubleshooting

- **`Unrecognized command`**: OpenThread commands need the `ot` prefix.
- **No `esp32c6>` prompt**: use the USB Serial/JTAG port, not the UART bridge.
- **`Command invalid because WiFi is reconnecting!`** after a failed
  `ot wifi connect`: the device rejects further attempts until it is
  power-cycled.
- **Boot loop with `Rebooting ... to try again`**: the stored Wi-Fi
  credentials are wrong. Run `ot wifi config clear` while it tries to connect,
  power-cycle and connect again, or erase the flash.
- **`Could not open ... busy or doesn't exist`** when flashing: a monitor holds
  the port, or the device is rebooting. Close the monitor and retry.
- **`esp-ot-br.local` does not resolve**: mDNS is link-local. Use the IP
  address.
- **Wi-Fi credentials are gone after flashing**: the complete image was used.
  For updates use the individual images, see step 2 of the quick start.
- **Home Assistant cannot connect**: the URL has to be `http://<device-ip>`
  and port 80 has to be reachable from Home Assistant. With an access list,
  Home Assistant's IPv4 address has to be on it.
- **The web interface does not open, or Home Assistant cannot connect, and
  the console shows `httpd: error accepting new connection`**: the device
  refuses the connection because the address is not on the access list. The
  line `obtr_web: Refused <address>: not on the access list` names the
  address, once a minute. Add it with `web allow <ipv4>`, or remove the list
  with `web clear`. The address shown is the one the device sees.
- **Home Assistant shows "No border routers were found" under the network
  name**: it reaches the device but has not received the device's mDNS
  announcement. On one network, allow incoming UDP 5353 on Home Assistant's
  host and run containers on the host's network. Across a router an mDNS
  reflector is required, see
  [Home Assistant and the network](HOME_ASSISTANT_NETWORK.md).
- **IPv6 to the device fails with "No route to host" while IPv4 works**: the
  router cannot resolve the device over IPv6. Let it accept ICMPv6 on the
  device's network.
- **The device has an IPv6 address but no DHCPv6 lease**: expected. It
  configures the address from the router's advertisement.
- **Thread devices commission but stay unavailable in Home Assistant**: check
  the IPv6 path from Home Assistant to the Thread devices; the linked document
  has a check for it.

## Continuous integration and releases

[`.github/workflows/esp32c6-firmware.yml`](../../.github/workflows/esp32c6-firmware.yml)
builds both flash sizes with ESP-IDF v6.1.1 in Espressif's `espressif/idf`
container on every push to `main` and on pull requests. The complete image, the
individual images, the `sdkconfig` and the resolved component versions are
attached to the workflow run. Pushing a `v*` tag publishes a GitHub Release:

```
git tag v1.0.0
git push origin v1.0.0
```

The ESP-IDF version is set in the workflow, in `idf.sh` and above. Keep the
three in sync.

## Differences from upstream

Four code changes. Three make the example work on a single chip, one adds an
access list to the web server:

1. `main/esp_ot_config.h`: radio configuration for
   `CONFIG_OPENTHREAD_RADIO_NATIVE`. Upstream only had the UART and SPI RCP.
2. `main/esp_ot_br.c`: one more eventfd for the native radio driver, as in the
   ESP-IDF `ot_br` example. Without it the border router initialization aborts
   right after Wi-Fi connects (`Failed to create discovery delegate eventfd`)
   and the device boot-loops.
3. `examples/common/thread_border_router/src/border_router_launch.c`: without
   any Wi-Fi credentials, wait at the console instead of rebooting in a loop.
4. `components/esp_ot_br_server/src/esp_br_web_access.c` with its header in
   `private_include/`: the access list of the web server and the `web`
   console command. Three lines in `esp_br_web.c` load it and hand it the
   new connections, and the component requires `console` for the command.
   Upstream's web server answers everyone.

The rest is `sdkconfig.defaults.esp32c6`, `idf.sh`, this file,
`HOME_ASSISTANT_NETWORK.md`, the workflow, and an `if:` on Espressif's internal
workflows so they are skipped on copies of the repository.

To pick up upstream changes:

```
git remote add upstream https://github.com/espressif/esp-thread-br.git
git fetch upstream
git merge upstream/main
```

[firmware workflow]: ../../.github/workflows/esp32c6-firmware.yml
