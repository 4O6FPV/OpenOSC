#!/usr/bin/env python3
"""Upload an OpenOSC .OSC over USB CDC and verify the version after Recovery installs it."""
import argparse
import os
from pathlib import Path
import struct
import time
from zlib import crc32

import serial
from serial.tools import list_ports

import board_config
from package_image import PACKAGE_MAGIC, image_section

CHUNK = 512
STATUS_INTERVAL = CHUNK * 64


def image_version(data):
    if len(data) < 20 or data[:8] not in (b"OPENOSC1", PACKAGE_MAGIC):
        raise ValueError("file has no OpenOSC image header")
    board_id = struct.unpack_from("<I", data, 16)[0]
    boards = (board_config.load(name) for name in board_config.available())
    board = next((board for board in boards if board.image_board_id == board_id), None)
    if board is None:
        raise ValueError(f"unknown image board 0x{board_id:08x}")
    image = image_section(data, board)
    return image[32:64].split(b"\0", 1)[0].decode("ascii")


def query(port, command):
    port.write(command.encode("ascii") + b"\n")
    reply = port.readline()
    if not reply.endswith(b"\n"):
        raise ValueError(f"no complete reply to {command}")
    return reply.decode("ascii").strip()


def status(port, action):
    reply = query(port, "SYST:ERR?")
    if not reply.startswith("0,"):
        raise ValueError(f"{action}: {reply}")


def identity(reply):
    fields = reply.split(",")
    if len(fields) != 4 or fields[0] != "OpenOSC" or not fields[2] or not fields[3]:
        raise ValueError(f"expected OpenOSC identification, got {reply!r}")
    return fields[2], fields[3]


def preflight(port):
    port.reset_input_buffer()
    port.write(b"*CLS\n")
    serial_number, _ = identity(query(port, "*IDN?"))
    # Read-only: firmware without SCPI updates answers NAN (-113) and nothing is sent to it.
    capability = query(port, "SYST:REC:INST?")
    if capability == "1,0":
        raise ValueError("the installed Recovery does not install on request: install the current Recovery once "
                         "(step 1 of the README), then run this script again")
    if capability.startswith("0,"):
        raise ValueError("this port is not a USB SCPI session of the device")
    if capability != "1,1":
        raise ValueError(f"the running firmware has no SCPI firmware update (SYST:REC:INST? answered {capability!r}): "
                         "update it once from the Recovery menu (step 2 of the README)")
    status(port, "firmware update preflight")
    return serial_number


def stage(port, name, data):
    encoded = name.encode("ascii")
    for offset in range(0, len(data), CHUNK):
        chunk = data[offset:offset + CHUNK]
        prefix = b'MMEM:UPL:DATA "%s",%d,#%d%d' % (encoded, offset, len(str(len(chunk))), len(chunk))
        port.write(prefix + chunk + b"\n")
        if offset % STATUS_INTERVAL == 0:
            status(port, f"upload at byte {offset}")
    receipt = query(port, "MMEM:UPL:END?")
    status(port, "upload verification")
    expected = f"{len(data)},{crc32(data)}"
    if receipt != expected:
        raise ValueError(f"upload receipt {receipt!r}, expected {expected!r} (bytes,CRC-32)")
    print(f"Uploaded {len(data)} bytes, CRC-32 {crc32(data):08x}", flush=True)


def present(device):
    if os.name == "nt":
        target = device[4:] if device.startswith("\\\\.\\") else device
        return any(port.device.casefold() == target.casefold() for port in list_ports.comports())
    return os.path.exists(device)


def wait_port(device, appears, seconds):
    deadline = time.monotonic() + seconds
    while present(device) != appears:
        if time.monotonic() >= deadline:
            if appears:
                # The Recovery checked by the preflight installs on request: it stopped on a message instead.
                raise ValueError(f"the firmware did not return within {seconds} s: the instrument shows Recovery's "
                                 "reason (IMAGE REJECTED, UPDATE FAILED, ...); MENU there opens the Recovery menu, "
                                 "where START APPLICATION starts the installed firmware")
            raise ValueError(f"the device did not leave the firmware within {seconds} s after the install request")
        time.sleep(0.2)


def identify(device):
    deadline = time.monotonic() + 30
    reply = ""
    while time.monotonic() < deadline:
        try:
            with serial.Serial(device, timeout=2, write_timeout=2) as port:
                port.reset_input_buffer()
                reply = query(port, "*IDN?")
            identity(reply)
            return reply
        except (OSError, ValueError):
            time.sleep(0.5)
    raise ValueError(f"no OpenOSC identification after the restart (last reply {reply!r})")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="CDC serial port of the running OpenOSC firmware")
    parser.add_argument("image", type=Path, help="OpenOSC .OSC image")
    args = parser.parse_args()
    name = args.image.name
    if (len(name) > 47 or name.startswith(".") or args.image.suffix.lower() != ".osc"
            or not name.isascii() or not name.isprintable() or any(char in name for char in '/\\:*?"<>|')):
        parser.error("image name must be a plain ASCII .OSC file name of up to 47 characters")
    try:
        data = args.image.read_bytes()
        version = image_version(data)
        with serial.Serial(args.port, timeout=30, write_timeout=30) as port:
            serial_number = preflight(port)
            stage(port, name, data)
            port.write(f'SYST:REC:INST "{name}"\n'.encode("ascii"))
            status(port, "install request")
        wait_port(args.port, False, 30)
        wait_port(args.port, True, 120)
        reply = identify(args.port)
        if identity(reply) != (serial_number, version):
            raise ValueError(f"expected device {serial_number} with firmware {version}, got {reply!r}")
        print(reply)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")


if __name__ == "__main__":
    main()
