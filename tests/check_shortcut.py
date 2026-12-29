"""Checks the HOME Menu shortcut files made by source/nca_builder.cpp.

Usage: python tests/check_shortcut.py <shortcut-dump program> <built SwitchDeck.nro>
Run it after "make". RomFS and PFS0 output is compared with devkitPro's own tools.
"""
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ID = 0x05A53D7C1E4B0000
dump, nro = (str(Path(arg).resolve()) for arg in sys.argv[1:3])
tools = Path(os.environ.get('DEVKITPRO_WINDOWS', 'C:/devkitPro' if os.name == 'nt' else '/opt/devkitpro')) / 'tools/bin'
sha = lambda data: hashlib.sha256(data).digest()
u32 = lambda data, at: struct.unpack_from('<I', data, at)[0]
u64 = lambda data, at: struct.unpack_from('<Q', data, at)[0]


def check_nca(data, content_type, signed):
    assert data[0x200:0x204] == b'NCA3' and data[0x205] == content_type
    assert u64(data, 0x208) == len(data) and u64(data, 0x210) == ID
    assert data[0x100:0x120] == (sha(data[0x200:0x400]) if signed else bytes(32))
    parts, end = [], 0xC00
    for i in range(4):
        start, stop = u32(data, 0x240 + i * 16) * 0x200, u32(data, 0x244 + i * 16) * 0x200
        header = data[0x400 + i * 0x200:0x600 + i * 0x200]
        if not stop:
            assert header == bytes(0x200)
            continue
        assert start == end and data[0x280 + i * 32:0x2A0 + i * 32] == sha(header)
        end = stop
        body = data[start:stop]
        assert header[4] == 1  # Not encrypted
        if header[2:4] == b'\x01\x02':
            block, at, size, inner, length = u32(header, 0x28), *struct.unpack_from('<4Q', header, 0x30)
            table, inside = body[at:at + size], body[inner:inner + length]
            assert header[8:40] == sha(table)
            assert table == b''.join(sha(inside[n:n + block]) for n in range(0, length, block))
        else:
            assert header[2:4] == b'\x00\x03' and header[8:12] == b'IVFC' and u32(header, 0x14) == 7
            above = header[0xC8:0xE8]
            for level in range(6):
                at, size, order = struct.unpack_from('<QQI', header, 0x18 + level * 24)
                inside = body[at:at + size]
                assert len(inside) == size and size % (1 << order) == 0
                hashes = b''.join(sha(inside[n:n + (1 << order)]) for n in range(0, size, 1 << order))
                assert above[:len(hashes)] == hashes and not any(above[len(hashes):])
                above = inside
        parts.append(inside)
    assert end == len(data)
    return parts


with tempfile.TemporaryDirectory() as folder:
    folder = Path(folder)
    for name in ('exefs', 'romfs', 'control', 'out'):
        (folder / name).mkdir()
    for name in ('main', 'main.npdm'):
        (folder / 'exefs' / name).write_bytes((Path(nro).parent / 'romfs/forwarder' / name).read_bytes())
    (folder / 'romfs/path').write_bytes(b'sdmc:/switch/SwitchDeck/SwitchDeck.nro')
    app = Path(nro).read_bytes()
    assets = u32(app, 0x18)
    assert app[assets:assets + 4] == b'ASET'
    icon_at, icon_size, nacp_at, nacp_size = struct.unpack_from('<4Q', app, assets + 8)
    icon, nacp = app[assets + icon_at:][:icon_size], app[assets + nacp_at:][:nacp_size]
    assert icon[:2] == b'\xff\xd8' and len(icon) <= 0x20000 and len(nacp) == 0x4000
    (folder / 'control/control.nacp').write_bytes(nacp)
    (folder / 'control/icon_AmericanEnglish.dat').write_bytes(icon)
    subprocess.run([dump, folder.as_posix(), (folder / 'out').as_posix()], check=True)
    out = {path.name: path.read_bytes() for path in (folder / 'out').iterdir()}

    for tool, source, name in (('build_pfs0', 'exefs', 'exefs.pfs0'), ('build_romfs', 'romfs', 'path.romfs'),
                               ('build_romfs', 'control', 'control.romfs')):
        subprocess.run([str(tools / tool), str(folder / source), str(folder / 'reference')], check=True, stdout=subprocess.DEVNULL)
        assert out[name] == (folder / 'reference').read_bytes(), f'{name} differs from {tool}'

    exefs, path = check_nca(out['program.nca'], 0, True)
    assert exefs == out['exefs.pfs0'] and path.startswith(out['path.romfs'])
    control, = check_nca(out['control.nca'], 2, False)
    assert control.startswith(out['control.romfs'])
    meta, = check_nca(out['meta.nca'], 1, False)
    assert meta[:4] == b'PFS0' and b'Application_05a53d7c1e4b0000.cnmt\0' in meta
    cnmt = meta[0x10 + 0x18 + u32(meta, 8):]
    assert struct.unpack_from('<QIBBHHH', cnmt) == (ID, 0, 0x80, 0, 0x10, 2, 0) and u64(cnmt, 0x20) == ID + 0x1000
    for i, (name, kind) in enumerate((('program.nca', 1), ('control.nca', 3))):
        entry, digest = cnmt[0x30 + i * 0x38:][:0x38], sha(out[name])
        assert entry == digest + digest[:16] + len(out[name]).to_bytes(6, 'little') + bytes((kind, 0))
    assert len(cnmt) == 0x30 + 2 * 0x38 + 0x20

    npdm = out['main.npdm']
    acid = u32(npdm, 0x78)
    assert npdm[acid + 0x200:acid + 0x204] == b'ACID' and npdm[acid + 0x100:acid + 0x200] == bytes(range(256))
    assert u64(npdm, acid + 0x210) == u64(npdm, u32(npdm, 0x70) + 0x10) == ID
print('PASS: HOME Menu shortcut files')
