#!/bin/bash
# Board / USB mode switching script for the Midori project
# Usage: ./switch_board.sh [freenove|m5stack|m5stack_tab5|m5stack_corep4x|m5stack_corep4x_c6|crowpanel] [host|serial|midi_device]

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

usage() {
    cat <<'EOF'
Usage: ./switch_board.sh <board> [usb-mode]

Boards:
  freenove      - Freenove ESP32-S3 (Octal PSRAM)
  m5stack       - M5Stack CoreS3 SE (Quad PSRAM)
  m5stack_tab5  - M5Stack Tab5 (ESP32-P4, 1280x720, USB-A host)
  m5stack_corep4x - M5Stack CoreP4X (ESP32-P4 v3, 480x480, USB-A host)
  m5stack_corep4x_c6 - CoreP4X with the Stamp-AddOn C6 (ESP32-C6) fitted:
                  adds BLE-MIDI through the C6 (ESP-Hosted over SDIO)
  crowpanel     - Elecrow CrowPanel Advanced 7" (ESP32-P4, 1024x600)

USB modes (what the USB device-capable port is used for):
  host          - USB-MIDI host; console on UART            [default: freenove, m5stack, crowpanel]
  serial        - USB-Serial/JTAG console (flash + JTAG)   [default: m5stack_corep4x]
  midi_device   - USB-MIDI device via TinyUSB (CDC + MIDI)  [default: m5stack_tab5]

Notes:
  * Freenove / CoreS3 have a single USB connector and one USB PHY, so
    'serial' and 'midi_device' disable the USB-MIDI host in that build.
  * Tab5's USB-A port is always a USB-MIDI host; the mode only selects what
    the USB-C port does. The same goes for the CoreP4X, where the mode is
    about its "Debug" USB-C.
  * m5stack_corep4x_c6 needs the Stamp-AddOn C6: ESP-Hosted aborts at boot
    when the C6 does not answer, so use plain m5stack_corep4x without it.
  * In 'midi_device' mode USB-Serial/JTAG is disconnected: flashing needs
    download mode (hold BOOT, tap RESET) and JTAG debugging is unavailable.
  * CrowPanel flashes and logs over its CH343 UART bridge ("UART" USB-C) in
    every mode, so the console never moves to USB there. 'serial' is not
    available: the P4's USB-Serial/JTAG is not brought out to a connector.

Examples:
  ./switch_board.sh m5stack                 # CoreS3 as USB-MIDI host
  ./switch_board.sh m5stack serial          # CoreS3 with USB serial console
  ./switch_board.sh m5stack midi_device     # CoreS3 as a USB-MIDI instrument
  ./switch_board.sh freenove midi_device    # Freenove as a USB-MIDI instrument
  ./switch_board.sh m5stack_tab5 serial     # Tab5 with USB-C serial console
  ./switch_board.sh m5stack_corep4x         # CoreP4X: USB-A host, console on Debug USB-C
  ./switch_board.sh m5stack_corep4x_c6      # CoreP4X + Stamp-AddOn C6 (BLE-MIDI)
  ./switch_board.sh crowpanel               # CrowPanel as USB-MIDI host
  ./switch_board.sh crowpanel midi_device   # CrowPanel as a USB-MIDI instrument
EOF
}

if [ -z "$1" ]; then
    usage
    exit 1
fi

BOARD="$1"
MODE="$2"
TARGET="esp32s3"  # Default target
# Optional module fitted to the board (same board defaults, plus its own)
ADDON=""

# Backwards-compatible alias for the old board name
if [ "$BOARD" = "m5stack_with_usbserial" ]; then
    echo "Note: 'm5stack_with_usbserial' is now 'm5stack serial'"
    BOARD="m5stack"
    MODE="${MODE:-serial}"
fi

case "$BOARD" in
    freenove)
        BOARD_LABEL="Freenove ESP32-S3"
        DEFAULT_MODE="host"
        ;;
    m5stack)
        BOARD_LABEL="M5Stack CoreS3 SE"
        DEFAULT_MODE="host"
        ;;
    m5stack_tab5)
        BOARD_LABEL="M5Stack Tab5 (ESP32-P4)"
        DEFAULT_MODE="midi_device"
        TARGET="esp32p4"
        ;;
    m5stack_corep4x)
        BOARD_LABEL="M5Stack CoreP4X (ESP32-P4 v3)"
        DEFAULT_MODE="serial"
        TARGET="esp32p4"
        ;;
    m5stack_corep4x_c6)
        # The CoreP4X's board defaults, plus BLE through the Stamp-AddOn C6
        BOARD="m5stack_corep4x"
        ADDON="stamp_c6"
        BOARD_LABEL="M5Stack CoreP4X (ESP32-P4 v3) + Stamp-AddOn C6"
        DEFAULT_MODE="serial"
        TARGET="esp32p4"
        ;;
    crowpanel)
        BOARD_LABEL="Elecrow CrowPanel Advanced 7in (ESP32-P4)"
        DEFAULT_MODE="host"
        TARGET="esp32p4"
        ;;
    *)
        echo "Error: Unknown board '$BOARD'"
        echo ""
        usage
        exit 1
        ;;
esac

MODE="${MODE:-$DEFAULT_MODE}"

case "$MODE" in
    host)        MODE_LABEL="USB-MIDI host" ;;
    serial)      MODE_LABEL="USB-Serial/JTAG console" ;;
    midi_device) MODE_LABEL="USB-MIDI device (TinyUSB CDC + MIDI)" ;;
    *)
        echo "Error: Unknown USB mode '$MODE'"
        echo ""
        usage
        exit 1
        ;;
