"""Regenerate src/GameSignatures.h from a reference Starfield.exe.

Run this when the source starts using a new game address:

    python tools/generate_signatures.py "<path>\\Starfield.exe"

The addresses written in src/CreationsMenu.cpp belong to one reference build, so
the executable given here must be that build. Needs numpy and dumpbin.
"""

import argparse
import bisect
import glob
import re
import struct
import subprocess
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
FNV_OFFSET, FNV_PRIME = 0xCBF29CE484222325, 0x100000001B3
MASK64 = (1 << 64) - 1


class Image:
    def __init__(self, path):
        self.path = path
        data = Path(path).read_bytes()
        pe = struct.unpack_from("<I", data, 0x3C)[0]
        count = struct.unpack_from("<H", data, pe + 6)[0]
        optional = pe + 24
        table = optional + struct.unpack_from("<H", data, pe + 20)[0]
        self.base = struct.unpack_from("<Q", data, optional + 24)[0]
        self.size = struct.unpack_from("<I", data, optional + 56)[0]
        self.memory = bytearray(self.size)
        self.sections = []
        for i in range(count):
            name, vsize, va, rsize, offset = struct.unpack_from("<8sIIII", data, table + 40 * i)
            flags = struct.unpack_from("<I", data, table + 40 * i + 36)[0]
            length = min(vsize or rsize, rsize)
            self.memory[va:va + length] = data[offset:offset + length]
            self.sections.append((name.rstrip(b"\0").decode(), va, max(vsize, rsize), flags))
        rva, size = struct.unpack_from("<II", data, optional + 112 + 3 * 8)
        self.functions = sorted(
            struct.unpack_from("<II", self.memory, rva + i) for i in range(0, size, 12))
        self.starts = [f[0] for f in self.functions]
        self.ends = {f[1] for f in self.functions}
        self.by_size = {}
        for begin, end in self.functions:
            self.by_size.setdefault(end - begin, []).append(begin)

    def section(self, rva):
        for name, va, size, flags in self.sections:
            if va <= rva < va + size:
                return name, flags
        return None, 0

    def leaf(self, rva):
        """Bounds of a function the exception table leaves out."""
        begin = rva & ~15
        while begin and not (self.memory[begin - 1] == 0xCC or begin in self.ends):
            begin -= 16
        end = rva
        limit = self.starts[bisect.bisect_right(self.starts, rva)]
        while end < limit and self.memory[end:end + 2] != b"\xcc\xcc":
            end += 1
        return begin, end

    def is_code(self, rva):
        return bool(self.section(rva)[1] & 0x20000000)

    def function(self, rva):
        i = bisect.bisect_right(self.starts, rva) - 1
        if i >= 0 and rva < self.functions[i][1]:
            return self.functions[i]
        return None

    def u32(self, rva):
        return struct.unpack_from("<I", self.memory, rva)[0]


def disassemble(image, dumpbin, begin, end):
    """Yield (rva, bytes, text) for each instruction."""
    output = subprocess.run(
        [dumpbin, "/nologo", "/disasm",
         f"/range:{image.base + begin:#x},{image.base + end - 1:#x}", image.path],
        capture_output=True, text=True, check=True).stdout
    current = None
    for line in output.splitlines():
        start = re.match(r"^  ([0-9A-F]{16}): ((?:[0-9A-F]{2} )+) *(.*)$", line)
        more = re.match(r"^ {20}((?:[0-9A-F]{2} ?)+)$", line)
        if start:
            if current:
                yield tuple(current)
            current = [int(start[1], 16) - image.base, bytes.fromhex(start[2]), start[3]]
        elif more and current:
            current[1] += bytes.fromhex(more[1])
    if current:
        yield tuple(current)


