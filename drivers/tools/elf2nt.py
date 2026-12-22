"""elf2nt.py IN.elf EXPORTS-DIR OUT.sys [RCDATA]: a linked ELF (ld --emit-relocs, tools/driver.ld) to a Windows NT PowerPC driver.
EXPORTS-DIR exports-user makes a window program instead. RCDATA: a file of 16-bit numbers that becomes the raw data resource 1."""
import os, struct, sys
from pe import checksum

ALIGN, HEADERS = 0x20, 0x260
R_NONE, R_ADDR32, R_REL24, R_REL14, R_REL32 = 0, 1, 10, 11, 26
R_RELATIVE = {R_NONE, R_REL24, 11, 12, 13, R_REL32}  # no change when the whole image moves


def pad(b, n=ALIGN):
    return b + b'\0' * (-len(b) % n)


def read_elf(b):
    assert b[:6] == b'\x7fELF\x01\x01', 'not a 32-bit little-endian ELF'
    entry, _, shoff = struct.unpack_from('<III', b, 24)
    n, stridx = struct.unpack_from('<HH', b, 48)
    raw = [struct.unpack_from('<10I', b, shoff + 40 * i) for i in range(n)]
    text = lambda tab, i: b[raw[tab][4] + i:b.index(b'\0', raw[tab][4] + i)].decode()
    secs = [dict(name=text(stridx, r[0]), type=r[1], flags=r[2], va=r[3], link=r[6],
                 data=b'\0' * r[5] if r[1] == 8 else b[r[4]:r[4] + r[5]]) for r in raw]
    symtab = next(s for s in secs if s['type'] == 2)
    syms = []
    for i in range(0, len(symtab['data']), 16):
        name, value, size, info, _, shndx = struct.unpack_from('<IIIBBH', symtab['data'], i)
        syms.append((text(symtab['link'], name), value, size, info & 15, shndx))
    return entry, secs, syms


def prologue_end(code, begin):
    """After the last instruction that saves the link register or makes the frame (what the NT unwinder undoes)."""
    end = 0
    for i in range(0, min(len(code), 160), 4):
        w, = struct.unpack_from('<I', code, i)
        if w >> 26 in (16, 18, 19):  # a branch: the prologue is over
            break
        if w & 0xfc1fffff == 0x7c0802a6 or w >> 16 == 0x9421 or w == 0x7c21016e:  # mflr; stwu r1; stwux r1
            end = i + 4
    return begin + end


def resource(rva, data):
    """A resource section with one entry: type 10 (RCDATA), name 1, language 0x409."""
    b = b''
    for i, name in enumerate((10, 1, 0x409)):
        below = 24 * (i + 1)
        b += struct.pack('<IIIHHII', 0, 0, 0, 0, 1, name, below | (0x80000000 if i < 2 else 0))
    return b + struct.pack('<4I', rva + 88, len(data), 0, 0) + data


