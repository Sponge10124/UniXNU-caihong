"""Filter diagnostic fields for this board. A commit is not a fence completion."""
from pathlib import Path
import json, runpy, sys
if not __debug__: raise SystemExit("assertions required")
summarize=runpy.run_path(str(Path(__file__).with_name("report-opd2404-22G100.py")))["summarize"]
lines=[
  "kernel.development[0] cai-pose38: flat_wake_armed=2 sent=1", 
  "PosterBoard[245] nm-opd-poster38: tag=0 unknown=0 pitch=4032 fmt=80 usage=4 pose=3 applied=1",
  "PosterBoard[245] nm-opd-poster38: tag=4 unknown=0 pitch=4032 fmt=80 usage=4 pose=4 applied=0",
  "Photos(NativeAdrenoMetal)[392] nm-opd-photo38: seq=11 phase=1 mask=8",
  "Photos(NativeAdrenoMetal)[392] nm-opd-photo38: seq=11 phase=2 retired=1 completed=1",
  "Photos(NativeAdrenoMetal)[392] nm-opd-photo38: seq=12 phase=1 mask=1 secret=1234",
  "backboardd[58] nm-opd-pass38: kind=2 sw=900 sh=636 dw=3000 dh=2120 uv=0 mode=0 n=1",
  "backboardd[58] nm-opd-pass38: kind=1 sw=1060 sh=1500 dw=2120 dh=3000 uv=1 mode=3 n=2",
]
d=summarize(lines)["last_driver_fields"]
assert d['cai-pose38']['sent']=='1'
assert d['nm-opd-poster38-3']['applied']=='1' and d['nm-opd-poster38-4']['applied']=='0'
assert d['nm-opd-photo38-1']['seq']=='12' and d['nm-opd-photo38-2']['seq']=='11'
assert d['nm-opd-pass38-1']['uv']=='1' and d['nm-opd-pass38-2']['sw']=='900'
assert 'secret' not in json.dumps(d)
if len(sys.argv)>1:
    data=(Path(sys.argv[1])/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal').read_bytes()
    assert all(x in data for x in [b'nm-opd-photo38:',b'nm-opd-pass38:',b'nm-opd-poster38:',b'_opdTurnDamage038'])
print("PASS report 038 pose, per-pass dimensions, poster decisions and separate Photos submit / completion")
