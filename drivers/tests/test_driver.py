"""test_driver.py BASE1.sys BASE2.sys [KERNEL HAL...]: BASE2 is the same driver linked at another address."""
import struct, sys, os
sys.path.insert(0, os.path.join(os.path.dirname(__file__), '../tools'))
from pe import PE, checksum

a, b = PE(sys.argv[1]), PE(sys.argv[2])
assert a.machine == 0x1f0 and a.subsystem in (1, 2)
assert a.base != b.base and a.size == b.size
for p in (a, b):
    assert len(p.b) % p.file_align == 0
    assert p.checksum == checksum(p.b, p.opt + 64), 'checksum'
    text = next(s for s in p.sections if s[0] == '.text')
    code, toc = p.u32(p.entry) - p.base, p.u32(p.entry + 4) - p.base
    assert text[1] <= code < text[1] + text[2] and code % 4 == 0, 'entry descriptor'
    p.off(toc)
    for s, t in zip(p.sections, p.sections[1:]):
        assert s[1] + s[2] <= t[1], 'overlapping sections'
    f = p.functions()
    assert f and f == sorted(f)
    for begin, end, _, _, prologue in f:
        assert begin <= prologue <= end and text[1] <= begin - p.base < end - p.base <= text[1] + text[2]
    assert any(x[0] <= code + p.base < x[1] for x in f), '.pdata covers the entry point'
    # NT calls through descriptors: the bare code address of a function may only be in a descriptor or in .pdata.
    starts, pdata = {x[0] for x in f}, p.dirs[3]
    for _, rva in p.relocs():
        if p.u32(rva) in starts and not pdata[0] <= rva < pdata[0] + pdata[1]:
            assert p.u32(rva + 4) == toc + p.base, f'{rva:#x}: a code address {p.u32(rva):#x} in place of a descriptor'
# Relocating the first image to the second base must give the second image, byte for byte.
m, delta = a.mapped(), b.base - a.base
for kind, rva in a.relocs():
    assert kind == 3
    struct.pack_into('<I', m, rva, struct.unpack_from('<I', m, rva)[0] + delta & 0xffffffff)
assert a.relocs() == b.relocs()
struct.pack_into('<I', m, a.opt + 28, b.base)
struct.pack_into('<I', m, a.opt + 64, b.checksum)
assert m == b.mapped(), [hex(i) for i, (x, y) in enumerate(zip(m, b.mapped())) if x != y][:8]
known = {os.path.basename(k).lower(): PE(k).exports() for k in sys.argv[3:]}
for dll, name, slot in a.imports():
    if dll.lower() in known:
        assert name in known[dll.lower()], f'{dll} does not export {name}'
print(f'PASS: {len(a.relocs())} relocations, {len(a.imports())} imports, {len(a.functions())} functions, {len(a.b)} bytes')
