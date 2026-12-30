#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""macOS 27.3 display archive for muyu: GopFramebuffer, SoftwareAES and a frameless en0 on the original families.

Reduced from UniXNU-sheng scripts/build-gop-legacy-display-27.py. The fixtures hold the vtables of the 26C5035r collection: every
entry of an owned subclass must carry the pointer-authentication diversity the original callers use, inherited entries and family
imports are bound to the original code at its collection address, and no original instruction or vtable changes.
"""
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
from kernel_target import ARCH, IOS_VERSION, TRIPLE

BUILD = '26C5035r'
if (ARCH, IOS_VERSION.split('.')[0], os.environ.get('UNIXNU_IPSW_BUILD'), os.environ.get('UNIXNU_XNU_TARGET')) != ('arm64e', '27', BUILD, 'macosx'):
    raise SystemExit('This display archive is for arm64e macOS 27.3 (26C5035r)')
ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build/native-legacy-display'
OUT.mkdir(parents=True, exist_ok=True)
KITS = ROOT / 'kits/muyu/macos'
FIXTURES = ROOT / 'scripts/data/macos-27.3-26C5035r'
IONET = Path(os.environ['UNIXNU_DEVICE']) / '.cache/IONetworkingFamily-188'
IONET_COMMIT = 'bb910e2b458939f6b1f53c0fa6907f258b431ea4'
RECORDS = ROOT / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837'


def run(cmd, **kw):
    subprocess.run([str(x) for x in cmd], check=True, timeout=300, **kw)


def require(v, why):
    if not v:
        raise SystemExit(why)


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def fixture(name):
    return json.loads((FIXTURES / f'{name}.json').read_text())


def discriminator(name):
    """clang ptrauth_string_discriminator: SipHash-2-4 with the fixed key, modulo 0xffff, plus one."""
    mask = (1 << 64) - 1
    rotl = lambda x, b: ((x << b) | (x >> (64 - b))) & mask  # noqa: E731
    key = bytes([0xb5, 0xd4, 0xc9, 0xeb, 0x79, 0x10, 0x4a, 0x79, 0x6f, 0xec, 0x8b, 0x1b, 0x42, 0x87, 0x81, 0xd4])
    k0, k1 = struct.unpack('<2Q', key)
    v = [0x736f6d6570736575 ^ k0, 0x646f72616e646f6d ^ k1, 0x6c7967656e657261 ^ k0, 0x7465646279746573 ^ k1]

    def rounds(n):
        for _ in range(n):
            v[0] = (v[0] + v[1]) & mask; v[1] = rotl(v[1], 13) ^ v[0]; v[0] = rotl(v[0], 32)
            v[2] = (v[2] + v[3]) & mask; v[3] = rotl(v[3], 16) ^ v[2]
            v[0] = (v[0] + v[3]) & mask; v[3] = rotl(v[3], 21) ^ v[0]
            v[2] = (v[2] + v[1]) & mask; v[1] = rotl(v[1], 17) ^ v[2]; v[2] = rotl(v[2], 32)
    data = name.encode()
    full = len(data) & ~7
    for i in range(0, full, 8):
        m = struct.unpack_from('<Q', data, i)[0]
        v[3] ^= m; rounds(2); v[0] ^= m
    b = len(data) << 56 & mask
    for i, c in enumerate(data[full:]):
        b |= c << (8 * i)
    v[3] ^= b; rounds(2); v[0] ^= b; v[2] ^= 0xff; rounds(4)
    return (v[0] ^ v[1] ^ v[2] ^ v[3]) % 0xffff + 1


def macho(data):
    """Load commands, segments and sections of an arm64e relocatable object."""
    magic, cpu, _, _, count = struct.unpack_from('<5I', data)
    require(magic == 0xfeedfacf and cpu == 0x100000c, 'arm64 Mach-O object')
    commands, segments, offset = [], [], 32
    for _ in range(count):
        command, size = struct.unpack_from('<2I', data, offset)
        commands.append((command, offset, size))
        if command == 0x19:
            nsects = struct.unpack_from('<I', data, offset + 64)[0]
            sections = []
            for i in range(nsects):
                at = offset + 72 + 80 * i
                va, length, fileoff = struct.unpack_from('<QQI', data, at + 32)
                sections.append({'name': data[at:at + 16].rstrip(b'\0').decode(), 'va': va, 'size': length,
                                 'fileoff': fileoff, 'command_offset': at})
            segments.append({'sections': sections})
        offset += size
    return {'commands': commands, 'segments': segments}


def object_symbols(data):
    commands = macho(data)['commands']
    st = next(p for c, p, _ in commands if c == 2)
    sy, count, strings, _ = struct.unpack_from('<4I', data, st + 8)
    found = []
    for i in range(count):
        ix, kind, _, _, va = struct.unpack_from('<IBBHQ', data, sy + i * 16)
        found.append((data[strings + ix:data.index(b'\0', strings + ix)].decode(), va, kind))
    return found


def object_vtable(data, found, name, count):
    """[(symbol, signed word)] of the first count entries of vtable name (authenticated pointer relocations)."""
    va = next(v for n, v, _ in found if n == name)
    entries = {}
    for segment in macho(data)['segments']:
        for sec in segment['sections']:
            if sec['va'] <= va < sec['va'] + sec['size']:
                ro, rc = struct.unpack_from('<2I', data, sec['command_offset'] + 56)
                for i in range(rc):
                    offset, bits = struct.unpack_from('<2I', data, ro + i * 8)
                    if bits >> 27 & 1 and bits >> 25 & 3 == 3 and bits >> 28 == 11:
                        entries[sec['va'] + offset] = (found[bits & 0xffffff][0],
                                                       struct.unpack_from('<Q', data, sec['fileoff'] + offset)[0])
    return [entries.get(va + 16 + i * 8) for i in range(count)]


def compile_kernel(record, src, dst, extra=()):
    """Compile src with the flags of one kernel source file."""
    r = json.loads((RECORDS / record).read_text().strip().rstrip(','))
    cmd, args, i = [], r['arguments'], 0
    while i < len(args):
        value = args[i]
        if value == r['file']:
            cmd.append(src)
        elif value == '-o':
            cmd += ['-o', dst]
            i += 1
        elif value in ('-MF', '-MT', '-MJ') or value == '-Xclang' and args[i + 1].startswith('-W'):
            i += 1
        elif not value.startswith('-W'):
            cmd.append(value)
        i += 1
    run([*cmd, '-Os', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-I', ROOT / '.cache/xnu-work/osfmk', *extra], cwd=r['directory'])


def compile_cpp(src, dst, *extra):
    compile_kernel('iokit/DEVELOPMENT/IOPlatformExpert.cpo.json', src, dst,
                   ['-Wno-unnecessary-virtual-specifier', '-Wno-c99-designator', '-Wno-reorder-init-list',
                    '-Wno-deprecated-enum-enum-conversion', *extra])


def keep_constructor(obj):
    """The class constructors run from MuyuDisplay.cpp, not from the kernel's own list."""
    late = obj.with_suffix('.late.o')
    run(['llvm-objcopy', '--remove-section=__DATA,__mod_init_func', f'--globalize-symbol=__GLOBAL__sub_I_{obj.stem}.cpp', obj, late])
    return late


