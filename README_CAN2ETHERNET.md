# CAN2Ethernet firmware

The STM32G431 firmware bridges the PC UDP interface and the CAN bus through
the W5500. The board uses `192.168.1.107/24` and listens for UDP on port
`5000`.

## PC to CAN

The 31-byte control datagram contains a packet type byte (`0x00`) followed by
five six-byte module records. Each record is ordered as enable, PWM servo
degrees, STS angle low byte, STS angle high byte, DC direction, and DC duty
percent. The firmware decodes valid packets and queues one Classic CAN frame
per module using standard IDs `0x101` through `0x105`, DLC 6. Multi-byte STS
angles are little-endian. The firmware also echoes the received UDP payload to
the sender unchanged.

The current firmware forwards values; actuator limits, interlocks, and
failsafe behavior belong in the receiving controller. The optional CAN test
transmitter is controlled by `C2E_TEST_ENABLED` in `Core/Src/main.c` and is off
by default. ICMP ping response and UDP echo remain enabled.

## CAN to PC

The firmware records the latest Classic CAN data frame for each standard ID
`0x101` through `0x105`. A UDP snapshot is sent to the most recent UDP sender
on port `5001`. Each snapshot contains the raw DLC and up to eight data bytes
for each ID. An unseen ID has DLC `0xFF` and is shown as `-1` by the PC viewer.

USB CDC displays decoded PC control packets as `CMD_RX` and periodic firmware
status. CAN frame data is viewed through the UDP snapshot or the Python USB
command viewer; it is not printed as a CAN frame on USB.

## PC tools

Build the Linux UDP tools:

```sh
cmake -S pc -B pc/build
cmake --build pc/build
```

Run `./pc/build/c2e_control` to set and send module values. `set 1 1 90 2048
0 35` sets module 1 and sends all five records. `./pc/build/c2e_pingpong`
sends dummy packets and validates that the board echoes each payload unchanged.

Run the UDP CAN snapshot viewer with:

```sh
python3 pc/view_can.py --transport udp
```

It announces the PC address to the board and displays the latest raw frames
from IDs `0x101` through `0x105`. To view control packets over USB CDC, install
pyserial and run:

```sh
python3 -m pip install pyserial
python3 pc/view_can.py --transport usb --device /dev/ttyACM0
```

## Build and flash

```sh
./Build.sh
./Upload.sh
```

Connect CANH to CANH and CANL to CANL. Use 120-ohm termination at both physical
ends of the bus. PB8 is also BOOT0; keep the option bytes configured to boot
from flash as described in `boot0_cfg.txt`.
