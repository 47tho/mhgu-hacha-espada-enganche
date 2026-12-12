"""Convierte un ELF32 ARM (enlazado con link/switch32.ld) en un NRO de Switch para nn::ro.

Formato NRO (switchbrew): cabecera en 0x10-0x80 dentro de .text; segmentos text/ro/data con
offset de archivo igual a su dirección virtual y tamaño alineado a página.
Solo usa la biblioteca estándar.
"""
import struct
import sys
from pathlib import Path

PAGE = 0x1000


def page(n):
    return (n + PAGE - 1) & ~(PAGE - 1)


def sections(elf):
    shoff = struct.unpack_from('<I', elf, 32)[0]
    shentsize, shnum, shstrndx = struct.unpack_from('<HHH', elf, 46)
    heads = [struct.unpack_from('<10I', elf, shoff + i * shentsize) for i in range(shnum)]
    names = heads[shstrndx]
    blob = elf[names[4]:names[4] + names[5]]
    out = {}
    for h in heads:
        name = blob[h[0]:blob.index(0, h[0])].decode()
        out[name] = h   # (name, type, flags, addr, offset, size, link, info, align, entsize)
    return out


def dynamic_imports(elf):
    """Símbolos dinámicos sin definir (lo que el cargador debe resolver)."""
    s = sections(elf)
    dynsym, dynstr = s['.dynsym'], s['.dynstr']
    strings = elf[dynstr[4]:dynstr[4] + dynstr[5]]
    names = []
    for off in range(dynsym[4], dynsym[4] + dynsym[5], 16):
        st_name, _, _, _, _, st_shndx = struct.unpack_from('<IIIBBH', elf, off)
        if st_name and st_shndx == 0:
            names.append(strings[st_name:strings.index(0, st_name)].decode())
    return sorted(names)


def convert(elf, module_id):
    if elf[:7] != b'\x7fELF\x01\x01\x01' or struct.unpack_from('<H', elf, 18)[0] != 40:
        raise ValueError('se esperaba un ELF32 ARM little-endian')
    phoff = struct.unpack_from('<I', elf, 28)[0]
    phentsize, phnum = struct.unpack_from('<HH', elf, 42)
    loads = []
    for i in range(phnum):
        p_type, p_offset, p_vaddr, _, p_filesz, p_memsz, _, _ = struct.unpack_from('<8I', elf, phoff + i * phentsize)
        if p_type == 1:
            loads.append((p_vaddr, p_offset, p_filesz, p_memsz))
    loads.sort()
    if len(loads) != 3 or loads[0][0] != 0 or any(v % PAGE for v, _, _, _ in loads):
        raise ValueError('se esperaban tres segmentos alineados (text, ro, data) desde 0')
    end = loads[2][0] + page(loads[2][2])
    out = bytearray(end)
    for vaddr, offset, filesz, _ in loads:
        out[vaddr:vaddr + filesz] = elf[offset:offset + filesz]
    if out[:8] == b'\0' * 8 or struct.unpack_from('<I', out, 0x10)[0] != 0:
        pass
    mod0 = struct.unpack_from('<I', out, 4)[0]
    if out[mod0:mod0 + 4] != b'MOD0':
        raise ValueError('falta la cabecera MOD0')
    if any(out[0x10:0x80]):
        raise ValueError('los bytes 0x10-0x80 de .text deben estar libres para la cabecera NRO')
    out[0x10:0x14] = b'NRO0'
    struct.pack_into('<III', out, 0x14, 0, end, 0)                 # versión, tamaño, flags
    for i, (vaddr, _, filesz, _) in enumerate(loads):
        struct.pack_into('<II', out, 0x20 + i * 8, vaddr, page(filesz))
    data_v, _, data_f, data_m = loads[2]
    struct.pack_into('<I', out, 0x38, page(max(0, data_m - page(data_f))))  # tamaño de .bss
    out[0x40:0x60] = module_id.ljust(32, b'\0')[:32]
    s = sections(elf)
    for name, at in (('.dynstr', 0x70), ('.dynsym', 0x78)):
        h = s[name]
        struct.pack_into('<II', out, at, h[3], h[5])
    return bytes(out)


if __name__ == '__main__':
    src, dst, mid = sys.argv[1], sys.argv[2], sys.argv[3].encode()
    data = convert(Path(src).read_bytes(), mid)
    Path(dst).write_bytes(data)
    print(dst, len(data))
