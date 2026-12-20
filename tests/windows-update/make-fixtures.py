"""Synthetic ZIP fixtures adapted from MatterLeast's Windows ZIP policy tests."""
import struct
import sys
from pathlib import Path
from zipfile import ZipFile, ZipInfo, ZIP_STORED

root = Path(sys.argv[1])
root.mkdir(parents=True, exist_ok=True)


def make_zip(name, version="8.2", extra=None):
    path = root / (name + ".zip")
    with ZipFile(path, "w", compression=ZIP_STORED) as archive:
        archive.writestr("Psi/PsiLauncher.exe", b"synthetic launcher")
        for file in ("psi.exe", "PsiUpdater.exe", "Qt6Core.dll"):
            archive.writestr(f"Psi/versions/{version}/Psi/bin/{file}", b"synthetic runtime")
        if extra:
            extra(archive)
    return path


def mutate_central(name, offset, fmt, value):
    path = make_zip(name)
    data = bytearray(path.read_bytes())
    central = data.index(b"PK\x01\x02")
    struct.pack_into(fmt, data, central + offset, value)
    path.write_bytes(data)


make_zip("valid", "8.1")
make_zip("traversal", extra=lambda z: z.writestr("Psi/../../escaped.txt", b"must not extract"))
make_zip("case-collision", extra=lambda z: z.writestr("Psi/psilauncher.exe", b"collision"))
make_zip("reserved", extra=lambda z: z.writestr("Psi/CON.txt", b"reserved"))
link = ZipInfo("Psi/versions/link")
link.create_system = 3
link.external_attr = 0o120777 << 16
make_zip("symlink", extra=lambda z: z.writestr(link, b"../../escape"))
mutate_central("encrypted", 8, "<H", 1)
mutate_central("oversized", 24, "<I", 0xE0000000)
path = make_zip("truncated")
path.write_bytes(path.read_bytes()[:-2])
path = make_zip("bad-crc")
data = bytearray(path.read_bytes())
data[data.index(b"synthetic runtime")] ^= 1
path.write_bytes(data)
make_zip("wrong-version", "8.3")