def convert(elf, exports_dir, rcdata=None, program=False):
    entry, secs, syms = read_elf(elf)
    S = {s['name']: s for s in secs if s['flags'] & 2 and s['data']}
    assert set(S) <= {'.text', '.rdata', '.data', '.idata'}, sorted(S)
    base = next(v for n, v, *_ in syms if n == '__ImageBase')
    order = [n for n in ('.text', '.rdata', '.data', '.idata') if n in S]
    end = max(S[n]['va'] + len(S[n]['data']) for n in order)
    assert '.idata' not in S or order[-1] == '.idata' and S['.idata']['va'] + len(S['.idata']['data']) == end

    relocs = []
    for s in secs:
        if s['type'] != 4 or not secs[struct.unpack_from('<I', elf, struct.unpack_from('<I', elf, 32)[0] +
                                                         40 * secs.index(s) + 28)[0]]['flags'] & 2:
            continue
        for i in range(0, len(s['data']), 12):
            off, info, _ = struct.unpack_from('<IIi', s['data'], i)
            kind, sym = info & 255, syms[info >> 8]
            if kind == R_ADDR32:
                if sym[4] != 0xfff1:  # SHN_ABS
                    assert off % 4 == 0
                    relocs.append(off - base)
            elif kind not in R_RELATIVE:
                sys.exit(f'relocation type {kind} at {off:#x} ({sym[0]}) cannot be expressed in a PE file')

    # Imports: the ELF holds only the address slots (tools/build.sh makes them, a zero ends each DLL).
    dirs = {}
    if '.idata' in S:
        idata = S['.idata']
        start = idata['va'] - base
        slots = sorted((v - base, n[6:]) for n, v, _, _, x in syms if n.startswith('__imp_') and x != 0)
        dll_of = {}
        for f in sorted(os.listdir(exports_dir)):
            for name in open(os.path.join(exports_dir, f)).read().split():
                dll_of.setdefault(name, f[:-4])
        dlls = []
        for rva, name in slots:
            if not dlls or dlls[-1][0] != dll_of[name]:
                dlls.append((dll_of[name], []))
            assert not dlls[-1][1] or rva == dlls[-1][1][-1][0] + 4
            dlls[-1][1].append((rva, name))
        assert len({d for d, _ in dlls}) == len(dlls)
        data = bytearray(idata['data'])
        data += b'\0' * (-len(data) % 4)
        desc = len(data)
        data += b'\0' * 20 * (len(dlls) + 1)
        for i, (dll, entries) in enumerate(dlls):
            ilt = len(data)
            data += b'\0' * 4 * (len(entries) + 1)
            for j, (rva, name) in enumerate(entries):
                data += b'\0' * (len(data) & 1)
                struct.pack_into('<I', data, ilt + 4 * j, start + len(data))
                struct.pack_into('<I', data, rva - start, start + len(data))
                data += b'\0\0' + name.encode() + b'\0'
            struct.pack_into('<5I', data, desc + 20 * i, start + ilt, 0, 0, start + len(data), entries[0][0])
            data += pad(dll.encode() + b'\0', 4)
            data += b'\0' * (-len(data) % 4)
        idata['data'] = bytes(data)
        dirs[1] = (start + desc, 20 * (len(dlls) + 1))
        dirs[12] = (start, slots[-1][0] + 8 - start)

    # .pdata: one entry for each function, so that NT can unwind through the driver.
    text = S['.text']
    code = lambda a, n: text['data'][a - text['va']:a - text['va'] + n]
    funcs = sorted({(v, v + z) for n, v, z, t, _ in syms
                    if t == 2 and z and text['va'] <= v < text['va'] + len(text['data'])})
    pdata = b''.join(struct.pack('<5I', a, e, 0, 0, prologue_end(code(a, e - a), a)) for a, e in funcs)

    chars = {'.text': 0x68000020, '.rdata': 0x48000040, '.data': 0xc8000040, '.idata': 0xc8000040,
             '.pdata': 0x48000040, '.reloc': 0x42000040, '.rsrc': 0x40000040}
    out = [(n, S[n]['va'] - base, S[n]['data']) for n in order]
    at = lambda: -(-(out[-1][1] + len(out[-1][2])) // ALIGN) * ALIGN
    out.append(('.pdata', at(), pdata))
    dirs[3] = (out[-1][1], len(pdata))
    for i in range(len(funcs)):
        relocs += [out[-1][1] + 20 * i + k for k in (0, 4, 16)]
    pages = {}
    for r in sorted(relocs):
        pages.setdefault(r & ~0xfff, []).append(3 << 12 | r & 0xfff)
    reloc = b''
    for page, w in pages.items():
        w += [0] * (len(w) & 1)
        reloc += struct.pack(f'<II{len(w)}H', page, 8 + 2 * len(w), *w)
    out.append(('.reloc', at(), reloc))
    dirs[5] = (out[-1][1], len(reloc))

    if rcdata:
        out.append(('.rsrc', at(), resource(at(), rcdata)))
        dirs[2] = (out[-1][1], len(out[-1][2]))

    size = at()
    sizes = {n: len(pad(d)) for n, _, d in out}
    h = bytearray(HEADERS)
    h[0:2] = b'MZ'
    struct.pack_into('<I', h, 60, 0x40)
    h[0x40:0x44] = b'PE\0\0'
    struct.pack_into('<HHIIIHH', h, 0x44, 0x1f0, len(out), 0, 0, 0, 224, 0x0106 if program else 0x2306)
    o = 0x58
    struct.pack_into('<HBBIIIIII', h, o, 0x10b, 3, 10, sizes['.text'], size - HEADERS - sizes['.text'], 0,
                     entry - base, S['.text']['va'] - base, out[1][1])
    struct.pack_into('<III6HIIIIHH6I', h, o + 28, base, ALIGN, ALIGN, 4, 0, 4, 0, 4, 0, 0, size, HEADERS, 0, 2 if program else 1, 0,
                     0x40000, 0x1000, 0x100000, 0x1000, 0, 16)
    for i, d in dirs.items():
        struct.pack_into('<II', h, o + 96 + 8 * i, *d)
    assert o + 224 + 40 * len(out) <= HEADERS
    body = b''
    for i, (n, va, d) in enumerate(out):
        assert va == HEADERS + len(body), f'{n}: file offset and address differ'
        struct.pack_into('<8sIIII12xI', h, o + 224 + 40 * i, n.encode(), len(d), va, sizes[n], va, chars[n])
        body += pad(d)
    image = bytearray(h + body)
    struct.pack_into('<I', image, o + 64, checksum(bytes(image), o + 64))
    return image


if __name__ == '__main__':
    words = [int(w, 0) for w in open(sys.argv[4]).read().split()] if len(sys.argv) > 4 else []
    open(sys.argv[3], 'wb').write(convert(open(sys.argv[1], 'rb').read(), sys.argv[2], struct.pack(f'<{len(words)}H', *words),
                                          'user' in sys.argv[2]))
