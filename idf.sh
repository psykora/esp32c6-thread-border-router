#!/usr/bin/env bash
# Runs idf.py for examples/basic_thread_border_router with a user-local
# ESP-IDF in ~/esp. To create that installation (no root, no Docker):
#
#   export IDF_TOOLS_PATH="$HOME/esp/tools"
#   git clone --depth 1 --shallow-submodules --recurse-submodules -b v6.1.1 \
#       https://github.com/espressif/esp-idf.git ~/esp/esp-idf
#   ~/esp/esp-idf/install.sh esp32c6
#   python3 ~/esp/esp-idf/tools/idf_tools.py install cmake ninja
#
# Usage:
#   ./idf.sh set-target esp32c6            # once: creates sdkconfig from the sdkconfig.defaults* files
#   FLASH=4MB ./idf.sh set-target esp32c6  # same, for a board with 4 MB flash (default is 16 MB)
#   ./idf.sh build
#   ./idf.sh -p /dev/ttyACM0 flash monitor
#   ./idf.sh menuconfig
#
# FLASH only matters when the sdkconfig is (re)created, i.e. with set-target.
# Everything idf.py accepts is passed through. Remove ~/esp to uninstall.
set -euo pipefail

# The flash size variant lives in a separate defaults file. Naming it replaces
# the default list, so all three files have to be given.
if [ "${FLASH:-}" = "4MB" ]; then
    export SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32c6;sdkconfig.defaults.4mb"
fi

# An ESP-IDF that is already active in the shell is used as it is.
if [ -z "${IDF_PATH:-}" ]; then
    export IDF_TOOLS_PATH="$HOME/esp/tools"
    # shellcheck disable=SC1091
    . "$HOME/esp/esp-idf/export.sh" >/dev/null
fi

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

cd "$REPO/examples/basic_thread_border_router"
exec idf.py "$@"