def address_fields(image, dumpbin, begin, end):
    """The four-byte fields of a function that hold addresses."""
    fields = {}
    for rva, code, text in disassemble(image, dumpbin, begin, end):
        following = rva + len(code)
        relative = [int(v, 16) - image.base for v in re.findall(r"\[([0-9A-F]{16})h\]", text)]
        branch = re.match(r"^(call|j[a-z]+)\s+([0-9A-F]{16})$", text.strip())
        if branch:
            target = int(branch[2], 16) - image.base
            if not begin <= target < end:
                relative.append(target)
        for target in (t for t in relative if 0 <= t < image.size):
            wanted = struct.pack("<i", target - following)
            at = code.rfind(wanted)
            if at >= 0:
                fields[rva - begin + at] = (image.u32(rva + at), target, True)
        # Offsets from the image base, used by jump tables and indexed data.
        for value in re.findall(r"\+([0-9A-F]{7,8})h\]", text):
            target = int(value, 16)
            at = code.rfind(struct.pack("<I", target))
            if at >= 0 and 0x1000000 <= target < image.size:
                fields[rva - begin + at] = (target, target, False)
    return sorted((offset, *value) for offset, value in fields.items())


def fingerprint(image, begin, size, offsets):
    code = bytearray(image.memory[begin:begin + size])
    for offset in offsets:
        code[offset:offset + 4] = bytes(4)
    value = FNV_OFFSET
    for byte in code:
        value = ((value ^ byte) * FNV_PRIME) & MASK64
    return value


def aligned_matches(image, begin, size, offsets):
    """16-byte aligned code that starts like the function at begin."""
    keep = [i for i in range(min(size, 16)) if not any(o <= i < o + 4 for o in offsets)]
    matches = []
    for name, va, length, flags in image.sections:
        if not flags & 0x20000000:
            continue
        code = np.frombuffer(bytes(image.memory[va:va + length]), np.uint8)
        positions = np.arange(0, length - size + 1, 16)
        for i in keep:
            positions = positions[code[positions + i] == image.memory[begin + i]]
        matches += [va + int(p) for p in positions]
    return matches


def source_addresses(image):
    text = (ROOT / "src" / "CreationsMenu.cpp").read_text(encoding="utf-8")
    text = re.sub(r"//[^\n]*", "", text)
    values = {int(v, 16) for v in re.findall(r"\b0x[0-9A-Fa-f]{7,8}\b", text)}
    return sorted(v for v in values if 0x1000000 <= v < image.size)


