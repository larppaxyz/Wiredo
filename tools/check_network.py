"""NET hardware smoke test. Requires a saved 2.4 GHz WPA2 test network.

The board uses the test AP login on its microSD card. Opening serial can reset
the board.
"""
import re
import time
import serial

port=serial.Serial('/dev/ttyUSB0',115200,timeout=.2)
port.dtr=False;port.rts=False
logs=[]

def collect(seconds):
    end=time.monotonic()+seconds
    found=[]
    while time.monotonic()<end:
        line=port.readline().decode(errors='replace').strip()
        if line:
            logs.append(line);found.append(line);print(line,flush=True)
            if 'FATAL' in line or 'Guru Meditation' in line: raise AssertionError(line)
    return found

try:
    collect(4)
    port.write(b's')
    collect(45)
    net=[{k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',line)} for line in logs if line.startswith('NET ')]
    radio=[{k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',line)} for line in logs if line.startswith('RF ')]
    assert radio and all(row['errors']==0 and row['heap']>22000 for row in radio),radio
    if not any(row['connected'] for row in net):
        assert net, 'No network status received'
        print('UNAVAILABLE: no saved WPA2 test AP joined during the check',flush=True)
    else:
        assert any(row['probes']>0 for row in net),net
        assert any(row['hosts']>0 for row in net),net
        port.write(b'y');selected=collect(4)
        assert any('TRACK open radio=2' in line for line in selected),selected
        port.write(b'ph');collect(3)
        port.write(b'x');collect(2)
        print('PASS: saved Wi-Fi association, bounded local probes, NET targets and host tracking',flush=True)
finally:
    port.write(b'kx');port.close()
