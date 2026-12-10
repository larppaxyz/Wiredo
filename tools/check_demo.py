"""Verify Manual stays selected past one minute and explicitly cycle operating modes."""
import serial,time,re
s=serial.Serial('/dev/ttyUSB0',115200,timeout=.2);s.dtr=False;s.rts=False
lines=[]
def collect(seconds,until=None):
 end=time.monotonic()+seconds;result=[]
 while time.monotonic()<end:
  line=s.readline().decode(errors='replace').strip()
  if line:
   print(line,flush=True);lines.append(line);result.append(line)
   assert 'FATAL' not in line and 'Guru Meditation' not in line,line
   if until and until in line: break
 return result
try:
 manual=collect(68)
 states=[{k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',x)} for x in manual if x.startswith('DEMO state=')]
 assert states and all(x['state']==0 for x in states),states
 assert any(x.get('quiet_ms',0)>=60000 for x in states),'User interaction prevented full quiet-period check'
 s.write(b'm');auto=collect(3)
 assert any('MODE selected=1' in x for x in auto),auto
 # Tools adds a second dwell, and an in-progress LAN pass can delay demo actions.
 s.write(b'm');actor=collect(45,'DEMO operator diagnostics')
 assert any('MODE selected=2' in x for x in actor),actor
 assert any('DEMO operator diagnostics' in x for x in actor),actor
 s.write(b'm');back=collect(2)
 assert any('MODE selected=0' in x for x in back),back
 metrics=[{k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',x)} for x in lines if x.startswith('RF ')]
 assert all(x['errors']==0 for x in metrics),metrics
 print('PASS: manual remained manual past one minute; explicit Manual/Auto/Demo/Manual cycle; actor navigation; no radio errors',flush=True)
finally:
 s.write(b'k');s.close()
