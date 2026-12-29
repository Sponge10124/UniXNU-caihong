"""Replay only the known numeric tags for 041. Do not retain any free-form payloads."""
from pathlib import Path
import runpy
if not __debug__: raise SystemExit("assertions required")
summarize=runpy.run_path(str(Path(__file__).with_name("report-opd2404-22G100.py")))["summarize"]
data=summarize([
    "kernel.development[0] cai-ax41: hold=1 refresh=2",
    "Photos[124] nm-opd-photo41: invalid=2 slot=0 file=abc",
    "backboardd[10] nm-opd-blur41: alias=0 view=1 synced=1 src=2120x3000 dst=636x900 n=1",
    "backboardd[10] nm-opd-block41: fmt=195 size=900x636 mips=2/2 layout=1/2 pitch=1792/1856 src=3x4",
])['last_driver_fields']
assert data['cai-ax41']=={'hold':'1','refresh':'2'}
assert data['nm-opd-photo41']=={'invalid':'2','slot':'0'}
assert data['nm-opd-blur41']=={'alias':'0','view':'1','synced':'1','src':'2120x3000','dst':'636x900','n':'1'}
assert data['nm-opd-block41']=={'fmt':'195','size':'900x636','mips':'2/2','layout':'1/2','pitch':'1792/1856'}
print("PASS report 041 motion, Photos, reduction, block copy and numeric dimensions")
