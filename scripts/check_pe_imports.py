#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Fail if a product executable statically imports a DLL that Windows could
resolve from the executable's own directory (DLL planting).

Static imports must be KnownDLLs (always mapped from System32), API sets, or,
for engine hosts only, rime.dll from the protected installation folder.
Everything else (bcrypt, crypt32, comctl32, dwmapi, uxtheme, ...) must be
delay-loaded; the executable's entry point restricts later loads to System32
with SetDefaultDllDirectories (see platforms/windows/CMakeLists.txt).
Pure parsing: nothing is loaded or executed.
"""
import argparse
import struct
import sys
from pathlib import Path

# The KnownDLLs that every supported Windows 10/11 release maps from System32.
KNOWN_DLLS = {
    'advapi32.dll', 'clbcatq.dll', 'combase.dll', 'comdlg32.dll', 'coml2.dll', 'gdi32.dll',
    'gdiplus.dll', 'imagehlp.dll', 'imm32.dll', 'kernel32.dll', 'msctf.dll', 'msvcrt.dll',
    'normaliz.dll', 'nsi.dll', 'ole32.dll', 'oleaut32.dll', 'psapi.dll', 'rpcrt4.dll',
    'sechost.dll', 'setupapi.dll', 'shcore.dll', 'shell32.dll', 'shlwapi.dll', 'user32.dll',
    'wldap32.dll', 'ws2_32.dll', 'ntdll.dll',
}
ENGINE_DLLS = {'rime.dll'}


def rva_to_offset(sections, rva):
    for virtual, size, raw, raw_size in sections:
        if virtual <= rva < virtual + max(size, raw_size):
            return rva - virtual + raw
    raise ValueError(f'RVA 0x{rva:x} outside all sections')


def read_name(data, offset):
    end = data.index(b'\0', offset)
    return data[offset:end].decode('ascii').lower()


def imports(path):
    data = path.read_bytes()
    pe = struct.unpack_from('<I', data, 0x3C)[0]
    if data[pe:pe + 4] != b'PE\0\0':
        raise ValueError('not a PE image')
    sections_count = struct.unpack_from('<H', data, pe + 6)[0]
    optional_size = struct.unpack_from('<H', data, pe + 20)[0]
    optional = pe + 24
    magic = struct.unpack_from('<H', data, optional)[0]
    directories = optional + (112 if magic == 0x20B else 96)
    section_table = optional + optional_size
    sections = []
    for index in range(sections_count):
        base = section_table + index * 40
        size, virtual, raw_size, raw = struct.unpack_from('<IIII', data, base + 8)
        sections.append((virtual, size, raw, raw_size))

    def directory(index):
        return struct.unpack_from('<II', data, directories + index * 8)

    static, delayed = [], []
    rva, size = directory(1)
    if rva:
        offset = rva_to_offset(sections, rva)
        while True:
            name_rva = struct.unpack_from('<I', data, offset + 12)[0]
            if not name_rva:
                break
            static.append(read_name(data, rva_to_offset(sections, name_rva)))
            offset += 20
    rva, size = directory(13)
    if rva:
        offset = rva_to_offset(sections, rva)
        while True:
            name_rva = struct.unpack_from('<I', data, offset + 4)[0]
            if not name_rva:
                break
            delayed.append(read_name(data, rva_to_offset(sections, name_rva)))
            offset += 32
    return static, delayed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--engine-host', action='append', default=[], help='executable allowed to import rime.dll')
    parser.add_argument('binaries', nargs='+', type=Path)
    args = parser.parse_args()
    engine_hosts = {name.lower() for name in args.engine_host}
    failures = 0
    for binary in args.binaries:
        static, delayed = imports(binary)
        allowed = KNOWN_DLLS | (ENGINE_DLLS if binary.name.lower() in engine_hosts else set())
        unsafe = [name for name in static if name not in allowed and not name.startswith(('api-ms-win-', 'ext-ms-win-'))]
        print(f'{binary.name}: static={",".join(static)} delay={",".join(delayed) or "-"}')
        if unsafe:
            failures += 1
            print(f'FAIL {binary.name}: plantable static imports {", ".join(unsafe)}', file=sys.stderr)
    if failures:
        return 1
    print(f'PE import check PASS ({len(args.binaries)} executables)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
