"""Compila el plugin SA Latch: src/*.c + src/crt0.S -> build/sa_latch.nro

Uso:  python build.py            (usa ARM_CC o el compilador xPack de ../toolchain)
"""
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / 'tools'))
from elf2nro import convert, dynamic_imports  # noqa: E402

MODULE_ID = b'SALatch.47tho.v1.0'
ALLOWED_IMPORTS = {'forge_mem_getMainTextAddr', 'forge_hook_create', 'forge_log', 'fopen', 'fread', 'fclose'}


def compiler():
    cc = os.environ.get('ARM_CC')
    if cc:
        return cc
    cc = HERE.parent / 'toolchain' / 'xpack-arm-none-eabi-gcc-15.2.1-1.1' / 'bin' / 'arm-none-eabi-gcc.exe'
    if not cc.exists():
        raise SystemExit('No encuentro arm-none-eabi-gcc: define ARM_CC')
    return str(cc)


def main():
    out = HERE / 'build'
    out.mkdir(exist_ok=True)
    elf, nro = out / 'sa_latch.elf', out / 'sa_latch.nro'
    subprocess.run([
        compiler(), '-std=c11', '-mcpu=cortex-a57', '-marm', '-mfpu=neon', '-mfloat-abi=softfp',
        '-O2', '-fPIC', '-ffreestanding', '-fno-builtin', '-fno-stack-protector',
        '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', '-fvisibility=hidden',
        '-nostdlib', '-shared', '-Wall', '-Wextra', '-Werror',
        str(HERE / 'src' / 'sa_latch.c'), str(HERE / 'src' / 'crt0.S'),
        '-Wl,-T,' + str(HERE / 'link' / 'switch32.ld'), '-Wl,--hash-style=both',
        '-Wl,--version-script=' + str(HERE / 'src' / 'exports.map'),
        '-Wl,--build-id=none', '-Wl,-z,noexecstack',
        '-Wl,-init,sa_latch_init', '-Wl,-fini,sa_latch_fini',
        '-o', str(elf),
    ], check=True)
    data = elf.read_bytes()
    imports = set(dynamic_imports(data))
    if not imports <= ALLOWED_IMPORTS:
        raise SystemExit('importaciones inesperadas: %s' % sorted(imports - ALLOWED_IMPORTS))
    nro.write_bytes(convert(data, MODULE_ID))
    print('importaciones:', sorted(imports))
    print('OK', nro, nro.stat().st_size, 'bytes')


if __name__ == '__main__':
    main()