def bind(obj, cls, abi, families, bound):
    """Check the vtable of cls slot for slot against the collection and collect the original addresses it and obj use."""
    slide, base = int(abi['collection_slide'], 16), abi['base_slots']
    slots = [(int(t, 16), int(d, 16)) for t, d in abi['slots']]
    pure = int(abi['pure_target'], 16)
    known = {n: int(v, 16) + slide for n, v in abi['bindings'].items()}
    data = obj.read_bytes()
    symbols = object_symbols(data)
    own = (f'__ZN{len(cls)}{cls}', f'__ZNK{len(cls)}{cls}')
    entries = object_vtable(data, symbols, f'__ZTV{len(cls)}{cls}', len(slots) + 1)
    require(all(entries[:-1]) and not entries[-1], f'{cls}: exactly {len(slots)} vtable entries')
    used = {n for n, _, k in symbols if k == 1 and (n in known or any(f in n for f in families))}
    owned = 0
    for i, (name, word) in enumerate(entries[:-1]):
        require(word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and word >> 32 & 0xffff == slots[i][1],
                f'{cls} slot {i} ({name}): signed with the original diversity {slots[i][1]:#x}')
        if name.startswith(own):
            owned += 1
            # A qualified call of the base method this slot overrides goes to the original entry.
            tail = name[len(own[0]) if name.startswith(own[0]) else len(own[1]):]
            for used_name in used - set(known):
                if used_name.endswith(tail) and any(used_name == p + f + tail for p in ('__ZN', '__ZNK') for f in families):
                    known[used_name] = slots[i][0] + slide
        elif any(f in name for f in families):
            require(slots[i][0] != pure, f'{cls} slot {i} ({name}): the abstract original slot is implemented')
            require(known.setdefault(name, slots[i][0] + slide) == slots[i][0] + slide, f'{cls} slot {i} ({name}): one original address per name')
            used.add(name)
        else:
            require(i < base, f'{cls} slot {i} ({name}): a kernel method within the IOService slots')
    require(used <= set(known), f'{cls}: imports without an original address: ' + ', '.join(sorted(used - set(known))))
    for name in used:
        require(bound.setdefault(name, known[name]) == known[name], f'{name}: one original address')
    print(f'{cls}: {len(slots)} vtable entries match, {owned} owned, {len(used)} original bindings')


