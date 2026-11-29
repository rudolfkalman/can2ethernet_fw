#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
TARGET_ELF="build/Debug/can2ethernet_fw.elf"
if [ ! -f "$TARGET_ELF" ]; then
  echo "Error: $TARGET_ELF not found. Run ./Build.sh first." >&2
  exit 1
fi
#openocd -f "interface/${DEBUG_ADAPTER:-cmsis-dap}.cfg" -f target/stm32g4x.cfg \
openocd -f "interface/stlink.cfg" -f target/stm32g4x.cfg \
  -c "adapter speed ${SWD_KHZ:-20}" \
  -c "program $TARGET_ELF verify reset exit"
