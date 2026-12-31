# host.sh: what differs between a Mac and a Linux bench computer. Sourced by the
# scripts here, not run.

XFEL="${XFEL:-$HOME/src/xfel/xfel}"

# pico_port: print the serial port of the Pico running pico-serprog. Set PICO_PORT
# to choose it yourself. On Linux only ports of USB vendor 2e8a (Raspberry Pi)
# count, so other serial devices on the computer are never talked to.
pico_port() {
  if [ -n "${PICO_PORT:-}" ]; then echo "$PICO_PORT"; return 0; fi
  local t d found="" n=0
  if [ "$(uname)" = Darwin ]; then
    for t in /dev/cu.usbmodem*; do [ -e "$t" ] && { found="$t"; n=$((n + 1)); }; done
  else
    for t in /sys/class/tty/ttyACM*; do
      [ -e "$t/device" ] || continue
      d=$(readlink -f "$t/device")/..
      [ "$(cat "$d/idVendor" 2>/dev/null)" = 2e8a ] && { found="/dev/${t##*/}"; n=$((n + 1)); }
    done
  fi
  case $n in
    1) echo "$found" ;;
    0) echo "No Pico found (is pico-serprog on it, and plugged in?)" >&2; return 1 ;;
    *) echo "More than one candidate serial port: set PICO_PORT=/dev/..." >&2; return 1 ;;
  esac
}

# fel_present: is a device in FEL (1f3a:efe8) on USB?
fel_present() {
  if [ "$(uname)" = Darwin ]; then
    ioreg -p IOUSB -l -w0 | grep -qiE '"idVendor" = 7994'
  else
    grep -qsx 1f3a /sys/bus/usb/devices/*/idVendor
  fi
}

# chime: something happened, look up
chime() {
  if command -v afplay >/dev/null 2>&1; then afplay /System/Library/Sounds/Glass.aiff 2>/dev/null &
  elif command -v paplay >/dev/null 2>&1; then paplay /usr/share/sounds/freedesktop/stereo/complete.oga 2>/dev/null &
  elif command -v pw-play >/dev/null 2>&1; then pw-play /usr/share/sounds/freedesktop/stereo/complete.oga >/dev/null 2>&1 &
  else printf '\a'; fi
}

file_size() { wc -c < "$1" | tr -d ' '; }
