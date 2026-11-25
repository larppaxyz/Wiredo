"""Capture the real tiled RGB565 screen over USB; requires pyserial and Pillow."""
import argparse
import pathlib
import time
import serial
from PIL import Image

parser = argparse.ArgumentParser()
parser.add_argument("output", type=pathlib.Path)
parser.add_argument("--port", default="/dev/ttyUSB0")
parser.add_argument("--wait", type=float, default=12)
args = parser.parse_args()
with serial.Serial(args.port, 115200, timeout=20) as port:
    port.dtr = False
    port.rts = False
    time.sleep(args.wait)
    port.reset_input_buffer()
    port.write(b"v")
    header = port.read_until(b"FRAME320x240x16\r\n")
    if not header.endswith(b"FRAME320x240x16\r\n"):
        raise RuntimeError(f"Framebuffer header missing: {header[-400:]!r}")
    data = port.read(153600)
    if len(data) != 153600:
        raise RuntimeError("Incomplete framebuffer transfer")
pixels = bytearray()
for i in range(0, len(data), 2):
    rgb = int.from_bytes(data[i:i+2], "big")
    pixels.extend(((rgb >> 11) * 255 // 31, ((rgb >> 5) & 63) * 255 // 63, (rgb & 31) * 255 // 31))
image = Image.frombytes("RGB", (320, 240), bytes(pixels))
args.output.parent.mkdir(parents=True, exist_ok=True)
image.save(args.output)
print(args.output.resolve())