# The header of the opaque original IOMobileFramebufferLegacy class.
abi = fixture('legacy-display')
ABI_PATH = FIXTURES / 'legacy-display.json'
BASE = abi['base_slots']
slots = [(int(t, 16), int(d, 16)) for t, d in abi['slots']]
D, R, N = abi['display'], abi['request'], abi['notify']
PROTOTYPES = abi['prototypes']
by_slot = {slot: name for name, slot in abi['methods'].items()}
pure = {i for i, (t, _) in enumerate(slots) if t == int(abi['pure_target'], 16)}
renames = []
for base, (name, suffix) in abi['names'].items():
    slot = abi['methods'].get(base) or int(base[len('opaque'):])
    require(discriminator(f'_ZN25IOMobileFramebufferLegacy{len(name)}{name}{suffix}') == slots[slot][1], f'{name} has the diversity of slot {slot}')
    renames.append(f'#define {base} {name}\n')
leaves = ' '.join(f'LEAF({i})' for i in abi['leaves'])
MACOS_CONSTANTS = ('#define NATIVE_LEGACY_MACOS 1\n'
    f"static constexpr unsigned kLegacyCurrentSwap={D['current']};\n"
    f"static constexpr unsigned kRequestDropReasons={R.get('drop_reasons', 0)},kRequestSwapInfoA={R.get('swap_info_a', 0)},kRequestSwapInfoB={R.get('swap_info_b', 0)};\n"
    f"static constexpr unsigned kLegacySwapInfoTime={D.get('swap_info_time', 0)},kLegacySwapInfoHeld={D.get('swap_info_held', 0)};\n"
    f"static constexpr unsigned kNotifyAsyncReference={N.get('async_reference', 0)},kNotifyMask={N.get('mask', 0)},kNotifyLastTime={N.get('last_time', 0)};\n"
    )
