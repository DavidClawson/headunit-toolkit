#!/usr/bin/env bash
# clip-wait.sh: poll the SOIC clip until flashrom sees the flash chip, then chime.
# Handy while reseating a fiddly clip. Read-only (chip ID probe only).
#   tools/fel/clip-wait.sh [seconds]   (default 300)
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/host.sh"
P="$(pico_port)" || exit 1
end=$(( $(date +%s) + ${1:-300} ))
while [ "$(date +%s)" -lt "$end" ]; do
  if flashrom -p "serprog:dev=$P:115200,spispeed=4M" 2>&1 | grep -q 'Found XMC'; then
    echo "chip found at $(date +%T)"; chime; exit 0
  fi
  sleep 2
done
echo "no chip after ${1:-300} s"; exit 1
