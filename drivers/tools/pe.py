"""Minimal reader for Windows NT PowerPC PE files (independent of elf2nt.py, which writes them)."""
import struct


class PE:
    def __init__(self, data):
        b = self.b = data if isinstance(data, bytes) else open(data, 'rb').read()
        assert b[:2] == b'MZ'
        self.nt = p = struct.unpack_from('<I', b, 60)[0]
        assert b[p:p + 4] == b'PE\0\0'
        self.machine, n, _, _, _, opt, self.flags = struct.unpack_from('<HHIIIHH', b, p + 4)
        o = self.opt = p + 24
        self.entry, = struct.unpack_from('<I', b, o + 16)
        self.base, self.align, self.file_align = struct.unpack_from('<III', b, o + 28)
        self.size, self.headers, self.checksum, self.subsystem = struct.unpack_from('<IIIH', b, o + 56)
        self.sections = []
        for i in range(n):
            q = o + opt + 40 * i
            vs, va, rs, rp = struct.unpack_from('<IIII', b, q + 8)
            self.sections.append((b[q:q + 8].rstrip(b'\0').decode(), va, vs, rs, rp))
        self.dirs = [struct.unpack_from('<II', b, o + 96 + 8 * i) for i in range(16)]

    def off(self, rva):
        for _, va, vs, rs, rp in self.sections:
            if va <= rva < va + rs:
                return rva - va + rp
        raise ValueError(f'RVA {rva:#x} is in no section')

    def u32(self, rva):
        return struct.unpack_from('<I', self.b, self.off(rva))[0]

    def str(self, rva):
        k = self.off(rva)
        return self.b[k:self.b.index(b'\0', k)].decode()

    def imports(self):
        """[(dll, name, IAT slot RVA)]"""
        r, out = self.dirs[1][0], []
        while r:
            ilt, _, _, name, iat = struct.unpack_from('<IIIII', self.b, self.off(r))
            if not name:
                break
            i = 0
            while (v := self.u32((ilt or iat) + 4 * i)):
                out.append((self.str(name), self.str(v + 2), iat + 4 * i))
                i += 1
            r += 20
        return out

    def exports(self):
        r = self.dirs[0][0]
        n, funcs, names, ords = struct.unpack_from('<IIII', self.b, self.off(r) + 24)
        return {self.str(self.u32(names + 4 * i)):
                self.u32(funcs + 4 * struct.unpack_from('<H', self.b, self.off(ords + 2 * i))[0]) for i in range(n)}

    def relocs(self):
        """[(type, RVA)] without padding entries"""
        r, size = self.dirs[5]
        out, end = [], r + size
        while r < end:
            page, block = struct.unpack_from('<II', self.b, self.off(r))
            assert block >= 8 and block % 4 == 0
            for i in range((block - 8) // 2):
                w, = struct.unpack_from('<H', self.b, self.off(r + 8 + 2 * i))
                if w >> 12:
                    out.append((w >> 12, page + (w & 0xfff)))
            r += block
        return out

    def functions(self):
        """.pdata: [(begin, end, handler, data, prologue end)], absolute addresses"""
        r, size = self.dirs[3]
        return [struct.unpack_from('<5I', self.b, self.off(r + i)) for i in range(0, size, 20)]

    def mapped(self):
        m = bytearray(self.size)
        m[:self.headers] = self.b[:self.headers]
        for _, va, vs, rs, rp in self.sections:
            m[va:va + rs] = self.b[rp:rp + rs]
        return m


def checksum(b, field):
    """The PE checksum: 16-bit one's-complement sum with the field as zero, plus the file length."""
    b = b[:field] + b'\0\0\0\0' + b[field + 4:]
    b += b'\0' * (len(b) & 1)
    s = sum(struct.unpack(f'<{len(b) // 2}H', b))
    while s >> 16:
        s = (s & 0xffff) + (s >> 16)
    return s + len(b)
