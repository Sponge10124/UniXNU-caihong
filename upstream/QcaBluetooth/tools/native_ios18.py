# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Version-locked native iPadOS 18.6.2 (22G100) Bluetooth routing and image metadata.

Ported from native_ios27.py against the original arm64e bluetoothd from iPadOS 18.6.2
(22G100, UUID 66A04CDE-599C-318C-AE20-804E2538F386). Every address and displaced
instruction was verified by disassembling 22G100 bluetoothd.

Structural differences from iPadOS 27 (24A446):
- DESCRIPTOR_COUNT is 0x111 (273 entries, indices 0..0x110) rather than 0x118.
- Only the legacy LE features callback (initCmdReadLeLocalSupportedFeaturesCB) exists;
  initCmdReadLeAllLocalSupportedFeaturesCB was added in a later OS release. Its prologue
  allocates 0x50 bytes (sub sp, sp, #0x50 for stack-canary save) instead of 0x40/0x60.
- VENDOR_OPS_BYTES is 0x948 (2376 bytes) rather than 0xb08.
- VENDOR_OPCODES does not exist in 18.6.2: VENDOR_HOOKS[3] (0x100a4a7b8) sits directly
  adjacent to REGISTERED_CONTEXT (0x100a4a7c0).
- Three VSC callback registration paths exist (0x10023980c, 0x100239934, 0x100239a18
  for Advanced Sniff Mode Change, which uses w8 instead of w9).
- MODEL_CAPABILITIES vtable slots sit at earlier offsets (0x7c0..0xd50), verified via
  identical arm64e PAC method-name diversities.
- LeBroadcaster::start (ADV_START) allocates 0x70 bytes (sub sp, sp, #0x70) and stores
  the advertising mode at offset 0x88 (ADV_MODE = 0x88) instead of 0x90.
- Native advertising set address cache at 0x100a4eb8d holds 5 seven-byte records
  (memset_s bound 35 at 0x10024affc), so ADV_CAPACITY is 5 rather than 6.
"""
import hashlib
import struct
from pathlib import Path

import native_ios27 as ios
from native_ios27 import (
    BASE,
    CAP_OFFSETS,
    NATIVE_DYLIB,
    PACIBSP,
    RET,
    _inspect,
    add,
    adrp,
    branch,
    cbnz,
    memory,
    mov_w,
    relative,
)

ORIGINAL_SHA256 = '646fb2538d86acbf8cf00e97e5093ecf39a55443d2984934a851edfcd675cc55'
ORIGINAL_UUID = '66A04CDE-599C-318C-AE20-804E2538F386'
CAVE = 0x1009d3840
CAVE_END = 0x1009d4000
DESCRIPTORS = 0x100a3c578
DESCRIPTOR_COUNT = 0x111
SUPPORT_TABLE = 0x100a5f498
SUPPORT_BYTES = 64
LE_FEATURES = 0x100a5f424
FACTORIES = (0x1003aa0a8, 0x1003ab584, 0x1003ab5cc)
CONTROLLER_THUNK = 0x100352210
CONTROLLER_INIT = 0x1003515dc
VIRTUAL_MACHINE_CHECK = 0x10041ba5c
UNKNOWN_PRODUCT_CHECK = 0x1003ab840
HOST_BUFFER_STATUS = 0x1001d9630
HOST_FLOW_UNSUPPORTED = 0x1001d9668
ERRONEOUS_STATUS = 0x1001d9724
ADDRESS_REFRESH = 0x100268058
ADDRESS_REFRESH_TARGET = 0x1002670d4
ADV_ADDRESS_CACHED = 0x10024d688
ADDRESS_FALLBACK = 0x1002683d4
ADDRESS_FINISH = 0x10026825c
ADDRESS_RETURN = 0x100268270
COMMAND_SUBMIT = 0x100031fb8
SET_RANDOM_ADDRESS = 0xa5
REGISTER = 0x100239610
REGISTERED_CHIP = 0x100a3dfdc
REGISTERED_CONTEXT = 0x100a4a7c0
VENDOR_INIT = 0x1002394b8
VENDOR_SITE = 0x1002394d8
VENDOR_EPILOGUE = 0x1002395e8
VENDOR_CHIP = 0x100a49d60
VENDOR_OPS = 0x100a49e70
VENDOR_OPS_BYTES = 0x948
VENDOR_HOOKS = (0x100a49690, 0x100a496b8, 0x100a49340, 0x100a4a7b8)
# (entry, patch_site, epilogue, generic_global, displaced_sub_insn)
CALLBACKS = (
    (0x10023980c, 0x100239830, 0x100239918, 0x100a4a7e8, 0x51000509),
    (0x100239934, 0x100239958, 0x1002399fc, 0x100a4a960, 0x51000509),
    (0x100239a18, 0x100239a3c, 0x100239aac, 0x100a4a8a0, 0x51000508),
)
OPTIONAL_STEP = 0x1001d89d4
CHAIN_NEXT = 0x1002997d0
CHAIN_CONTEXT = 0x100a492d8
MODEL_GETTER = 0x100007fd4
MODEL_VTABLE = 0x1009e6db0
# Model slots verified by matching arm64e PAC method-name diversities against iOS 27 / macOS 27.
MODEL_CAPABILITIES = dict(
    ext_adv=0x7c0,
    periodic_adv=0x7c8,
    periodic_sync=0x7d0,
    past_sender=0x7d8,
    past_recipient=0x7e0,
    ext_scan=0x848,
    enhanced_connection=0x850,
    spec_adv=0x860,
    coded_phy=0x900,
    phy_2m=0x910,
    adv_sets=0xd50,
)
EXPECTED_DIVERSITIES = dict(
    ext_adv='0x72f9',
    periodic_adv='0xe7eb',
    periodic_sync='0xf53c',
    past_sender='0xc042',
    past_recipient='0xfd9',
    ext_scan='0x5842',
    enhanced_connection='0x8b17',
    spec_adv='0x84f5',
    coded_phy='0x8393',
    phy_2m='0x163c',
    adv_sets='0x74ff',
)
H4_PRESTOP = 0x1001b29f4
ROOT_KEY_STORE_CHECK = 0x100711c10
ROOT_KEY_FAILURE = 0x100711cec
ROOT_KEY_LOAD_RESULT = 0x100711da4
ROOT_KEY_READS = (
    0x100711700,
    0x1007117c4,
    0x100711884,
    0x1007118d4,
    0x100711960,
    0x100711c44,
)
ROOT_KEY_WRITES = (
    0x100711770,
    0x100711830,
    0x100711994,
    0x100711a6c,
    0x100711ab0,
    0x100711b58,
    0x100711be0,
    0x100711cbc,
)
TRANSPORT = 0x100a3c4e8
H4_TABLE = 0x100a3bd40
NATIVE_STATE = 0x100a63f80
NATIVE_STATE_BYTES = 128
ADV_START = 0x10067e260
ADV_START_DISPLACED = 0xd101c3ff  # sub sp, sp, #0x70
ADV_MODE = 0x88
ADV_CAPACITY = 5  # 0x10024aff0..24b000: seven-byte records at 0x100a4eb8d, memset_s bound 35
FEATURE_CALLBACKS = (
    (0, 0x1001d8f44, 0x1001d9040, 0x1001d9050, 1),
)
ADVANCE = 0x1001d607c
LEGACY_STEP = 0x10088e496  # "initCmdReadLeLocalSupportedFeaturesCB"
ALL_STEP = 0x10088e496     # kind 1 does not exist in 18.6.2
NATIVE_BINDINGS = dict(
    STATE=NATIVE_STATE,
    STATE_BYTES=NATIVE_STATE_BYTES,
    DESCRIPTORS=DESCRIPTORS,
    DESCRIPTOR_COUNT=DESCRIPTOR_COUNT,
    SUPPORT_TABLE=SUPPORT_TABLE,
    SUPPORT_BYTES=SUPPORT_BYTES,
    LE_FEATURES=LE_FEATURES,
    SUBMIT=COMMAND_SUBMIT,
    ADVANCE=ADVANCE,
    CHAIN_FAIL=0x100299854,
    CHAIN_CONTEXT=CHAIN_CONTEXT,
    INIT_SUBMIT_FLAG=0x100a5f47c,
    MODEL=MODEL_GETTER,
    SET_EXT_ADV=0x10024b7f8,
    SET_SPEC_ADV=0x10024b7ec,
    SET_ADV_HANDLES=0x10024b814,
    SET_ENH_CONNECTION=0x10025c8cc,
    SET_EXT_SCAN=0x1002706fc,
    SET_EXT_SCAN_HCI=0x10027068c,
    SET_CODED_SCAN=0x1002707cc,
    SET_PERIODIC_ADV=0x10024ce04,
    SET_PERIODIC_SYNC=0x100150ac8,
    CACHE_EXT_ADV=0x100a57068,
    CACHE_EXT_SCAN=0x100a57058,
    CACHE_SPEC_ADV=0x100a571d0,
    CACHE_ENH_CONNECTION=0x100a571e0,
    CACHE_PERIODIC_ADV=0x100a57078,
    CACHE_PERIODIC_SYNC=0x100a57088,
    CACHE_PAST_SEND=0x100a57098,
    CACHE_PAST_RECV=0x100a570a8,
    CACHE_CODED_PHY=0x100a57188,
    CACHE_PHY_2M=0x100a3e518,
    LEGACY_STEP=LEGACY_STEP,
    ALL_STEP=ALL_STEP,
    MODEL_MULTIPLE_ADV=0xa0,
    ADV_MODE=ADV_MODE,
    ADV_CAPACITY=ADV_CAPACITY,
    ID_ADV_SETS=0xd1,
)
BZERO = 0x1007cc360


class NativeImage(ios.NativeImage):
    """Native routing, root-key, H4 shutdown and capability adapter for iPadOS 18.6.2."""

    def __init__(self, path):
        _inspect.Image.__init__(self, path)
        if hashlib.sha256(self.data).hexdigest() != ORIGINAL_SHA256:
            raise ValueError('bluetoothd must match the locked iPadOS 18.6.2 (22G100) original SHA-256')
        if self.uuid != ORIGINAL_UUID or self.subtype != 0x80000002:
            raise ValueError('bluetoothd UUID or arm64e subtype differs')
        self.original = self.data
        self.data = bytearray(self.data)
        self.cursor = CAVE
        self.patches = []
        self.entries = {}
        self.fixups = self.chained_fixups()
        start, end = self.offset(CAVE), self.offset(CAVE_END - 1) + 1
        if any(self.data[start:end]):
            raise ValueError('executable tail is occupied')
        for section in self.sections:
            if max(CAVE, section['address']) < min(CAVE_END, section['address'] + section['size']):
                raise ValueError('executable tail overlaps a section')
        text = next(s for s in self.segments if s[0] == '__TEXT')
        if CAVE_END > text[1] + text[4]:
            raise ValueError('executable tail is not file-backed __TEXT')
        if self.stubs.get('_bzero') != BZERO:
            raise ValueError('bzero import differs')

    def emit(self, name, words):
        start = self.cursor
        if start + 4 * len(words) > CAVE_END:
            raise ValueError('native trampoline tail exhausted')
        self.put(start, [word(start + n * 4) if callable(word) else word for n, word in enumerate(words)])
        self.cursor += 4 * len(words)
        self.entries[name] = hex(start)
        return start

    def capability_slots(self):
        result = {}
        for name, slot in MODEL_CAPABILITIES.items():
            address = MODEL_VTABLE + slot
            raw = self.fixups.get(address)
            if raw is None or raw >> 62 != 2 or (raw >> 49) & 3 != 0:
                raise ValueError(f'{name} is not an authenticated IA rebase')
            result[name] = dict(
                slot=hex(slot),
                address=hex(address),
                target=hex(self.base + (raw & 0xffffffff)),
                diversity=hex((raw >> 32) & 65535),
                address_diversity=bool((raw >> 48) & 1),
            )
        ours = {name: slot['diversity'] for name, slot in result.items()}
        if ours != EXPECTED_DIVERSITIES:
            raise ValueError(f'model capability slots differ: {ours}')
        return result

    def descriptor(self, opcode):
        matches = []
        for index in range(DESCRIPTOR_COUNT):
            va = DESCRIPTORS + index * 24
            op, bits = struct.unpack_from('<HH', self.data, self.offset(va) + 2)
            if op == opcode:
                matches.append((index, bits))
        if len(matches) != 1:
            raise ValueError(f'opcode {opcode:#x} has no unique native descriptor')
        return matches[0]

    def here(self, va, count=1):
        return [self.word(va + 4 * n) for n in range(count)]

    def vendor_routing(self):
        if self.descriptor(0x2005) != (SET_RANDOM_ADDRESS, 0x1910):
            raise ValueError('LE Set Random Address descriptor differs')
        if self.descriptor(0x203b) != (NATIVE_BINDINGS['ID_ADV_SETS'], 0x2480):
            raise ValueError('LE Read Number of Supported Advertising Sets descriptor differs')
        for site in FACTORIES:
            self.put(site, [mov_w(1, 0)], [mov_w(1, 15)])
        # Every product's factory branch reaches this thunk: the board has a standard
        # H4 controller whatever product identity the OS image carries.
        entry = self.emit('controller_type', [mov_w(1, 0),
            lambda pc: branch(pc, CONTROLLER_INIT)])
        self.put(CONTROLLER_THUNK, [branch(CONTROLLER_THUNK, entry)],
                 [branch(CONTROLLER_THUNK, CONTROLLER_INIT)])
        # No factory branch lists the board's product, which would leave the model null
        # and crash the daemon. Fall through into the last constructor call instead.
        self.put(UNKNOWN_PRODUCT_CHECK, [0xd503201f], [0x340002a0])
        # The board's ADT carries vmm-present for other components. This daemon reads it
        # as "skip chip initialization", so the controller would never be booted.
        check = self.here(VIRTUAL_MACHINE_CHECK, 4)
        if check[0] & 0x9f00001f != 0x90000008 or check[1] & 0xffc003ff != 0xf9400108 or check[2] != 0xb100051f:
            raise ValueError('virtual machine check differs')
        self.put(VIRTUAL_MACHINE_CHECK, [mov_w(0, 0), RET], check[:2])
        # Host flow control and erroneous data reporting are optional for the stack.
        # The callbacks still log a rejection; initialization continues without them.
        self.put(HOST_BUFFER_STATUS, [0xaa1f03e0], [0xaa1303e0])
        self.put(HOST_FLOW_UNSUPPORTED, [0xd503201f], [0x540001c1])
        self.put(ERRONEOUS_STATUS, [0xaa1f03e0], [0xaa1303e0])
        # A scan can be queued while the native refresh still sends its per-set addresses, and
        # its own address is random: enabling it without 0x2005 returns Invalid Parameters.
        # Queue the same address first. The native completion stays on the last 0x2005.
        if self.here(ADDRESS_REFRESH + 16, 2) != [0x39400268, 0x7100051f]:
            raise ValueError('address refresh register use differs')
        start = self.cursor
        skip = start + 8 * 4
        entry = self.emit('address_first', [lambda pc: branch(pc, ADDRESS_REFRESH_TARGET, True), 0x39400268,
            lambda pc: 0x34000008 | relative(pc, skip, 19) << 5, 0x91000668, 0xf90003e8,
            0xaa1f03e1, mov_w(0, SET_RANDOM_ADDRESS), lambda pc: branch(pc, COMMAND_SUBMIT, True),
            lambda pc: branch(pc, ADDRESS_REFRESH + 4)])
        self.put(ADDRESS_REFRESH, [branch(ADDRESS_REFRESH, entry)],
                 [branch(ADDRESS_REFRESH, ADDRESS_REFRESH_TARGET, True)])
        # The refresh caches each set's address even when the controller rejects it because the
        # set does not exist yet (0x42). Starting that set then skips 0x2035 as already current,
        # and enabling it returns Invalid Parameters forever. Always send the address.
        self.put(ADV_ADDRESS_CACHED, [0xd503201f], [0x54000320])
        # When no resolvable address can be generated, the refresh falls back and returns without
        # clearing its busy flag, so the next advertising update restarts the daemon after 10 s
        # (reason 4074). Leave through the native finish that a refresh without 0x2005 uses.
        self.put(ADDRESS_FALLBACK, [branch(ADDRESS_FALLBACK, ADDRESS_FINISH)],
                 [branch(ADDRESS_FALLBACK, ADDRESS_RETURN)])
        # Preserve the native bound (1..6000), adding exactly type zero.
        start = self.cursor
        entry = self.emit('registration', [lambda pc: cbnz(pc, 0, start + 8),
            lambda pc: branch(pc, REGISTER + 16), 0x51000409,
            lambda pc: branch(pc, REGISTER + 4)])
        self.put(REGISTER, [branch(REGISTER, entry)], [0x51000409])

        # The original frame and PACIBSP are already in effect. Only type zero
        # skips vendor backend setup. Standard HCI initialization stays native.
        # Note: 18.6.2 has no VENDOR_OPCODES field; VENDOR_HOOKS[3] is directly
        # adjacent to REGISTERED_CONTEXT.
        start = self.cursor
        words = [None] + self.address_words(0, VENDOR_OPS) + [mov_w(1, VENDOR_OPS_BYTES),
                  lambda pc: branch(pc, BZERO, True)]
        for address in VENDOR_HOOKS:
            words.extend([lambda pc, a=address: adrp(pc, 8, a),
                          memory(0xf9000000, 31, 8, address & 4095, 8)])
        words.extend([mov_w(0, 0), lambda pc: branch(pc, VENDOR_EPILOGUE)])
        original = start + 4 * len(words)
        words[0] = lambda pc: cbnz(pc, 0, original)
        words.extend([0x51000408, lambda pc: branch(pc, VENDOR_SITE + 4)])
        entry = self.emit('vendor_init', words)
        self.put(VENDOR_SITE, [branch(VENDOR_SITE, entry)], [0x51000408])

        for n, (_, site, epilogue, _, displaced) in enumerate(CALLBACKS):
            start = self.cursor
            entry = self.emit(f'callbacks_{n}', [lambda pc, t=start + 8: cbnz(pc, 8, t),
                lambda pc, t=epilogue: branch(pc, t), displaced,
                lambda pc, t=site + 4: branch(pc, t)])
            self.put(site, [branch(site, entry)], [displaced])

        # This optional standard command is absent on some QCA revisions.
        # Use the native support bitmap and real chain-next operation.
        index, bits = self.descriptor(0x0c5b)
        if (index, bits) != (0x7c, 0x1208):
            raise ValueError('optional command descriptor differs')
        byte, mask = bits >> 8, bits & 255
        if byte >= SUPPORT_BYTES or mask != 8:
            raise ValueError('optional command support bit differs')
        address = SUPPORT_TABLE + byte
        start = self.cursor
        entry = self.emit('optional_0c5b', [lambda pc: adrp(pc, 16, address),
            memory(0x39400000, 16, 16, address & 4095, 1),
            lambda pc: 0x36180010 | relative(pc, start + 20, 14) << 5,
            0xd100c3ff, lambda pc: branch(pc, OPTIONAL_STEP + 8),
            lambda pc: adrp(pc, 8, CHAIN_CONTEXT),
            memory(0xf9400000, 0, 8, CHAIN_CONTEXT & 4095, 8),
            0xd50323ff,  # authenticate the original PACIBSP before tail call
            lambda pc: branch(pc, CHAIN_NEXT)])
        if self.word(OPTIONAL_STEP) != PACIBSP:
            raise ValueError('optional step entry differs')
        site = OPTIONAL_STEP + 4  # retain the original indirect-call landing pad
        self.put(site, [branch(site, entry)], [0xd100c3ff])
        return self

    def volatile_root_keys(self):
        # readRootKeys restarts the daemon when the keychain is unavailable. Continue with
        # generated keys instead; stored keys are used whenever the keychain answers.
        for site in ROOT_KEY_READS:
            word = self.word(site)
            if word & 0xff00001f != 0x54000001:
                raise ValueError(f'root key read branch differs at {site:#x}')
            target = site + ((word >> 5 & 0x7ffff) << 2)
            self.put(site, [branch(site, target)], [word])
        for site in ROOT_KEY_WRITES:
            word = self.word(site)
            if word & 0xff00001f != 0x34000000:
                raise ValueError(f'root key write branch differs at {site:#x}')
            offset = word >> 5 & 0x7ffff
            offset = offset - (1 << 19) if offset >> 18 else offset
            self.put(site, [branch(site, site + (offset << 2))], [word])
        # Remaining key stores and loads cannot fail startup: no restart, and success returned.
        word = self.word(ROOT_KEY_STORE_CHECK)
        if word & 0xff00001f != 0x35000000:
            raise ValueError('root key store check differs')
        self.put(ROOT_KEY_STORE_CHECK, [0xd503201f], [word])
        self.put(ROOT_KEY_FAILURE, [mov_w(24, 0)], [mov_w(24, 0x82)])
        self.put(ROOT_KEY_LOAD_RESULT, [0xaa1f03f8], [0xaa0003f8])
        return self

    def h4_shutdown(self):
        # The stock pre-stop handles none and USBSRS, but dereferences +0x60 for
        # H4. The actual H4 table has no such extension. Its regular close
        # callback remains installed and is called by native stack teardown.
        if self.word(H4_TABLE) != 1 or struct.unpack_from('<Q', self.data, self.offset(H4_TABLE) + 0x60)[0]:
            raise ValueError('native H4 table or empty pre-stop extension differs')
        expected = [adrp(H4_PRESTOP, 8, TRANSPORT),
                    memory(0xf9400000, 8, 8, TRANSPORT & 4095, 8),
                    memory(0xb9400000, 9, 8, 0, 4)]
        if self.here(H4_PRESTOP, 3) != expected:
            raise ValueError('native pre-stop transport lookup differs')
        start = self.cursor
        entry = self.emit('h4_prestop', [lambda pc: adrp(pc, 8, TRANSPORT), expected[1], expected[2],
            0x7100053f,  # cmp w9, #1
            lambda pc: 0x54000001 | relative(pc, start + 24, 19) << 5,
            RET, lambda pc: branch(pc, H4_PRESTOP + 12)])
        self.put(H4_PRESTOP, [branch(H4_PRESTOP, entry)], expected[:1])
        return self

    def capability_adapter(self):
        # Reserve virtual zero-fill storage; no file section or fixup occupies it.
        segment = next(s for s in self.segments if s[0] == '__DATA')
        if not segment[1] <= NATIVE_STATE or NATIVE_STATE + NATIVE_STATE_BYTES > segment[1] + segment[2]:
            raise ValueError('native capability storage is outside writable data')
        for section in self.sections:
            if max(NATIVE_STATE, section['address']) < min(NATIVE_STATE + NATIVE_STATE_BYTES,
                                                          section['address'] + section['size']):
                raise ValueError('native capability storage overlaps a section')
        self.capability_slots()  # verify authenticated USERLAND24 rebases & PAC diversities
        for name, slot in MODEL_CAPABILITIES.items():
            address = NATIVE_STATE + CAP_OFFSETS[name]
            op, scale = (0xb9400000, 4) if name == 'adv_sets' else (0x39400000, 1)
            getter = self.emit('get_' + name, [0xd503245f,
                lambda pc, a=address: adrp(pc, 8, a),
                memory(op, 0, 8, address & 4095, scale), RET])
            raw = self.fixups[MODEL_VTABLE + slot]
            # dyld signs the new rebase using its original key and diversity.
            new = (raw & 0xffffffff00000000) | (getter - self.base)
            self.put(MODEL_VTABLE + slot, [new & 0xffffffff, new >> 32],
                     [raw & 0xffffffff, raw >> 32])

        publisher = self.emit('publish', [PACIBSP, 0xa9bf7bfd, 0x910003fd,
            lambda pc: adrp(pc, 16, NATIVE_STATE),
            memory(0xf9400000, 16, 16, NATIVE_STATE & 4095, 8),
            0xd63f0a1f,  # blraaz x16; library function pointer is signed IA/0
            0xa8c17bfd, 0xd65f0fff])
        for kind, entry, tail, epilogue, parameter in FEATURE_CALLBACKS:
            displaced = self.word(entry + 4)
            if self.word(entry) != PACIBSP or displaced != 0xd10143ff:
                raise ValueError('native feature callback prologue differs')
            capture = self.emit(f'features_{kind}', [lambda pc: adrp(pc, 8, NATIVE_STATE),
                memory(0xb9000000, 0, 8, (NATIVE_STATE & 4095) + 64, 4),
                mov_w(9, kind), memory(0xb9000000, 9, 8, (NATIVE_STATE & 4095) + 68, 4),
                memory(0xf9000000, parameter, 8, (NATIVE_STATE & 4095) + 72, 8),
                displaced, lambda pc, e=entry: branch(pc, e + 8)])
            self.put(entry + 4, [branch(entry + 4, capture)], [displaced])
            name = ALL_STEP if kind else LEGACY_STEP
            expected = [adrp(tail, 1, name), add(1, 1, name & 4095), mov_w(0, 0),
                        branch(tail + 12, ADVANCE, True)]
            self.put(tail, [branch(tail, publisher, True), branch(tail + 4, epilogue),
                            0xd503201f, 0xd503201f], expected)

        # Refresh the constructor's pre-probe choice before native GAP init.
        prepare = self.emit('prepare_advertising', [0xa9bf7be0,
            lambda pc: adrp(pc, 16, NATIVE_STATE),
            memory(0xf9400000, 16, 16, (NATIVE_STATE & 4095) + 8, 8), 0xd63f0a1f,
            0xa8c17be0, ADV_START_DISPLACED, lambda pc: branch(pc, ADV_START + 8)])
        if self.word(ADV_START) != PACIBSP:
            raise ValueError('native broadcaster entry differs')
        self.put(ADV_START + 4, [branch(ADV_START + 4, prepare)], [ADV_START_DISPLACED])

        # Appending preserves every existing import ordinal. __TEXT already has
        # executable tail room, so no segment or __LINKEDIT relocation is needed.
        at = self.load_commands_end
        size = (24 + len(NATIVE_DYLIB) + 1 + 7) & ~7
        first_section = min(s['offset'] for s in self.sections if s['segment'] == '__TEXT')
        if at + size > first_section or any(self.data[at:at + size]):
            raise ValueError('no empty load-command room for native library')
        command = struct.pack('<6I', 0xc, size, 24, 2, 0x10000, 0x10000) + NATIVE_DYLIB
        words = struct.unpack('<' + 'I' * (size // 4), command.ljust(size, b'\0'))
        self.put(self.base + at, words, [0] * len(words))
        count, total = struct.unpack_from('<II', self.data, 16)
        self.put(self.base + 16, [count + 1, total + size], [count, total])
        self.entries['capability_state'] = hex(NATIVE_STATE)
        self.entries['library'] = NATIVE_DYLIB.decode()
        return self

    def report(self):
        return dict(
            input_sha256=ORIGINAL_SHA256,
            input_uuid=self.uuid,
            output_sha256=hashlib.sha256(self.data).hexdigest(),
            stage='native-capability-adapter' if 'library' in self.entries else 'vendor-routing-and-h4-shutdown',
            adapter_ready='library' in self.entries,
            hardware_verified=False,
            cave_start=hex(CAVE),
            cave_end=hex(self.cursor),
            entries=self.entries,
            patches=self.patches,
            capability_slots=self.capability_slots(),
            pending=([] if 'library' in self.entries else ['native capability publication'])
            + ['payload installation and device verification'],
        )


def layout_header():
    """Generate the shared private ABI for the version-locked adapter library."""
    lines = [
        '/* Generated by native_ios18.py; external Apple image stays local. */',
        '#ifndef QBT_IOS18_LAYOUT_H',
        '#define QBT_IOS18_LAYOUT_H',
        '#include <stdint.h>',
        '#include <stddef.h>',
    ]
    lines += [f'#define QBT_{name} 0x{address:x}ULL' for name, address in NATIVE_BINDINGS.items()]
    lines += ['#define QBT_NATIVE_UUID {' + ','.join(
        f'0x{b:02x}' for b in bytes.fromhex(ORIGINAL_UUID.replace('-', ''))) + '}']
    lines += ['struct qbt_native_state {',
              '    void (*publish)(void);',
              '    void (*prepare)(void *);']
    lines += [f'    uint8_t {name};' for name in MODEL_CAPABILITIES if name != 'adv_sets']
    lines += ['    uint8_t reserved[2];',
              '    uint32_t adv_sets;',
              '    uint8_t reserved_tail[32];',
              '    uint32_t status, kind;',
              '    uintptr_t parameters;',
              '};']
    for name, offset in CAP_OFFSETS.items():
        lines += [f'_Static_assert(offsetof(struct qbt_native_state, {name}) == {offset}, "{name} ABI");']
    lines += ['_Static_assert(offsetof(struct qbt_native_state, status) == 64, "status ABI");',
              '_Static_assert(offsetof(struct qbt_native_state, parameters) == 72, "parameters ABI");',
              '#endif', '']
    return '\n'.join(lines)


if __name__ == '__main__':
    import argparse
    import json
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('image', type=Path, help='original arm64e iPadOS 18.6.2 (22G100) bluetoothd')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    image = NativeImage(args.image).vendor_routing().volatile_root_keys().h4_shutdown().capability_adapter()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(image.data)
    report = args.output.with_suffix(args.output.suffix + '.json')
    report.write_text(json.dumps(image.report(), indent=2) + '\n')
    print(f'Native iPadOS 18.6.2 capability adapter: {args.output}; report: {report}')