header = f'''// SPDX-License-Identifier: BSD-2-Clause-Patent
// Opaque ABI storage for the original macOS 27.3 (26C5035r) class, generated from {ABI_PATH.name}. Each original slot is declared
// under a name whose pointer-authentication discriminator is the original slot's diversity (the names below), so original
// callers authenticate the owned subclass's entries. Only qualified base prototypes may be called from source.
#pragma once
#include <IOKit/IOService.h>
#include <libkern/libkern.h>
extern "C" OSObject *native_legacy_default_surface_create(OSObject *,uint32_t,uint32_t);
struct OriginalLegacySwapRequest;
struct OriginalLegacyStateRequest {{uint32_t skipRequested,requested,skipPowered,powered;uint8_t changed;uint8_t pad[11];}};
static constexpr unsigned kLegacyVsyncClients={D['vsync_clients']};
static constexpr unsigned kRequestRect0={R['rect0']},kRequestRect1={R['rect1']},kRequestMasks={R['masks']},kRequestOptions={R['options']},kRequestDims={R['dims']},kRequestSurfaces={R['surfaces']},kRequestNext={R['next']};
#define NATIVE_LEGACY_LEAVES(LEAF) {leaves}
#define NATIVE_LEGACY_DEFAULT_SURFACE 1
#define NATIVE_LEGACY_CANCEL_SWAPS 1
#define NATIVE_LEGACY_PROTECTION_BITS 1
{MACOS_CONSTANTS}static constexpr unsigned kLegacyDefaultSurface={D['default_surface']};
{''.join(renames)}class IOMobileFramebufferLegacy : public IOService {{
 OSDeclareAbstractStructors(IOMobileFramebufferLegacy)
 unsigned char originalPrivate[{abi['instance_size']}-sizeof(IOService)];
public:
 bool installDefaultSurface(uint32_t width,uint32_t height) {{
  auto self=reinterpret_cast<unsigned char *>(this);
  OSObject *root=nullptr,*surface=nullptr;
  memcpy(&surface,self+kLegacyDefaultSurface,sizeof(surface));
  if(surface)return true;
  memcpy(&root,self+{D['surface_root']},sizeof(root));
  if(!root)return false;
  surface=native_legacy_default_surface_create(root,width,height);
  if(!surface)return false;
  // Transfer the factory reference to the family; its stop path releases this field.
  memcpy(self+kLegacyDefaultSurface,&surface,sizeof(surface));
  return true;
 }}
 void installBootDimensions(uint32_t width,uint32_t height) {{
  memcpy(reinterpret_cast<unsigned char *>(this)+{D['width']},&width,4);memcpy(reinterpret_cast<unsigned char *>(this)+{D['height']},&height,4);
 }}
 const OriginalLegacySwapRequest *pendingSwapRequest() const {{
  const OriginalLegacySwapRequest *request=nullptr;
  memcpy(&request,reinterpret_cast<const unsigned char *>(this)+{D['head']},sizeof(request));return request;
 }}
 const OriginalLegacySwapRequest *queuedAfter(const OriginalLegacySwapRequest *request) const {{
  if(!request)return nullptr;
  const OriginalLegacySwapRequest *next=nullptr;
  memcpy(&next,reinterpret_cast<const unsigned char *>(request)+kRequestNext,sizeof(next));return next;
 }}
 // Tail queue: head {D['head']}, tail pointer {D['tail']}, each request's next {R['next']} and previous-link {R['prev']}; the head moves
 // to the current-swap slot {D['current']} for the original completion body.
 bool activateOnlyPendingSwap(const OriginalLegacySwapRequest *request) {{
  auto self=reinterpret_cast<unsigned char *>(this);
  auto bytes=reinterpret_cast<const unsigned char *>(request);
  const void *current=nullptr,*head=nullptr,*tail=nullptr,*next=nullptr,*previous=nullptr;
  memcpy(&current,self+{D['current']},8);memcpy(&head,self+{D['head']},8);memcpy(&tail,self+{D['tail']},8);
  if(!request || current || head!=request)return false;
  memcpy(&next,bytes+{R['next']},8);memcpy(&previous,bytes+{R['prev']},8);
  if(previous!=self+{D['head']})return false;
  if(next) {{
   const void *link=self+{D['head']};
   memcpy(const_cast<unsigned char *>(reinterpret_cast<const unsigned char *>(next))+{R['prev']},&link,8);
  }} else if(tail!=bytes+{R['next']})return false;
  memcpy(self+{D['current']},&request,8);
  if(next) {{memcpy(self+{D['head']},&next,8);}}
  else {{const void *empty=nullptr,*emptyTail=self+{D['head']};memcpy(self+{D['head']},&empty,8);memcpy(self+{D['tail']},&emptyTail,8);}}
  return true;
 }}
 void free() override;
 bool init(OSDictionary *properties=nullptr) override;
 IOReturn setProperties(OSObject *) override;
 void systemWillShutdown(IOOptionBits) override;
 IOService *probe(IOService *,SInt32 *) override;
 bool start(IOService *) override;
 void stop(IOService *) override;
 IOWorkLoop *getWorkLoop() const override;
 IOReturn newUserClient(task_t,void *,UInt32,IOUserClient **) override;
 IOReturn setPowerState(unsigned long,IOService *) override;
'''
for i in range(BASE, len(slots)):
    if i in by_slot:
        header += f' virtual {PROTOTYPES[by_slot[i]]};\n'
    elif i in pure:
        header += f' virtual __attribute__((noreturn)) void opaque{i}()=0;\n'
    else:
        header += f' virtual __attribute__((deprecated("Unclassified ABI: never call from source"))) void opaque{i}();\n'
