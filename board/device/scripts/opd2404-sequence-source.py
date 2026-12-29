#!/usr/bin/env python3
"""Stage a diagnostic-only XNU translation unit without changing the shared source tree."""
from pathlib import Path
import sys

def stage(source: Path, dest: Path):
    original = source.read_text()
    name = 'kdebug_trace64(__unused struct proc *p, struct kdebug_trace64_args *uap,'
    guard = 'if (_kernel_only_event(uap->code)) {\n\t\treturn EPERM;\n\t}'
    send = '\n\tkernel_debug_internal(uap->code, (uintptr_t)uap->arg1,'
    assert original.count(name)==1 and original.count(guard+send)==1
    start = original.index(name)
    assert 'kdebug_enable == 0' in original[start:original.index(guard+send)]
    # No arguments from keys, signpost strings, or general syscall activity.
    # Only named, scalar HID/UI markers are used. Leave the original kdebug
    # filter, permission checks, event emission and return value intact.
    notice = r"""
    /* OPD2404, 22G100 instrumented kernel only. */
    switch (uap->code) {
    case 0x05238100: case 0x05238144: case 0x0523814a: case 0x05238044:
    case 0x052380c0: case 0x05238080: case 0x2b8a0004: case 0x2b870104:
    case 0x2b8701a8: case 0x2b870180: case 0x2b87010c: case 0x2b8701e0:
    case 0x2b8700f4: case 0x2b8700f8: case 0x2b8701ac:
    case 0x2b840344: case 0x2b840340: case 0x2b840350:
        if (p != PROC_NULL) {
            extern void opd_touch_signpost(unsigned, uint32_t, uint64_t, uint64_t, uint64_t, uint64_t);
            const bool spring = strcmp(p->p_comm, "SpringBoard") == 0;
            if (spring || strcmp(p->p_comm, "backboardd") == 0) {
                opd_touch_signpost(spring, uap->code, uap->arg1, uap->arg2, uap->arg3, uap->arg4);
            }
        }
        break;
    default:
        break;
    }"""
    edited = original.replace(guard+send,guard+notice+send)
    assert edited.replace(notice,'')==original and source.resolve()!=dest.resolve()
    dest.write_text(edited)

if __name__=='__main__':
    stage(*(Path(s) for s in sys.argv[1:]))
