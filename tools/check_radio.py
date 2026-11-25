"""Hardware smoke test; requires nearby Wi-Fi transmitters and BLE advertisers.

Opens /dev/ttyUSB0, exercises HOLD/resume and radio modes, tests the LEDs,
and leaves the device in ALL mode. The serial open can reset the board.
"""
import serial,time,re
port=serial.Serial('/dev/ttyUSB0',115200,timeout=0.15)
port.dtr=False;port.rts=False
records=[]
def collect(seconds):
    end=time.monotonic()+seconds
    result=[]
    while time.monotonic()<end:
        line=port.readline().decode(errors='replace').strip()
        if line:
            print(line,flush=True)
            if line.startswith('RF '):
                row={k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',line)}
                result.append(row);records.append(row)
            if 'FATAL' in line or 'Guru Meditation' in line: raise AssertionError(line)
    return result
try:
    collect(8)
    port.write(b'wp')
    collect(3)
    port.write(b'd')
    held=collect(6)
    assert len(held)>=2 and all(r['listener']==2 for r in held),held
    assert held[0]['wifi_frames']==held[-1]['wifi_frames'] and held[0]['ble_adv']==held[-1]['ble_adv'],held
    assert held[-1]['rx']==0,held
    before=held[-1]
    port.write(b'pbld')
    ble=collect(8)
    assert ble and ble[-1]['listener']==1 and ble[-1]['ble_adv']>before['ble_adv'],ble
    port.write(b'ad')
    both=collect(10)
    assert both and both[-1]['wifi_frames']>ble[-1]['wifi_frames'],both
    assert all(r['errors']==0 for r in records),records
    assert min(r['heap'] for r in records)>30000,records
    print('PASS: HOLD stops both receivers; BLE resumes; ALL resumes raw Wi-Fi; no radio errors; heap >30 KB',flush=True)
finally:
    port.write(b'a')
    port.close()
