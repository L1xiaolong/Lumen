#!/usr/bin/env python3
"""Remove unreachable top-level Qt DLLs after plugin pruning (MSVC and MSYS2 packages)."""
import argparse
from pathlib import Path
import re
import struct
import subprocess


def _rva_to_offset(rva, sections):
    for virtual_addr, virtual_size, raw_size, raw_ptr in sections:
        span = max(virtual_size, raw_size)
        if virtual_addr <= rva < virtual_addr + span:
            offset = raw_ptr + (rva - virtual_addr)
            if offset < raw_ptr + raw_size:
                return offset
    return None


def _read_cstring(data, offset):
    if offset is None or offset < 0 or offset >= len(data):
        return None
    end = data.find(b'\x00', offset)
    if end == -1:
        return None
    return data[offset:end].decode('ascii', errors='replace')


def parse_pe_imports(binary):
    """Parse standard and delay-load PE32/PE32+ import DLL names without external tools."""
    data = binary.read_bytes()
    if len(data) < 64 or data[:2] != b'MZ':
        raise RuntimeError(f'Not a recognized PE binary (missing MZ header): {binary}')
    pe_offset = struct.unpack_from('<I', data, 0x3C)[0]
    if pe_offset + 24 > len(data) or data[pe_offset:pe_offset + 4] != b'PE\x00\x00':
        raise RuntimeError(f'Not a recognized PE binary (missing PE signature): {binary}')

    _, num_sections, _, _, _, opt_header_size, _ = struct.unpack_from('<HHIIIHH', data, pe_offset + 4)
    opt_offset = pe_offset + 24
    if opt_offset + opt_header_size > len(data) or opt_header_size < 96:
        raise RuntimeError(f'Truncated PE optional header: {binary}')

    magic = struct.unpack_from('<H', data, opt_offset)[0]
    if magic == 0x10B:  # PE32
        image_base = struct.unpack_from('<I', data, opt_offset + 28)[0]
        rva_count_offset = opt_offset + 92
        data_dir_offset = opt_offset + 96
    elif magic == 0x20B:  # PE32+
        image_base = struct.unpack_from('<Q', data, opt_offset + 24)[0]
        rva_count_offset = opt_offset + 108
        data_dir_offset = opt_offset + 112
    else:
        raise RuntimeError(f'Unsupported PE optional header magic 0x{magic:x}: {binary}')

    if rva_count_offset + 4 > opt_offset + opt_header_size:
        raise RuntimeError(f'Malformed PE data directory count: {binary}')
    num_data_dirs = struct.unpack_from('<I', data, rva_count_offset)[0]

    sec_offset = opt_offset + opt_header_size
    sections = []
    for i in range(num_sections):
        entry = sec_offset + i * 40
        if entry + 40 > len(data):
            raise RuntimeError(f'Truncated PE section table: {binary}')
        virtual_size, virtual_addr, raw_size, raw_ptr = struct.unpack_from('<IIII', data, entry + 8)
        sections.append((virtual_addr, virtual_size, raw_size, raw_ptr))

    def data_dir(index):
        if index >= num_data_dirs:
            return 0, 0
        pos = data_dir_offset + index * 8
        if pos + 8 > opt_offset + opt_header_size:
            return 0, 0
        return struct.unpack_from('<II', data, pos)

    names = []

    # DataDirectory[1]: Standard Import Directory (IMAGE_IMPORT_DESCRIPTOR, 20 bytes each).
    imp_rva, _ = data_dir(1)
    if imp_rva:
        cursor = _rva_to_offset(imp_rva, sections)
        while cursor is not None and cursor + 20 <= len(data):
            orig_first, ts, fwd, name_rva, first_thunk = struct.unpack_from('<IIIII', data, cursor)
            if orig_first == 0 and ts == 0 and fwd == 0 and name_rva == 0 and first_thunk == 0:
                break
            dll_name = _read_cstring(data, _rva_to_offset(name_rva, sections))
            if dll_name:
                names.append(dll_name)
            cursor += 20

    # DataDirectory[13]: Delay-Load Import Directory (IMAGE_DELAYLOAD_DESCRIPTOR, 32 bytes each).
    delay_rva, _ = data_dir(13)
    if delay_rva:
        cursor = _rva_to_offset(delay_rva, sections)
        while cursor is not None and cursor + 32 <= len(data):
            attrs, name_field, hmod, iat, int_rva, biat, uiat, ts = struct.unpack_from('<IIIIIIII', data, cursor)
            if attrs == 0 and name_field == 0 and hmod == 0 and iat == 0 and int_rva == 0:
                break
            name_rva = name_field if (attrs & 1) else (name_field - image_base)
            dll_name = _read_cstring(data, _rva_to_offset(name_rva, sections))
            if dll_name:
                names.append(dll_name)
            cursor += 32

    return names


def unreachable_qt_dlls(root, imports):
    root = root.resolve(strict=True)
    binaries = sorted(p for p in root.rglob('*') if p.is_file() and p.suffix.lower() in ('.exe', '.dll'))
    # Plugins/QML modules are loaded dynamically: every nested DLL is a root.
    # Keep all non-Qt runtime DLLs too (e.g. dynamically loaded TLS/GL backends).
    candidates = {p.name.lower(): p for p in binaries
                  if p.parent == root and p.name.lower().startswith('qt6') and p.suffix.lower() == '.dll'}
    queue = [p for p in binaries if p not in candidates.values()]
    visited = set()
    while queue:
        binary = queue.pop()
        if binary in visited:
            continue
        visited.add(binary)
        for dependency in imports(binary):
            candidate = candidates.get(dependency.lower())
            if candidate is not None:
                queue.append(candidate)
    return sorted(set(candidates.values()) - visited)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', type=Path)
    parser.add_argument('--objdump', help='Optional GNU objdump path; defaults to built-in PE parser')
    parser.add_argument('--apply', action='store_true')
    args = parser.parse_args()
    root = args.package.resolve(strict=True)
    if not (root / 'Lumen.exe').is_file() or not (root / 'qml').is_dir():
        raise RuntimeError('Expected a staged application with deployed QML modules')

    if args.objdump:
        def imports(binary):
            output = subprocess.check_output([args.objdump, '-p', str(binary)], text=True, errors='replace')
            # Do not prune based on incomplete dependency information.
            if not re.search(r'file format pei?-', output):
                raise RuntimeError(f'Not a recognized PE binary: {binary}')
            # Fall back to the built-in PE parser when delay imports are present, since
            # GNU objdump does not decode every toolchain's delay-load descriptors.
            delay = re.search(r'^Entry d\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)', output, re.MULTILINE)
            if delay and int(delay[1], 16):
                return parse_pe_imports(binary)
            return re.findall(r'DLL Name:\s*([^\r\n]+)', output)
    else:
        imports = parse_pe_imports

    # Finish the entire audit before mutating the staged package.
    unused = unreachable_qt_dlls(root, imports)
    saved = sum(p.stat().st_size for p in unused)
    for path in unused:
        print(f'{"Removing" if args.apply else "Unused"}: {path.name}')
        if args.apply:
            path.unlink()
    print(f'Qt runtime pruning: {len(unused)} DLLs, {saved / 1048576:.2f} MiB')


if __name__ == '__main__':
    main()
