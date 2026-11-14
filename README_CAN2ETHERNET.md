# can2ethernet_fw

The current application is a normal CAN-bus transmit test for the CTM1051AMG:

- Classic CAN at 500 kbit/s
- Standard identifier `0x124`
- One 8-byte frame every 500 ms
- Bytes 0..3: incrementing 32-bit little-endian sequence
- Bytes 4..7: `A5 5A C3 3C`
- LED1 slow blink: frame transmitted and ACK received
- LED1 fast blink: no ACK or transmission failure
- USB CDC reports `ACK` or `NO_ACK`
- Without an ACK, hardware retransmits continuously for 100 ms before the firmware aborts the request, making CANH/CANL easy to observe on an oscilloscope
- SYSCLK and FDCAN: HSI16; USB: HSI48; external crystal unused

Connect CANH to CANH and CANL to CANL. Use 120-ohm termination at both physical ends of the bus. Do not enable more than two terminators.

The MD-board adapter firmware is `/home/rudolfkalman/projects/g431_md_fw/build/usb_can/md_firmware.elf`. It implements SLCAN at 500 kbit/s. After its USB CDC port appears:

```sh
sudo slcand -o -c -s6 /dev/ttyACM0 can0
sudo ip link set can0 up
candump can0
```

Expected traffic:

```text
can0  124   [8]  01 00 00 00 A5 5A C3 3C
can0  124   [8]  02 00 00 00 A5 5A C3 3C
```

Build and flash:

```sh
./Build.sh
./Upload.sh
```

PB8 is also BOOT0. Keep the option bytes configured to boot from flash as described in `boot0_cfg.txt`.