header += f'}};\nstatic_assert(sizeof(IOMobileFramebufferLegacy)=={abi["instance_size"]},"Actual original instance extent");\n'
(OUT / 'OriginalLegacyFramebufferABI.h').write_text(header)

gop = ROOT / 'drivers/GopFramebuffer/NativeLegacyDisplay.cpp'
aes = ROOT / 'drivers/SoftwareAES/NativeAES.cpp'
display_obj, aes_obj, ethernet_obj = (OUT / f'{n}.o' for n in ('NativeLegacyDisplay', 'NativeAES', 'MuyuEthernet'))

# Apple's published headers declare the reserved slots 2-5 of IONetworkController that the shipped family uses; the SDK's do not.
if not (IONET / 'IONetworkController.h').is_file():
    run(['git', 'clone', '-q', '--depth', '1', '--branch', IONET.name,
         'https://github.com/apple-oss-distributions/IONetworkingFamily.git', IONET])
require(subprocess.check_output(['git', '-C', IONET, 'rev-parse', 'HEAD'], text=True).strip() == IONET_COMMIT, 'IONetworkingFamily-188 is the pinned commit')
include = OUT / 'include/IOKit'
include.mkdir(parents=True, exist_ok=True)
(include / 'network').unlink(missing_ok=True)
(include / 'network').symlink_to(IONET)

net, crypto, hid = fixture('net-ether'), fixture('software-aes'), fixture('hid-device')
require(len({a['kernelcache_sha256'] for a in (abi, net, crypto, hid)}) == 1, 'Fixtures of one collection')
# The swap submit of this family drops every frame, and reports success, until the *requested* word is set. The shared driver names only
# the powered word, so this board compiles a copy that names both (the panel is already lit by the firmware).
state = 'OriginalLegacyStateRequest request={1,0,0,1,1,{}};'
require(gop.read_text().count(state) == 1, 'The firmware power announcement of the display driver')
display_src = OUT / 'src' / gop.name
display_src.parent.mkdir(exist_ok=True)
display = gop.read_text().replace(state, 'OriginalLegacyStateRequest request={0,1,0,1,1,{}};')
# Keep the upstream mapping, bounds checks, transfer barrier and completion path.
# Split the source preparation cost out of the native full-frame path.
def insert_once(text, needle, addition, before=False):
    require(text.count(needle) == 1, 'Unexpected display timing site: ' + needle)
    return text.replace(needle, addition + needle if before else needle + addition)


display = insert_once(display, '        IOMemoryMap *source=memory->map(kIOMapAnywhere|kIOMapReadOnly|kIOMapCopybackCache);',
                      '        const uint64_t muyuMapStart=nowUs();\n', before=True)
flush = '        flush_dcache64((addr64_t)source->getVirtualAddress(),(unsigned)source->getLength(),false);'
require(display.count(flush) == 1, 'Unexpected source cache maintenance')
display = display.replace(flush, """        const uint64_t muyuMapped=nowUs();
        if (nativeFull && half)
            muyu_flush_frame(source->getVirtualAddress(), (unsigned)source->getLength());
        else
            flush_dcache64((addr64_t)source->getVirtualAddress(),(unsigned)source->getLength(),false);
        const uint64_t muyuFlushed=nowUs();""")
