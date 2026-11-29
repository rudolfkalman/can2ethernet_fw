# PC communication tools

The firmware receives UDP on `192.168.1.107:5000`. Its CAN snapshot packets
are sent to the IP address of the latest UDP sender, port `5001`.

## View CAN frames over UDP

Run this on a PC configured on the board's `192.168.1.0/24` network:

```sh
python3 pc/view_can.py --transport udp
```

The viewer sends a small `C2E_VIEW` datagram to the board so it learns the PC
address. It then displays the latest raw Classic CAN frame for IDs `0x101`
through `0x105`. Rows that have not received a frame show `-1`.

## View received PC commands over USB CDC

```sh
python3 -m pip install pyserial
python3 pc/view_can.py --transport usb --device /dev/ttyACM0
```

USB mode displays the latest control packet from the PC as five module rows.
CAN frames are sent to the PC over UDP and are not printed to USB CDC.

## UDP ping-pong sender

Build and run the dummy packet sender:

```sh
cmake -S pc -B pc/build
cmake --build pc/build
./pc/build/c2e_pingpong
```

It sends ten deterministic 25-byte packets and checks that the firmware echoes
each payload unchanged.

## Send module control values

Run the interactive UDP control sender:

```sh
./pc/build/c2e_control
```

For example, this sets module 1 and immediately sends all five module values:

```text
c2e> set 1 1 90 2048 0 35
```

The fields are module number, enable, PWM servo degrees, STS angle,
DC direction, and DC duty percent. The current firmware decodes and prints
the packet over USB CDC, then echoes the exact payload over UDP. It does not
drive actuators directly. It forwards one six-byte Classic CAN frame per
module using IDs `0x101` through `0x105`; the data bytes are enable, PWM angle,
STS angle low byte, STS angle high byte, DC direction, and DC duty percent.
