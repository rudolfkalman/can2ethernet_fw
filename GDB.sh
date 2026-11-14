#!/bin/bash
set -euo pipefail
arm-none-eabi-gdb -nx build/Debug/can2ethernet_fw.elf