esac

BOARD_FILE="sdkconfig.defaults.$BOARD"
MODE_FILE="sdkconfig.defaults.usbmode.$MODE"

for f in "$BOARD_FILE" "$MODE_FILE"; do
    if [ ! -f "$f" ]; then
        echo "Error: $f not found"
        exit 1
    fi
done

if [ "$BOARD" = "m5stack_tab5" ] && [ "$MODE" = "host" ]; then
    echo "Note: Tab5 always has the USB-A host; 'host' mode just leaves USB-C unused."
fi

if [ "$BOARD" = "m5stack_corep4x" ]; then
    if [ "$MODE" = "host" ]; then
        echo "Note: USB-A is always the host; 'host' just moves the console to UART"
        echo "      (TXD0 = G37 / RXD0 = G38 on the M5-Bus) and leaves Debug USB-C unused."
    fi
fi

# The CrowPanel's USB-Serial/JTAG never reaches a connector, so a 'serial'
# build would come up with its console wired to nothing: no boot log, no
# prompt, no way to tell it apart from a board that failed to start.
if [ "$BOARD" = "crowpanel" ] && [ "$MODE" = "serial" ]; then
    echo "Error: 'serial' is not available on the CrowPanel."
    echo "       Its USB-Serial/JTAG is not brought out to a connector; the"
    echo "       console is the CH343 UART bridge on the 'UART' USB-C port,"
    echo "       which works in both 'host' and 'midi_device' mode."
    exit 1
fi

echo "Switching to $BOARD_LABEL - $MODE_LABEL..."

# Detect a CPU architecture change (xtensa <-> riscv). PicoRuby builds into a
# single arch-agnostic directory (picoruby/build/esp32-picoruby) and rake does not
# notice that the toolchain changed, so those objects must go when the target
# does. A mode switch on the same board keeps them (they do not depend on
# sdkconfig).
PREV_TARGET=""
if [ -f sdkconfig.defaults ]; then
    PREV_TARGET="$(sed -n 's/^CONFIG_IDF_TARGET="\(.*\)"/\1/p' sdkconfig.defaults | tail -1)"
fi

# Bluetooth LE (BLE-MIDI): the NimBLE host settings, then where the
# controller is -- the ESP32-S3's own radio, or an ESP32-C6 over ESP-Hosted
# (the Tab5's, or the CoreP4X's optional Stamp-AddOn C6). CrowPanel's C6 is
# not supported yet (docs/BLE_MIDI.md §10), and the CoreP4X has no radio
# unless the Stamp-AddOn C6 is fitted (m5stack_corep4x_c6).
BLE_FILE=""
BLE_CTRL_FILE=""
if [ "$TARGET" = "esp32s3" ]; then
    BLE_FILE="sdkconfig.defaults.ble"
    BLE_CTRL_FILE="sdkconfig.defaults.ble.esp32s3"
elif [ "$BOARD" = "m5stack_tab5" ]; then
    BLE_FILE="sdkconfig.defaults.ble"
    BLE_CTRL_FILE="sdkconfig.defaults.ble.m5stack_tab5"
elif [ "$BOARD" = "m5stack_corep4x" ] && [ "$ADDON" = "stamp_c6" ]; then
    BLE_FILE="sdkconfig.defaults.ble"
    BLE_CTRL_FILE="sdkconfig.defaults.ble.m5stack_corep4x"
fi
for f in $BLE_FILE $BLE_CTRL_FILE; do
    if [ ! -f "$f" ]; then
        echo "Error: $f not found"
        exit 1
    fi
done

# Compose board defaults + USB mode defaults (+ BLE)
{
    cat "$BOARD_FILE"
    echo ""
    cat "$MODE_FILE"
    if [ -n "$BLE_FILE" ]; then
        echo ""
        cat "$BLE_FILE"
        echo ""
        cat "$BLE_CTRL_FILE"
    fi
} > sdkconfig.defaults
echo "Applied $BOARD_FILE + $MODE_FILE${BLE_FILE:+ + $BLE_FILE + $BLE_CTRL_FILE}"

# Remove sdkconfig and build directory
rm -f sdkconfig
rm -rf build
echo "Cleaned build artifacts"

if [ -n "$PREV_TARGET" ] && [ "$PREV_TARGET" != "$TARGET" ]; then
    rm -rf components/midori-runtime/picoruby/build
    echo "Cleaned PicoRuby build artifacts ($PREV_TARGET -> $TARGET)"
fi

echo ""
echo "Done! Now run:"
echo "  source ~/esp-idf/export.sh"
echo "  idf.py set-target $TARGET"
echo "  idf.py build flash monitor"
if [ "$MODE" = "midi_device" ]; then
    echo ""
    if [ "$BOARD" = "crowpanel" ]; then
        echo "Note: flashing and the console stay on the CH343 UART bridge"
        echo "  ('UART' USB-C), so nothing changes about how you flash."
    elif [ "$BOARD" = "m5stack_corep4x" ]; then
        echo "Reminder: USB-MIDI device mode disconnects USB-Serial/JTAG from the"
        echo "  'Debug' USB-C. Enter download mode before flashing (hold the power"
        echo "  button until the green LED blinks)."
    else
        echo "Reminder: USB-MIDI device mode disconnects USB-Serial/JTAG."
        echo "  Enter download mode before flashing (hold BOOT, tap RESET)."
    fi
fi
