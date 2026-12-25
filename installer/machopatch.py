#!/usr/bin/python
"""Classicus: patch the 32-bit PowerPC code of a Mach-O file (thin or universal) without changing its size.
  - imports missing on Mac OS X 10.5 are resolved by dynamic (flat) lookup, i.e. from a Classicus library;
  - --add-dylib PATH adds an LC_LOAD_DYLIB in the free space after the load commands (--weak: LC_LOAD_WEAK_DYLIB, so
    the program also starts when the library is missing).
Usage: machopatch.py <in> <out> [--weak] [--add-dylib PATH] [symbol ...]"""
import struct, sys

LC_SYMTAB, LC_LOAD_DYLIB = 0x2, 0xc
DYNAMIC_LOOKUP_ORDINAL = 0xfe
LC_LOAD_WEAK_DYLIB = 0x80000018L
weak = False

class Error(Exception): pass

def patch_thin(b, add, want):
    """b: one thin big-endian 32-bit Mach-O; returns it patched (same length)"""
    magic, cpu, sub, ftype, ncmds, sizecmds, flags = struct.unpack('>7I', b[:28])
    if magic != 0xfeedfaceL: raise Error('not a 32-bit PowerPC Mach-O')
    size0 = len(b); off = 28; symoff = None; firstsect = size0; dylibs = []
    for i in range(ncmds):
        cmd, size = struct.unpack('>2I', b[off:off+8])
        if cmd == LC_SYMTAB: symoff, nsyms, stroff, strsize = struct.unpack('>4I', b[off+8:off+24])
        if cmd == 1:   # LC_SEGMENT: the first section's file offset limits the room for load commands
            nsects = struct.unpack('>I', b[off+48:off+52])[0]
            for s in range(nsects):
                so = off + 56 + 68 * s
                foff = struct.unpack('>I', b[so+40:so+44])[0]
                if foff: firstsect = min(firstsect, foff)
        if cmd in (LC_LOAD_DYLIB, 0x80000018L, 0x18):
            n = struct.unpack('>I', b[off+8:off+12])[0]
            dylibs.append(b[off+n:off+size].split('\0')[0])
        off += size
    if add and add in dylibs: raise Error('already patched')
    if want:
        if symoff is None: raise Error('no symbol table')
        left = list(want)
        for i in range(nsyms):
            e = symoff + 12 * i
            strx, ntype, sect, desc, value = struct.unpack('>IBBHI', b[e:e+12])
            name = b[stroff+strx:b.index('\0', stroff+strx)]
            if name in want and (ntype & 0x0e) == 0:   # N_UNDF
                desc = (desc & 0x00ff) | (DYNAMIC_LOOKUP_ORDINAL << 8)
                b = b[:e] + struct.pack('>IBBHI', strx, ntype, sect, desc, value) + b[e+12:]
                if name in left: left.remove(name)
        if left: raise Error('imports not found: %s' % ' '.join(left))
    if add:
        path = add + '\0'
        size = (24 + len(path) + 3) & ~3
        cmd = struct.pack('>6I', weak and LC_LOAD_WEAK_DYLIB or LC_LOAD_DYLIB, size, 24, 2, 0x10000, 0x10000) + path + '\0' * (size - 24 - len(path))
        end = 28 + sizecmds
        if end + size > firstsect or b[end:end+size] != '\0' * size: raise Error('no free space after the load commands')
        b = b[:16] + struct.pack('>2I', ncmds + 1, sizecmds + size) + b[24:end] + cmd + b[end+size:]
    if len(b) != size0: raise Error('size changed')
    return b

def patch(b, add, want):
    if struct.unpack('>I', b[:4])[0] != 0xcafebabeL: return patch_thin(b, add, want)
    n = 0
    for i in range(struct.unpack('>I', b[4:8])[0]):
        cpu, sub, off, size, align = struct.unpack('>5I', b[8+20*i:28+20*i])
        if cpu != 18: continue   # ppc only (not i386, ppc64, x86_64)
        b = b[:off] + patch_thin(b[off:off+size], add, want) + b[off+size:]; n += 1
    if not n: raise Error('no 32-bit PowerPC code')
    return b

def main():
    global weak
    args = sys.argv[1:]; add = None
    if '--weak' in args: args.remove('--weak'); weak = True
    if '--add-dylib' in args: i = args.index('--add-dylib'); add = args[i+1]; del args[i:i+2]
    if len(args) < 2: sys.exit(__doc__)
    try: out = patch(open(args[0], 'rb').read(), add, args[2:])
    except Error, e: sys.stderr.write('%s: %s\n' % (args[0], e)); sys.exit(1)
    open(args[1], 'wb').write(out)
main()