def references(image, targets):
    """Map each target to code positions whose displacement reaches it."""
    found = {t: [] for t in targets}
    wanted = np.array(sorted(targets), dtype=np.int64)
    for name, va, size, flags in image.sections:
        if not flags & 0x20000000:
            continue
        raw = bytes(image.memory[va:va + size])
        for shift in range(4):
            count = (len(raw) - shift) // 4
            values = np.frombuffer(raw, "<i4", count, shift).astype(np.int64)
            positions = va + shift + 4 * np.arange(count, dtype=np.int64)
            reached = positions + 4 + values
            for immediate in (0, 1, 4):
                hits = np.nonzero(np.isin(reached + immediate, wanted))[0]
                for i in hits:
                    found[int(reached[i]) + immediate].append(int(positions[i]))
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable")
    parser.add_argument("--dumpbin")
    args = parser.parse_args()
    dumpbin = args.dumpbin or sorted(glob.glob(
        "C:/Program Files*/Microsoft Visual Studio/*/*/VC/Tools/MSVC/*/bin/Hostx64/x64/dumpbin.exe"))[-1]

    image = Image(args.executable)
    requested = source_addresses(image)
    units = {}  # begin -> (size, hash, fields)

    def add_unit(begin, end):
        if begin in units:
            return True
        fields = address_fields(image, dumpbin, begin, end)
        offsets = [f[0] for f in fields]
        value = fingerprint(image, begin, end - begin, offsets)
        leaf = image.function(begin) is None
        if leaf:
            others = aligned_matches(image, begin, end - begin, offsets)
        else:
            others = image.by_size[end - begin]
        twins = [other for other in others
                 if fingerprint(image, other, end - begin, offsets) == value]
        if twins != [begin]:
            return False
        units[begin] = (end - begin, value, fields, leaf)
        return True

    def targets_of_units():
        return {f[2] for unit in units.values() for f in unit[2]}

    # Every function the source patches or calls.
    for rva in requested:
        if image.is_code(rva):
            function = image.function(rva) or image.leaf(rva)
            if not add_unit(*function):
                raise SystemExit(f"Function at {function[0]:#x} is not unique")

    def covered(rva):
        return any(b <= rva < b + u[0] for b, u in units.items()) or rva in targets_of_units()

    # Functions that refer to the rest: data, and leaf functions.
    missing = [rva for rva in requested if not covered(rva)]
    refs = references(image, set(missing))
    derived = []
    for rva in missing:
        if covered(rva):
            continue
        candidates = sorted(
            {f for f in (image.function(p) for p in refs[rva]) if f},
            key=lambda f: f[1] - f[0])
        for function in candidates[:40]:
            if add_unit(*function) and rva in targets_of_units():
                break
    for rva in requested:
        if covered(rva):
            continue
        lower = [t for t in targets_of_units() if 0 < rva - t <= 0x200
                 and image.section(t)[0] == image.section(rva)[0]]
        if image.is_code(rva) or not lower:
            raise SystemExit(f"Nothing locates {rva:#x}")
        derived.append((rva, max(lower)))

    # Only constants the patches point the game at. Ones the patches overwrite
    # are already checked by their stock bytes.
    source = re.sub(r"//[^\n]*", "", (ROOT / "src" / "CreationsMenu.cpp").read_text(encoding="utf-8"))
    replacements = set()
    for call in re.findall(r"\bRedirect\(\s*[^,;]+,\s*[^,;]+,([^;]+)\);", source):
        replacements |= {int(v, 16) for v in re.findall(r"0x4F[0-9A-Fa-f]{5}", call)}
    checks = []
    for rva in sorted(replacements):
        if image.section(rva)[0] == ".rdata":
            pointer = struct.unpack_from("<Q", image.memory, rva)[0]
            if not image.base <= pointer < image.base + image.size:
                checks.append((rva, image.u32(rva)))

    lines = [
        "// Generated by tools/generate_signatures.py. Do not edit.",
        "#pragma once",
        "",
        "namespace gameLookup {",
        "inline constexpr Field fields[]{",
    ]
    rows, first = [], 0
    for begin, (size, value, fields, leaf) in sorted(units.items()):
        for offset, raw, target, relative in fields:
            lines.append(f"    {{ 0x{offset:X}, 0x{raw:X}, 0x{target:X}, {str(relative).lower()} }},")
        rows.append(f"    {{ 0x{begin:X}, 0x{size:X}, 0x{value:016X}ull, {first}, {len(fields)}, "
                    f"{str(leaf).lower()}, 0x{image.memory[begin]:02X} }},")
        first += len(fields)
    lines += ["};", "", "inline constexpr Unit units[]{", *rows, "};", ""]
    lines += ["inline constexpr Derived derived[]{",
              *[f"    {{ 0x{r:X}, 0x{f:X} }}," for r, f in derived],
              *([] if derived else ["    { 0, 0 },"]), "};", ""]
    lines += ["inline constexpr Check checks[]{",
              *[f"    {{ 0x{r:X}, 0x{v:X} }}," for r, v in checks], "};", ""]
    lines += ["inline constexpr std::uint32_t requested[]{",
              *[f"    0x{r:X}," for r in requested], "};", "}", ""]
    (ROOT / "src" / "GameSignatures.h").write_text("\n".join(lines), encoding="utf-8", newline="\r\n")
    print(f"{len(requested)} addresses, {len(units)} functions, {first} masked fields, "
          f"{len(derived)} derived, {len(checks)} constants")


if __name__ == "__main__":
    main()
