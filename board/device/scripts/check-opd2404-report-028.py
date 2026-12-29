#!/usr/bin/env python3
"""Replay LCD powerlog events separately from user requests and window layouts."""
from pathlib import Path
import runpy, sys
if not __debug__ or len(sys.argv)>2:
    raise SystemExit("usage: check-opd2404-report-028.py [build-dir]")
summarize=runpy.run_path(str(Path(__file__).with_name('report-opd2404-22G100.py')))['summarize']
prefix='Dec 28 16:18:05.535444 SpringBoard[27] <Debug>: -[SBDisplayPowerLogReporter reportPowerLogEntry:] reporting to powerlog. eventName: WindowMode; payload: {'
body=['    canvasSizeHeight = 2120;', '    canvasSizeWidth = 3000;', '    displayName = LCD;',
      '    nativeSizeHeight = 2120;', '    nativeSizeWidth = 3000;', '    windowingMode = Chamois;',
      '    zoomLevel = Invalid;', '}']
flat=' '.join([prefix]+body)
noise=[flat.replace('LCD','External'),flat.replace('SpringBoard','Preferences'),
       flat.replace('Chamois','Other'),flat.replace('LCD;', 'LCD; displayName = LCD;'),
       prefix,'    '+'a'*1060,*body,prefix,'Preferences[92] <Info>: unrelated',*body]
lines=noise+[prefix,*body,flat.replace('Chamois','Medusa')]
window=summarize(lines,windows_only=True)
assert window=={'main_settings_requests_tail':[], 'observations':{'lcd_window_mode_events':2},
                'lcd_window_mode_tail':['Chamois','Medusa']},window
msgs=['nm-opd-pair28: fmt=540 cc=34323066 route=1 size=510x360 pitch=512/512',
      'nm-opd-blur27: route=1 src=2120x3000 dst=636x900 n=2 why=0 uv=0 fallback=3 logical=2 wide=0',
      'cai-poster28: client=1 kind=2 op=0 err=2 count=128',
      'cai-iris-transport28: step=2 rc=e00002bd','cai-stall28: hangs=1 level=9 awake=1',
      'cai-poll28: low=15 early=10',
      'nm-opd-load28: lane=1 n=256 load=187 clear=59 dc=10 filled=4 reuse=2 reverse=37']
fields=summarize(msgs)['last_driver_fields']
assert fields['nm-opd-pair28']['size']=='510x360'
assert fields['nm-opd-blur27-1']['logical']=='2'
assert fields['cai-poster28-1-2']['err']=='2'
assert fields['cai-iris-transport28']['rc']=='e00002bd'
assert fields['cai-stall28']['hangs']=='1'
assert fields['cai-poll28']['early']=='10'
assert fields['nm-opd-load28-1']['reverse']=='37'
print('PASS 028 LCD powerlog USB/flattened records, cross-sender isolation, no implied pair, seven driver records')
