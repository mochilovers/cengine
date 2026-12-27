"""Offline check of every batch.add signature in src/component against dumped game images.

   python tools/sigcheck.py <exe> [--game jup|t10|sat] [--func-index <re_reference func_index.txt>] [--only <regex>] [--pattern <sig> [--mod <chain>]]

The runtime scanner returns the first match in image order and never checks uniqueness, so a sig
that "found" something can still point at the wrong place. This reports the match count and the
resolved RVA of each sig, plus the containing function when a func_index is given."""
import argparse
import bisect
import mmap
import os
import re
import struct
import sys

import numpy
import pefile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ADD_RX = re.compile(r"\bbatch\.add(_multi)?\s*\(")
STRING_RX = re.compile(r'"((?:[^"\\]|\\.)*)"')
STEP_RX = re.compile(r"(add|sub)\((0x[0-9a-fA-F]+|\d+)\)|(rip)\(\)|(deref|based_rel)\(\)")
FUNCTION_RX = re.compile(r"void find_(?:(\w+)_)?signatures\s*\([^)]*\)[^{;]*\{")
BRANCH_RX = re.compile(r'if\s*\(((!?)game::is_\w+\(\)(?:\s*(?:\|\||&&)\s*\2game::is_\w+\(\))*)\)\s*\{')
GAME_RX = re.compile(r'game::is_(\w+)\(\)')
GAMES = frozenset(("jup", "t10", "sat"))


class image:
    def __init__(self, path):
        self.file = open(path, "rb")
        self.data = mmap.mmap(self.file.fileno(), 0, access=mmap.ACCESS_READ)
        pe = pefile.PE(data=self.data, fast_load=True)
        self.size = pe.OPTIONAL_HEADER.SizeOfImage
        self.sections = [(s.VirtualAddress, s.VirtualAddress + max(s.Misc_VirtualSize, s.SizeOfRawData),
                          s.PointerToRawData, s.SizeOfRawData, s.Name.rstrip(b"\0").decode(errors="replace"))
                         for s in pe.sections]
        self.memory_layout = all(raw == va for va, _, raw, _, _ in self.sections)

    def read(self, rva, size):
        if self.memory_layout:
            return self.data[rva:rva + size]
        for start, end, raw, raw_size, _ in self.sections:
            if start <= rva < end:
                offset = rva - start
                return self.data[raw + offset:raw + min(offset + size, raw_size)]
        return b""

    def section_of(self, rva):
        for start, end, _, _, name in self.sections:
            if start <= rva < end:
                return name
        return "?"

    def scan(self, data, mask):
        anchor = max((i for i in range(len(mask)) if mask[i] == 0xFF), key=lambda i: data[i] not in (0x00, 0xFF, 0x48, 0xCC), default=None)
        if anchor is None:
            return []
        view = numpy.frombuffer(self.data, dtype=numpy.uint8)
        hits = []
        for start, end, raw, raw_size, _ in self.sections:
            base = start if self.memory_layout else raw
            length = (end - start) if self.memory_layout else raw_size
            length = min(length, len(view) - base) - len(mask)
            if length <= 0:
                continue
            window = view[base + anchor:base + anchor + length]
            candidates = numpy.flatnonzero(window == data[anchor])
            for j in range(len(mask)):
                if j == anchor or mask[j] == 0 or not len(candidates):
                    continue
                candidates = candidates[(view[base + j + candidates] & mask[j]) == data[j]]
            hits.extend(start + int(c) for c in candidates)
        return sorted(hits)


def compile_pattern(pattern):
    data, mask = [], []
    for token in pattern.split():
        if len(token) == 1:
            token = token + "?"
        hi, lo = token[0], token[1]
        data.append((0 if hi == "?" else int(hi, 16) << 4) | (0 if lo == "?" else int(lo, 16)))
        mask.append((0 if hi == "?" else 0xF0) | (0 if lo == "?" else 0x0F))
    return data, mask


def apply_mod(img, rva, chain):
    for m in STEP_RX.finditer(chain or ""):
        if m.group(1) == "add":
            rva += int(m.group(2), 0)
        elif m.group(1) == "sub":
            rva -= int(m.group(2), 0)
        elif m.group(3):
            rva = rva + struct.unpack("<i", img.read(rva, 4))[0] + 4
        elif m.group(4):
            rva = struct.unpack("<i", img.read(rva, 4))[0]
    return rva


def split_args(text):
    args, depth, current, quote = [], 0, [], False
    i = 0
    while i < len(text):
        c = text[i]
        if quote:
            current.append(c)
            if c == "\\":
                current.append(text[i + 1])
                i += 1
            elif c == '"':
                quote = False
        elif c == '"':
            quote = True
            current.append(c)
        elif c in "([{":
            depth += 1
            current.append(c)
        elif c in ")]}":
            if depth == 0:
                args.append("".join(current).strip())
                return args, i
            depth -= 1
            current.append(c)
        elif c == "," and depth == 0:
            args.append("".join(current).strip())
            current = []
        else:
            current.append(c)
        i += 1
    return args, i


