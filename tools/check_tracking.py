"""Hardware tracking/diagnostics check; requires nearby Wi-Fi and BLE transmitters."""
import pathlib
import re
import time
import serial
from PIL import Image

port = serial.Serial('/dev/ttyUSB0', 115200, timeout=.15)
port.dtr = False
port.rts = False
logs = []
output = pathlib.Path('validation')
output.mkdir(exist_ok=True)

def collect(seconds):
    port.timeout = .15
    end = time.monotonic() + seconds
    found = []
    while time.monotonic() < end:
        line = port.readline().decode(errors='replace').strip()
        if line:
            print(line, flush=True)
            logs.append(line)
            found.append(line)
            if 'FATAL' in line or 'Guru Meditation' in line:
                raise AssertionError(line)
    return found

def capture(name):
    port.timeout = 20
    port.write(b'v')
    header = port.read_until(b'FRAME320x240x16\r\n')
    assert header.endswith(b'FRAME320x240x16\r\n'), header[-300:]
    data = port.read(153600)
    assert len(data) == 153600, len(data)
    pixels = bytearray()
    for i in range(0, len(data), 2):
        c = int.from_bytes(data[i:i+2], 'big')
        pixels.extend(((c >> 11) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31))
    Image.frombytes('RGB', (320, 240), bytes(pixels)).save(output / name)
    print('CAPTURE', name, flush=True)

try:
    collect(12)
    port.write(b'g')
    collect(2)
    capture('Wiredo-diagnostics.png')
    port.write(b'xt')
    wifi = collect(6)
    assert any('TRACK open radio=0' in line for line in wifi), wifi
    port.write(b'd')
    wifi += collect(1)
    track = [line for line in wifi if line.startswith('TRACK live')]
    assert track and any('radio=0' in line and 'held=0' in line for line in track), track
    capture('Wiredo-tracking.png')
    port.write(b'p')
    collect(2)
    port.write(b'd')
    held = collect(1)
    assert any(line.startswith('TRACK live') and 'held=1' in line for line in held), held
    port.write(b'ph')
    hunt = collect(10)
    assert any('TRACK hunt done' in line for line in hunt), hunt
    port.write(b'xb')
    collect(7)
    port.write(b'u')
    ble = collect(4)
    assert any('TRACK open radio=1' in line for line in ble), ble
    port.write(b'd')
    ble += collect(1)
    assert any(line.startswith('TRACK live') and 'radio=1' in line for line in ble), ble
    port.write(b'xa')
    collect(3)
    rows = [{k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', line)} for line in logs if line.startswith('RF ')]
    assert rows and all(row['errors'] == 0 and row['heap'] > 28000 for row in rows), rows
    assert sum('TRACK closed; scan restored' in line for line in logs) >= 2, logs
    print('PASS: Wi-Fi/BLE tracking, hold, reacquire, scan restoration, diagnostics; heap >28 KB; no radio errors', flush=True)
finally:
    port.write(b'xa')
    port.close()
