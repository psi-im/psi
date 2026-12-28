#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build portable Psi crash maps or resolve a saved report without running Psi."""
import argparse
import hashlib
import io
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import urllib.request
import zipfile
import zlib

LIMIT = 64 * 1024 * 1024
TAG = r"(?:updates-nightly|[0-9][0-9a-zA-Z._-]{0,63})"
ROOT = "https://github.com/psi-im/psi/releases/download"


def location(path, number):
    return path.replace(chr(92), "/").split("/")[-1] + ":" + str(number)


def pdb_records(lines):
    """Convert Mozilla dump_syms FILE/FUNC/line records (already RVAs)."""
    files = {}
    active = False
    for line in lines:
        if line.startswith("FILE "):
            _, index, path = line.rstrip().split(" ", 2)
            files[index] = path
        elif line.startswith("FUNC "):
            start, size, _, name = line[5:].removeprefix("m ").rstrip().split(" ", 3)
            yield "F", int(start, 16), int(size, 16), name
            active = True
        elif line.startswith("PUBLIC "):
            active = False
        elif active and re.fullmatch(r"[0-9a-fA-F]+ [0-9a-fA-F]+ \d+ \d+", line.strip()):
            start, size, number, index = line.split()
            yield "L", int(start, 16), int(size, 16), location(files[index], number)


def dwarf_records(lines, base):
    """Collect actual instruction ranges, including the last instruction of each function."""
    header = re.compile(r"^([\da-fA-F]+) <(.*)>:$")
    source = re.compile(r"^(.+?):(\d+)(?: \(discriminator \d+\))?$")
    code = re.compile(r"^\s*([\da-fA-F]+):\s+((?:[\da-fA-F]{2} )+)")
    start = end = name = current = None
    ranges = []
    for line in lines:
        if line.startswith("Disassembly of section ") or (line and line[0] != " " and header.match(line)):
            if start is not None and end is not None and start < end:
                yield "F", start, end - start, name
                for addr, stop, label in ranges:
                    yield "L", addr, stop - addr, label
            match = header.match(line)
            start = int(match[1], 16) - base if match else None
            name = match[2] if match else None
            end = current = None
            ranges = []
        elif start is not None:
            if m := code.match(line):
                addr = int(m[1], 16) - base
                end = addr + len(m[2]) // 3
                if current:
                    if ranges and ranges[-1][2] == current and ranges[-1][1] == addr:
                        ranges[-1][1] = end
                    else:
                        ranges.append([addr, end, current])
            elif m := source.match(line):
                current = location(m[1], m[2]) if int(m[2]) else None


def add_module(data, image, pdb, dump_syms):
    if pdb:
        args = [dump_syms, str(pdb)]
    else:
        headers = subprocess.check_output(["objdump", "-p", str(image)], text=True, errors="replace")
        base = int(re.search(r"(?m)^ImageBase\s+([0-9a-fA-F]+)", headers)[1], 16)
        args = ["objdump", "-dlC", "--insn-width=16", str(image)]
    data.write(f"M {image.name.lower()}\n")
    count = 0
    with subprocess.Popen(args, stdout=subprocess.PIPE, text=True, encoding="utf-8", errors="replace") as tool:
        records = pdb_records(tool.stdout) if pdb else dwarf_records(tool.stdout, base)
        for kind, start, size, label in records:
            if size > 0 and start >= 0:
                data.write(f"{kind} {start:x} {size:x} {label}\n")
                count += kind == "L"
        if tool.wait():
            raise RuntimeError(f"Cannot read symbols from {image}")
    print(f"{image.name}: {count} source ranges")
    return count


def package(args):
    if not re.fullmatch(TAG, args.tag):
        raise ValueError("Invalid release tag")
    data = io.StringIO()
    data.write("I " + hashlib.sha256(args.image.read_bytes()).hexdigest() + "\n")
    image = args.image.resolve()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        archive = Path(tmp) / "native.zip"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as native:
            if args.pdb:
                native.write(args.pdb, args.pdb.name)
                if not add_module(data, image, args.pdb, args.dump_syms):
                    raise ValueError("No PDB lines")
            else:
                for module in [image, *sorted((image.parent / "plugins").glob("*.dll"))]:
                    if not add_module(data, module, None, None):
                        if module == image:
                            raise ValueError("No DWARF lines")
                        continue
                    debug = Path(tmp) / (module.name + ".debug")
                    subprocess.run(["objcopy", "--only-keep-debug", str(module), str(debug)], check=True)
                    native.write(debug, debug.name)
                    subprocess.run(["strip", "--strip-debug", str(module)], check=True)
        raw = data.getvalue().encode()
        packed = struct.pack(">I", len(raw)) + zlib.compress(raw, 6)
        if len(raw) > 4 * LIMIT or len(packed) > LIMIT:
            raise ValueError("Symbol map exceeds reader limits")
        digest = hashlib.sha256(packed).hexdigest()
        stem = "psi-symbols-" + digest
        (out / (stem + ".sym")).write_bytes(packed)
        archive.replace(out / (stem + ".zip"))
        revision = subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip()
        descriptor = f"Symbols {args.tag} {digest}\nBuild {revision}\n"
        (image.parent / "psi-crash.id").write_bytes(descriptor.encode("ascii"))


def decode(report, local=None):
    text = report.read_text(encoding="utf-8", errors="replace")
    m = re.search(rf"(?m)^Symbols ({TAG}) ([0-9a-f]{{64}})$", text)
    if not m:
        raise ValueError("Missing build identity")
    tag, digest = m.groups()
    url = f"{ROOT}/{tag}/psi-symbols-{digest}.sym"
    with (local.open("rb") if local else urllib.request.urlopen(url, timeout=30)) as stream:
        packed = stream.read(LIMIT + 1)
    if len(packed) > LIMIT or hashlib.sha256(packed).hexdigest() != digest:
        raise ValueError("Wrong symbol map")
    size, = struct.unpack(">I", packed[:4])
    if size > 4 * LIMIT:
        raise ValueError("Excessive map size")
    decoder = zlib.decompressobj()
    raw = decoder.decompress(packed[4:], size + 1)
    if not decoder.eof or len(raw) != size:
        raise ValueError("Invalid symbol map")
    frames = {}
    rows = text.splitlines()
    for i, row in enumerate(rows):
        if m := re.fullmatch(r"(.+)\+0x([0-9a-f]+)", row):
            # Only the first PC is the fault. Later PCs are return addresses.
            addr = int(m[2], 16) - bool(frames)
            frames.setdefault(m[1].lower(), []).append((i, addr))
    targets = []
    for line in io.BytesIO(raw):
        if line.startswith(b"M "):
            targets = frames.get(line[2:].strip().decode(), [])
        elif targets:
            kind, start, length, label = line.rstrip().split(b" ", 3)
            start = int(start, 16)
            for i, addr in targets:
                if start <= addr < start + int(length, 16):
                    rows[i] += "  " + label.decode()
    return "\n".join(rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    build = commands.add_parser("package")
    build.add_argument("image", type=Path)
    build.add_argument("output", type=Path)
    build.add_argument("--tag", default="updates-nightly")
    build.add_argument("--pdb", type=Path)
    build.add_argument("--dump-syms", default="dump_syms")
    read = commands.add_parser("decode")
    read.add_argument("report", type=Path)
    read.add_argument("--map", type=Path)
    options = parser.parse_args()
    if options.command == "package":
        package(options)
    else:
        print(decode(options.report, options.map))