def closing_brace(text, open_index):
    depth = 0
    for i in range(open_index, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return i
    return len(text)


def game_ranges(text):
    ranges = []
    for function in FUNCTION_RX.finditer(text):
        body_start = function.end() - 1
        body_end = closing_brace(text, body_start)
        if function.group(1):
            ranges.append((body_start, body_end, frozenset((function.group(1),))))
            continue
        for branch in BRANCH_RX.finditer(text, body_start, body_end):
            block_start = branch.end() - 1
            block_end = closing_brace(text, block_start)
            named = frozenset(GAME_RX.findall(branch.group(1)))
            inside = GAMES - named if branch.group(2) else named
            ranges.append((block_start, block_end, inside))
            if "return;" in text[block_start:block_end]:
                ranges.append((block_end, body_end, GAMES - inside))
    return ranges


def games_at(ranges, position):
    games = GAMES
    for start, end, allowed in ranges:
        if start <= position < end:
            games = games & allowed
    return games


def extract_sigs():
    sigs = []
    folder = os.path.join(ROOT, "src", "component")
    for name in sorted(os.listdir(folder)):
        if not name.endswith(".cpp"):
            continue
        text = open(os.path.join(folder, name), encoding="utf-8", errors="replace").read()
        ranges = game_ranges(text)
        for m in ADD_RX.finditer(text):
            args, _ = split_args(text[m.end():])
            line = text.count("\n", 0, m.start()) + 1
            ident = re.search(r"SETUP_\w+\(([^)]*)\)", args[0])
            label = ident.group(1).strip() if ident else args[0]
            pattern_index = 2 if args[0].startswith('"') else 1
            pattern_arg = args[pattern_index]
            if not pattern_arg.startswith('"'):
                definitions = re.findall(re.escape(pattern_arg) + r"\s*=\s*((?:\s*\"(?:[^\"\\]|\\.)*\")+)\s*;", text[:m.start()])
                pattern_arg = definitions[-1] if definitions else ""
            pattern = " ".join(STRING_RX.findall(pattern_arg))
            mod = ", ".join(args[pattern_index + 1:])
            chain = None
            if "GRAB_CALL" in mod:
                chain = "add(1).rip()"
            elif "SETUP_MOD" in mod or "SETUP_OFFSET_MOD" in mod:
                chain = re.search(r"SETUP_(?:OFFSET_)?MOD\((.*)\)\s*$", mod, re.S).group(1)
            kind = "multi" if m.group(1) else ("offset" if "SETUP_OFFSET" in args[0] else "pointer")
            custom = bool(mod) and chain is None
            sigs.append(dict(file=name, line=line, name=label, pattern=pattern, chain=chain, kind=kind, custom=custom,
                             games=games_at(ranges, m.start())))
    return sigs


class func_index:
    def __init__(self, path):
        self.starts, self.entries = [], []
        rx = re.compile(r"^\d+:; FUNC ([0-9a-fA-F]+) ([0-9a-fA-F]+) (.*)$")
        for line in open(path, encoding="utf-8", errors="replace"):
            m = rx.match(line.strip())
            if m:
                self.starts.append(int(m.group(1), 16))
                self.entries.append((int(m.group(1), 16), int(m.group(2), 16), m.group(3)))
        self.base = 0
        segments = os.path.join(os.path.dirname(path), "segments.txt")
        if os.path.exists(segments):
            header = re.search(r"imagebase ([0-9a-fA-F]+)", open(segments, encoding="utf-8").readline())
            if header:
                self.base = int(header.group(1), 16)

    def find(self, rva):
        address = rva + self.base
        i = bisect.bisect_right(self.starts, address) - 1
        if i >= 0 and self.entries[i][0] <= address < self.entries[i][1]:
            start, _, name = self.entries[i]
            return "%s+%X" % (name, address - start) if address != start else name
        return None


def disasm(img, rva, count):
    import capstone
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    lines = []
    for address, size, mnemonic, op_str in md.disasm_lite(img.read(rva, count * 15), rva):
        lines.append("        %x %-7s %s" % (address, mnemonic, op_str))
        if len(lines) == count:
            break
    return "\n".join(lines)


def describe(img, index, sig):
    hits = img.scan(*compile_pattern(sig["pattern"]))
    if not hits:
        return "MISS", hits, None
    target = apply_mod(img, hits[0], sig["chain"]) if sig["kind"] != "offset" else hits[0]
    sig["target"] = target
    where = index.find(target) if index else None
    if len(hits) == 1:
        status = "OK"
    else:
        same = sig["kind"] != "offset" and len({apply_mod(img, h, sig["chain"]) for h in hits[:64]}) == 1
        status = ("SAME%d" if same else "DUP%d") % len(hits)
    return status, hits, "%x %s %s" % (target, img.section_of(target), where or "")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("exe")
    parser.add_argument("--game", choices=sorted(GAMES), help="only the sigs this game's branches register")
    parser.add_argument("--func-index")
    parser.add_argument("--only")
    parser.add_argument("--pattern")
    parser.add_argument("--mod")
    parser.add_argument("--disasm", type=int, default=0, help="print this many instructions at each resolved target")
    args = parser.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")

    img = image(args.exe)
    index = func_index(args.func_index) if args.func_index else None

    if args.pattern:
        sig = dict(pattern=args.pattern, chain=args.mod, kind="pointer")
        status, hits, target = describe(img, index, sig)
        print(status, " ".join("%x" % h for h in hits[:8]), "->", target)
        if args.disasm and hits:
            print(disasm(img, sig["target"], args.disasm))
        return

    only = re.compile(args.only) if args.only else None
    for sig in extract_sigs():
        if only and not only.search(sig["name"]):
            continue
        if args.game and args.game not in sig["games"]:
            continue
        status, hits, target = describe(img, index, sig)
        flags = " custom-mod" if sig["custom"] else ""
        print("%-6s %-55s %s:%d%s  first=%s -> %s" % (
            status, sig["name"], sig["file"], sig["line"], flags,
            "%x" % hits[0] if hits else "-", target or "-"))
        if args.disasm and hits and sig["kind"] != "offset":
            print(disasm(img, sig["target"], args.disasm))


if __name__ == "__main__":
    main()