display = insert_once(display, '            shadowValid=false;OSSafeReleaseNULL(source);transferred=true;countFormat(9);',
                      '            const uint64_t muyuRelease=nowUs();\n', before=True)
display = insert_once(display, '            shadowValid=false;OSSafeReleaseNULL(source);transferred=true;countFormat(9);',
                      '\n            muyu_mapping_us(muyuMapped-muyuMapStart,muyuFlushed-muyuMapped,nowUs()-muyuRelease);')
start = display.index('static bool convertHalfRows(')
rows = display.index('    for(uint32_t y=0;y<height;++y) {', start)
end = display.index('    return true;', rows)
require('out[x]=0xff000000u|(rv<<16)|(gv<<8)|bv;' in display[rows:end]
        and end < display.index('\n}', start), 'Unexpected half-float conversion loop')
convert = """    const MuyuHalfFrame frame = {static_cast<volatile uint8_t *>(dst), static_cast<const uint8_t *>(src),
                                  dstStride, srcStride, width, height, table};
    muyu_convert_half_frame(&frame);
"""
display_src.write_text(display[:start] + '#include "MuyuHalfFrame.h"\n' + display[start:rows]
                       + convert + display[end:])
compile_cpp(display_src, display_obj, '-I', OUT, '-I', gop.parent, '-I', KITS)
compile_cpp(aes, aes_obj, '-DNATIVE_AES_DARWIN26=1')
compile_cpp(KITS / 'MuyuEthernet.cpp', ethernet_obj, '-I', OUT / 'include', f'-DMUYU_ETHERNET_CONTROLLER_SIZE={net["instance_size"]}')
# Touch: the panel driver of this board and an absolute mouse on IOHIDDevice.
HID, GENI, NVT = ROOT / 'refer/IOHIDFamily', ROOT / 'drivers/QcomGeniSpi', ROOT / 'drivers/ShengNovatekTouch'
for name, headers in (('hid', HID / 'IOHIDFamily'), ('hidsystem', HID / 'IOHIDSystem/IOKit/hidsystem')):
    (include / name).unlink(missing_ok=True)
    (include / name).symlink_to(headers)
(include / 'graphics').mkdir(exist_ok=True)   # IOHIDTypes.h needs one type of IOGraphicsFamily
(include / 'graphics/IOGraphicsTypes.h').write_text('#pragma once\n#include <IOKit/IOTypes.h>\ntypedef struct IOGPoint {SInt16 x, y;} IOGPoint;\n'
    'typedef struct IOGSize {SInt16 width, height;} IOGSize;\ntypedef struct IOGBounds {SInt16 minx, maxx, miny, maxy;} IOGBounds;\n')
# <HIDDriverKit/IOHIDDevice.h> is output of Apple's iig: .cache/HIDDriverKit is a copy from the macOS SDK's Kernel.framework.
run(['python3', ROOT / 'scripts/gen-touch-firmware.py', Path(os.environ['UNIXNU_DEVICE']) / '.cache/firmware/muyu-touch/novatek_nt36532_o81_fw.bin'])
touch_obj, novatek_obj = OUT / 'MuyuTouch.o', OUT / 'NativeNovatekTouch.o'
compile_cpp(KITS / 'MuyuTouch.cpp', touch_obj, '-I', Path(os.environ['UNIXNU_DEVICE']) / '.cache', '-I', OUT / 'include', '-I', NVT, '-idirafter', ROOT / 'scripts/linux',
            '-Wno-missing-designated-field-initializers')
compile_cpp(NVT / 'NativeNovatekTouch.cpp', novatek_obj, '-I', GENI, '-I', ROOT / 'kits/muyu')
TOUCH_C = [GENI / 'GeniSpi.c', NVT / 'NvtProtocol.c', NVT / 'NvtTouchCore.c', ROOT / 'build/native-touch/NvtFirmware.c']
for source in TOUCH_C:
    compile_kernel('osfmk/DEVELOPMENT/startup.o.json', source, OUT / f'{source.stem}.o', ['-mgeneral-regs-only', '-I', GENI])
