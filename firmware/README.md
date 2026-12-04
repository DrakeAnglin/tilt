# Firmware

## [blinds_matter](blinds_matter): the controller
ESP32-C6, ESP-IDF v5.5 + esp-matter. One controller drives up to 3 blinds.

- **Network:** Thread only, to the [Tilt Hub](tilt_hub/README.md) (`main/hub_link.h`); no Wi-Fi
  ([ADR 0003](../docs/adr/0003-thread-only-tilt-hub.md)). The app's secured commands come through the hub, or over
  Bluetooth at first setup; Apple Home sees the blinds through the hub. The link's chip calls (socket, OpenThread,
  Matter, firmware flash) are in `main/hub_chip.h`, so every decision in `hub_link.h` is tested on the Mac. The same
  goes for the blinds task's pass (`main/blinds_pass.h`, with Matter behind `HomeChip`) and the request letters
  (`main/letters.h`).
- **Searching:** with the hub gone, Thread runs as usual for 2 minutes, then goes off (radio too) with a short try at
  each step: every 1, then 5, then 15 minutes at most, and at once after a motor start, a Manual move or input power
  connected. The rule is `main/hub_search.h`; a status push the hub does not answer slows down the same way.
- **Per port:** IN1 / IN2 to the DRV8833 in the tilter, EN wakes the driver and the angle sensor, angle = AS5600 PWM
  output read by a capture timer (`main/pwmin.h`).
- **Motion** (`main/motion.h`, `main/tilter.h`): soft start, stops early by what each blind coasts, stops on a stall, blinds can move at
  the same time, and can follow a blind that is turned by hand.
- **Battery** (`main/power.h`): sleeps between check-ins with the hub; Battery level, Low and Critical battery, and the 3.35 V Motor
  cut-off (`main/config.h`). Schedules run from the controller.

### First flash (over USB, on the bench)
Flash the ESP32-C6 before it goes on the PCB: in the box there is no room for a cable. Needs ESP-IDF in `~/esp/esp-idf`
and esp-matter in `~/esp/esp-matter`. No secrets are built in: set it up from the app over Bluetooth.

```bash
firmware/blinds_matter/build.sh -p <USB port> flash monitor
```

**A v3 board** (the hand-solder board of `docs/pcb-v3-concept.md`) is told so once, at its first flash:

```bash
firmware/blinds_matter/build.sh -DTILT_BOARD=3 -p <USB port> flash monitor
```

The controller keeps "v3" in its storage, so every later update (the same release file as for a v2.2 board) leaves it
a v3, and so does a factory reset. There is one firmware and one release file for both boards. A board that was
never told is a v2.2. Do not skip this on a v3 board: by v2.2's rules its sensors stay switched on and drain the cell.
CMake remembers the flag in the build folder: pass `-DTILT_BOARD=0` before flashing a v2.2 board from the same folder.
A v2.2 board marked v3 by mistake is put back with `-DTILT_BOARD=2`.

### Updates
From the app: a room's settings show "Update to …" when a newer firmware is published. Release files are signed and
live on this repo's GitHub releases.

### For developers
- **Publish a release:** [docs/developer/firmware-release.md](../docs/developer/firmware-release.md).
- **Update from the Mac:** build, sign and send through the hub. A firmware that cannot reach the hub rolls back by
  itself.

  ```bash
  tools/flash.sh <controller id> <hub address>
  ```
  `$TILT_HUB` can hold the hub's address instead.
- **Test tools:** talk to the Tilt Hub, and through it to a controller, from the Mac with `tools/blinds_client.py`.
  Mac tests of the logic and, on a stand-in board, of the controller's own code: `tools/firmware_tests.sh`.

## [tilt_hub](tilt_hub): the Tilt Hub
ESP32-C6 on a USB wall plug: Matter bridge on Wi-Fi for Apple Home, its own Thread network for the controllers,
firmware updates, backups and finding new controllers. See its [README](tilt_hub/README.md).
Mac tests of its rules and, on the same stand-in board, of its own code (`test/hub_board_test.cpp`: storage, Pairing,
sealed commands, push alerts, Apple Home, the link to the controllers, updates, backups, the care round, what the app
asks, the status light and the BOOT button):
`tools/firmware_tests.sh`.

## [as5600_setup](as5600_setup): sensor bench tool
Switches a new AS5600 from analog to PWM output, burned once over I2C, before it goes into a tilter. Runs on a spare
ESP32-C6 over USB serial (115200). Wiring and keys are at the top of
[`as5600_setup.ino`](as5600_setup/as5600_setup.ino): VCC to 3V3, GND, SDA to GPIO6, SCL to GPIO7, OUT to GPIO5, the
magnet over the chip. Press `t` to try PWM, `w` to watch the angle, then `B` to burn (once per sensor; type YES).
