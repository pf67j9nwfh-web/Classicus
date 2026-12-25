#!/usr/bin/python
"""tbepatch.py <TruBlueEnvironment of 10.4> <out>: makes it loadable under Rosetta on Mac OS X 10.4, 10.5 and 10.6.
 - imports that 10.6 doesn't have are looked up dynamically (rhost.dylib and the shim have them): machopatch.py
 - __BLUEMEM (Mac OS 9's memory) starts at 0x1000: rhost.dylib adds page 0
 - the ROM goes to 0xff800000L: Rosetta doesn't let anything be at 0xffe00000L and above. The engine shows it to Mac OS 9 at 0xffc00000L too
 - segments without contents get a page in the file: Rosetta ignores them otherwise"""
import array, os, struct, sys          # Python 2.3 of 10.4 has to do
src, dst = sys.argv[1:3]
mp = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'machopatch.py')
if os.spawnv(os.P_WAIT, sys.executable, [sys.executable, mp, src, dst + '.new', '__CFTimeZoneGetNextDSTSwitch', '_CGSRetainGenericObj',
             '__FSSetBlueBoxVolume', '_CPLAddPrinterToClassic']): sys.exit(1)
b = array.array('c', open(dst + '.new', 'rb').read()); os.unlink(dst + '.new')
def get(f, o): return struct.unpack('>' + f, b[o:o + struct.calcsize('>' + f)].tostring())
def put(f, o, *v): x = struct.pack('>' + f, *v); b[o:o + len(x)] = array.array('c', x)
MOVE = {'__BLUEMEM': (0x1000, 0x3ffff000), '__BLUEROM': (0xff800000L, 0x3ec000)}
empty = []; o = 28
for i in range(get('I', 16)[0]):
    cmd, size = get('2I', o)
    if cmd == 1:        # LC_SEGMENT
        name = b[o + 8:o + 24].tostring().rstrip('\0'); va, vs, fo, fs, mp, ip, ns, fl = get('8I', o + 24)
        if name in MOVE:
            na, nz = MOVE[name]; put('2I', o + 24, na, nz)
            for k in range(ns):
                q = o + 56 + 68 * k; sa, sz = get('2I', q + 32); put('2I', q + 32, name == '__BLUEMEM' and na or sa - va + na, min(sz, nz))
        if fs == 0 and name.startswith('__BLUE'): empty.append(o)
    o += size
b.fromstring('\0' * (-len(b) % 4096))
for o in empty: put('2I', o + 32, len(b), 0x1000)
b.fromstring('\0' * 4096)
for a, old, new in ((0x5e07f640, 0xffc00000L, 0xff800000L), (0x5e02eabc, 0x3d80ffc0, 0x3d80ff80), (0x5e02eab0, 0x3f60fffe, 0x3f60ffbe), (0x5e00baf4, 0x3d80fffe, 0x3d80ffbe)):    # where the ROM is
    if get('I', a - 0x5e002000)[0] != old: sys.exit('tbepatch: unexpected contents at %x' % a)
    put('I', a - 0x5e002000, new)
open(dst, 'wb').write(b.tostring()); os.chmod(dst, 0755)
