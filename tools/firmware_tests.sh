#!/bin/sh
# Run the firmware's tests on the Mac (no hardware, no ESP-IDF):
#   firmware/blinds_matter/test/logic_test.cpp   the controller's logic
#   firmware/blinds_matter/test/ota_test.cpp     a firmware file through the hub, with files signed by
#                                                tools/release_firmware.py with a throwaway key (needs python3, openssl)
#   firmware/tilt_hub/test/hub_test.cpp          the Tilt Hub's people rules and update-file checks (needs mbedtls: see below)
#   firmware/blinds_matter/test/link_test.cpp    the hub link both firmwares share
#   firmware/tilt_hub/test/ctrl_link_test.cpp    the hub's link to one controller
#   firmware/blinds_matter/test/pair_test.cpp    the key exchange in Pairing both firmwares share (needs mbedtls)
#   firmware/blinds_matter/test/controller_test.cpp  the controller's own code on a stand-in board (test/host_esp)
#   firmware/tilt_hub/test/hub_board_test.cpp    the Tilt Hub's own code on the stand-in board (test/host_esp; needs cJSON)
#   (the two link tests use firmware/blinds_matter/test/host_mbedtls, a stand-in for mbedtls)
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
cd "$ROOT/firmware/blinds_matter/test"
c++ -std=c++17 -Wall -Wextra -O1 -o "$OUT/logic_test" logic_test.cpp
"$OUT/logic_test"
python3 make_ota_files.py "$OUT"
c++ -std=c++17 -Wall -Wextra -O1 -o "$OUT/ota_test" ota_test.cpp
"$OUT/ota_test" "$OUT"
c++ -std=c++17 -Wall -Wextra -O1 -I host_mbedtls -o "$OUT/link_test" link_test.cpp
"$OUT/link_test"
c++ -std=c++17 -Wall -Wextra -O1 -pthread -I host_mbedtls -I ../main -o "$OUT/ctrl_link_test" ../../tilt_hub/test/ctrl_link_test.cpp
"$OUT/ctrl_link_test"

# The hub test checks real signatures, with mbedtls (the library the firmware uses): ESP-IDF's copy first, built
# here (the exact code on the chip), else a system mbedtls 3 (CI: apt-get install libmbedtls-dev). tools/host_mbedtls.py.
cd "$ROOT/firmware/tilt_hub/test"
HUB_INC="-I../main -I../../blinds_matter/main"
python3 ../../../tools/host_mbedtls.py "$OUT"
# shellcheck disable=SC2086
c++ -std=c++17 -Wall -Wextra -O1 $HUB_INC -o "$OUT/hub_test" hub_test.cpp @"$OUT/mbedtls.args"
"$OUT/hub_test"
c++ -std=c++17 -Wall -Wextra -O1 $HUB_INC -o "$OUT/pair_test" ../../blinds_matter/test/pair_test.cpp @"$OUT/mbedtls.args"
"$OUT/pair_test" ../../blinds_matter/test/wire/link.json
c++ -std=c++17 -Wall -Wextra -O1 -pthread -DTILT_DEVLOG=1 -I ../../blinds_matter/test/host_esp -I ../../blinds_matter/main -I ../main -o "$OUT/controller_test" ../../blinds_matter/test/controller_test.cpp @"$OUT/mbedtls.args"
"$OUT/controller_test"
python3 ../../../tools/host_cjson.py "$OUT"
# shellcheck disable=SC2086
c++ -std=c++17 -Wall -Wextra -O1 -pthread -I host_esp -I ../../blinds_matter/test/host_esp $HUB_INC -o "$OUT/hub_board_test" hub_board_test.cpp @"$OUT/cjson.args" @"$OUT/mbedtls.args"
"$OUT/hub_board_test" ../../blinds_matter/test/wire/link.json