compile_cpp(KITS / 'MuyuDisplay.cpp', OUT / 'MuyuDisplay.o', '-I', ROOT / 'drivers/Adreno740')
compile_cpp(KITS / 'MuyuDisplaySurface.cpp', OUT / 'MuyuDisplaySurface.o')
compile_cpp(KITS / 'GpuPowerProbe.cpp', OUT / 'GpuPowerProbe.o', '-Wno-error', '-I', ROOT / 'kits/muyu',
            *(x for d in ('drivers/Adreno740', 'kits/ArmSmmu4K', 'kits/AdrenoFirmware', 'kits/AdrenoPM4', 'kits/Sm7675Platform', 'build/sheng-gmu',
                          'build/sheng-gpu-smmu', 'build/adreno740/include') for x in ('-I', ROOT / d)))
compile_kernel('osfmk/DEVELOPMENT/startup.o.json', KITS / 'MuyuDisplayAbsent.c', OUT / 'MuyuDisplayAbsent.o', ['-mgeneral-regs-only'])
compile_kernel('bsd/DEVELOPMENT/kern_exec.o.json', KITS / 'MuyuLog.c', OUT / 'MuyuLog.o', ['-mgeneral-regs-only'])

bound = {}
bind(display_obj, 'NativeLegacyDisplay', abi, ('25IOMobileFramebufferLegacy',), bound)
bind(aes_obj, 'NativeAES', crypto, ('19IOCryptoAccelerator', '16IOAESAccelerator'), bound)
bind(ethernet_obj, 'MuyuEthernet', net, ('19IONetworkController', '20IOEthernetController', '15IONetworkMedium', '18IONetworkInterface',
                                         '19IOEthernetInterface', '13IOOutputQueue'), bound)
bind(touch_obj, 'MuyuTouch', hid, ('11IOHIDDevice',), bound)
slide = int(abi['collection_slide'], 16)
for name, va in abi['bindings'].items():
    if name.startswith('_native_legacy_'):   # the surface code uses some of these
        bound.setdefault(name, int(va, 16) + slide)

# Original functions are reached through an owned stub in kernel text, so the vtables sign and move them like native code; the
# branch target lives in another object to stay a relocation. Data symbols are GOT entries, which keep their absolute value.
text, addresses = '.text\n.p2align 2\n', ''
for name, va in sorted(bound.items()):
    if name.endswith('10gMetaClassE') or name.startswith('__ZTV'):
        addresses += f'.globl {name}\n.set {name}, {va:#x}\n'
    else:
        addresses += f'.globl {name}.original\n.set {name}.original, {va:#x}\n'
        text += f'.globl {name}\n{name}:\n bti c\n b {name}.original\n'
for stem, content in (('original-bindings', text), ('original-addresses', addresses)):
    (OUT / f'{stem}.S').write_text(content)
    run(['xcrun', 'clang', '-target', TRIPLE, '-c', OUT / f'{stem}.S', '-o', OUT / f'{stem}.o'])

archive = OUT / 'libNativeLegacyDisplay.late.a'
archive.unlink(missing_ok=True)
run(['xcrun', 'ar', 'rcs', archive, *(keep_constructor(o) for o in (display_obj, aes_obj, ethernet_obj, touch_obj, novatek_obj)), *(OUT / f'{c.stem}.o' for c in TOUCH_C),
     *(OUT / f'{n}.o' for n in ('MuyuDisplay', 'MuyuDisplaySurface', 'GpuPowerProbe', 'MuyuDisplayAbsent', 'MuyuLog', 'original-bindings', 'original-addresses'))])
sources = [*sorted(gop.parent.glob('*.h')), gop, aes, aes.with_name('OriginalAESABI.h'), *sorted(KITS.glob('*.c*')), *sorted(FIXTURES.glob('*.json'))]
(OUT / 'build-report.json').write_text(json.dumps(dict(
    archive_sha256=sha(archive), kernelcache_sha256=abi['kernelcache_sha256'],
    source_sha256={str(p.relative_to(ROOT)): sha(p) for p in sources}, bindings={n: hex(v) for n, v in bound.items()}), indent=2) + '\n')
