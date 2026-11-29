#!/usr/bin/env python3
"""Display the latest CAN frame for IDs 0x101 through 0x105."""

import argparse
import re
import socket
import sys
import time


MODULE_IDS = range(0x101, 0x106)
SNAPSHOT_TYPE = 0x02
SNAPSHOT_SIZE = 1 + 5 * 9


def show(rows, transport):
    if sys.stdout.isatty():
        print("\033[2J\033[H", end="")
    print(f"CAN2Ethernet latest frames ({transport})")
    print("ID     DLC   Data")
    for can_id in MODULE_IDS:
        item = rows[can_id]
        if item is None:
            print(f"0x{can_id:03X}  -1    -1 (not received)")
        else:
            dlc, data = item
            print(f"0x{can_id:03X}  {dlc:<5} " + " ".join(f"{byte:02X}" for byte in data))
    print(flush=True)


def update_from_snapshot(packet, rows):
    if len(packet) != SNAPSHOT_SIZE or packet[0] != SNAPSHOT_TYPE:
        return False
    offset = 1
    decoded = {}
    for can_id in MODULE_IDS:
        dlc = packet[offset]
        data = packet[offset + 1 : offset + 9]
        offset += 9
        if dlc == 0xFF:
            decoded[can_id] = None
        elif dlc <= 8:
            decoded[can_id] = (dlc, data[:dlc])
        else:
            return False
    rows.update(decoded)
    return True


def show_commands(commands):
    if sys.stdout.isatty():
        print("\033[2J\033[H", end="")
    print("PC control packets received by CAN2Ethernet (USB CDC)")
    print("Module  Enable  PWM-deg  STS-deg  DC-dir  DC-duty")
    for module in range(1, 6):
        values = commands[module]
        if values is None:
            print(f"{module:6}  -1      -1       -1       -1      -1")
        else:
            print(f"{module:6}  {values[0]:6}  {values[1]:7}  {values[2]:7}"
                  f"  {values[3]:6}  {values[4]:7}")
    print(flush=True)


def run_udp(args, rows):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind(("0.0.0.0", args.port))
    sock.settimeout(1.0)
    sock.sendto(b"C2E_VIEW", (args.board_ip, args.board_port))
    print(f"Listening on UDP :{args.port}; board {args.board_ip}:{args.board_port}")
    show(rows, "UDP")
    while True:
        try:
            packet, _peer = sock.recvfrom(1500)
        except socket.timeout:
            continue
        if update_from_snapshot(packet, rows):
            show(rows, "UDP")


def run_usb(args):
    try:
        import serial
    except ImportError as exc:
        raise SystemExit("USB mode requires pyserial: python3 -m pip install pyserial") from exc

    commands = {module: None for module in range(1, 6)}
    print(f"Waiting for USB CDC {args.device} at {args.baud} baud")
    while True:
        try:
            with serial.Serial(args.device, args.baud, timeout=1) as port:
                print(f"Connected to {args.device}")
                show_commands(commands)
                while True:
                    line = port.readline().decode("ascii", errors="replace").strip()
                    if not line.startswith("CMD_RX"):
                        continue
                    matches = list(re.finditer(
                        r"M(\d)=([01]),(\d+),(\d+),([01]),(\d+)", line
                    ))
                    if len(matches) != 5:
                        continue
                    decoded = {}
                    for match in matches:
                        module = int(match.group(1))
                        values = tuple(int(match.group(i)) for i in range(2, 7))
                        if not 1 <= module <= 5:
                            break
                        if values[1] > 180 or values[2] > 65535 or values[4] > 100:
                            break
                        decoded[module] = values
                    if len(decoded) == 5:
                        commands.update(decoded)
                        show_commands(commands)
        except serial.SerialException as exc:
            print(f"USB CDC disconnected ({exc}); retrying in 1 second")
            time.sleep(1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--transport", choices=("udp", "usb"), default="udp")
    parser.add_argument("--board-ip", default="192.168.1.107")
    parser.add_argument("--board-port", type=int, default=5000)
    parser.add_argument("--port", type=int, default=5001,
                        help="local UDP receive port")
    parser.add_argument("--device", default="/dev/ttyACM0")
    parser.add_argument("--baud", type=int, default=115200)
    args = parser.parse_args()

    rows = {can_id: None for can_id in MODULE_IDS}
    if args.transport == "usb":
        run_usb(args)
    else:
        run_udp(args, rows)


if __name__ == "__main__":
    main()
