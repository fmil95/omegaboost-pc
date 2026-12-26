"""Lays out the game's variables as they were on the PS1, before linking.

usage: layout.py <file with the paths of the objects, one a line>

The names that the decomp gives to variables are their addresses on the PS1. The
game counts on some of what those say:

 - Neighbours. A list may be a variable followed by an array (D_80120088 and
   D_8012008C), read as one. The PS1's compiler kept the order that they are written
   in; Microsoft's does not, and has those that start as zero elsewhere. Here the
   variables of each source file are put back in order, as far apart as they were.
 - Names for places inside a variable (D_800A7C34 is 4 bytes into D_800A7C30, two
   views of the same thing), which came from the PS1's linker script. Neither C nor
   the Windows linker can say that, so they are added to the object that has the
   variable. It is an error if the place is past the variable's end.

Only distances matter: where it all ends up in memory is Windows' choice.
"""
import collections, re, struct, sys

NAME = re.compile(r"_((?:[a-z]+\d*_)?)D_(80[0-9A-F]{6})")
DONE = "_ob_laid_out"  # an object that has this has been here
FAR = 0x400  # a hole of this size is no hole: what follows was in another part of the file
UNINITIALIZED, INITIALIZED = 0x80, 0x40


class Section:
    def __init__(self, d, at):
        self.at = at
        self.size, self.raw, self.relocs, _, self.nrelocs = struct.unpack_from("<IIIIH", d, at + 16)
        self.flags = struct.unpack_from("<I", d, at + 36)[0]


class Object:
    def __init__(self, path):
        self.path = path
        d = self.data = bytearray(open(path, "rb").read())
        count, self.table, self.count = struct.unpack_from("<H4xII", d, 2)
        self.strings = self.table + self.count * 18
        self.sections = [Section(d, 20 + i * 40) for i in range(count)]
        self.symbols, self.undefined, self.done, self.changed = [], [], False, False
        i = 0
        while i < self.count:
            at = self.table + i * 18
            raw, value, section, _, storage, aux = struct.unpack_from("<8sIhHBB", d, at)
            if raw[:4] == b"\0" * 4:
                s = self.strings + struct.unpack_from("<I", raw, 4)[0]
                name = d[s : d.index(b"\0", s)].decode()
            else:
                name = raw.rstrip(b"\0").decode()
            if name == DONE:
                self.done = True
            elif section > 0 and storage in (2, 3) and not aux:
                self.symbols.append([name, section, value, at, storage])
            elif storage == 2 and section == 0 and value == 0:
                self.undefined.append(name)
            i += 1 + aux

    def add(self, names):
        """names: (name, section, value)"""
        strings = self.data[self.strings :]
        table = b""
        for name, section, value in names:
            table += struct.pack("<IIIhHBB", 0, len(strings), value, section, 0, 2 if section > 0 else 3, 0)
            strings += name.encode() + b"\0"
        struct.pack_into("<I", strings, 0, len(strings))
        self.data[self.strings :] = table + strings
        self.count += len(names)
        self.strings += len(names) * 18
        struct.pack_into("<I", self.data, 12, self.count)
        self.changed = True

    def lay_out(self):
        """Every variable into one section, in the PS1's order."""
        if self.done:
            return
        d = self.data
        ours = sorted({s[1] for s in self.symbols if NAME.fullmatch(s[0])})
        ours = [n for n in ours if self.sections[n - 1].flags & 0x20 == 0]
        if not ours:
            return
        # what is in them: from a symbol to the next
        items = []
        for n in ours:
            sec = self.sections[n - 1]
            here = collections.defaultdict(list)
            for s in self.symbols:
                if s[1] == n:
                    here[s[2]].append(s)
            starts = sorted(here)
            if starts[0] != 0:
                if not sec.flags & UNINITIALIZED and any(d[sec.raw : sec.raw + starts[0]]):
                    raise SystemExit(f"layout.py: error: {self.path}: data without a name")
            for start, end in zip(starts, starts[1:] + [sec.size]):
                a = [int(m[2], 16) for m in (NAME.fullmatch(s[0]) for s in here[start]) if m]
                data = None if sec.flags & UNINITIALIZED else bytes(d[sec.raw + start : sec.raw + end])
                items.append([a[0] if a else None, n, start, end - start, data, here[start]])
        named = sorted((i for i in items if i[0] is not None), key=lambda i: i[0])
        target = next((n for n in ours if not self.sections[n - 1].flags & UNINITIALIZED), ours[0])
        zero = bool(self.sections[target - 1].flags & UNINITIALIZED)
        out, size, moved = bytearray(), 0, {}

        def put(item, at):
            nonlocal size
            moved[item[1], item[2]] = at
            if not zero:
                out.extend(bytes(at - len(out)))
                out.extend(item[4] if item[4] is not None else bytes(item[3]))
            size = at + item[3]

        before = None
        for item in named:
            if before is None:
                at = item[0] & 15
            else:
                apart = item[0] - before[0]
                at = moved[before[1], before[2]] + apart
                if apart > before[3] + FAR:
                    at = (size + 15 & ~15) + (item[0] & 15)
                elif at < size:
                    # the end of the one before is only there to align the next
                    if size - at > 15 or (not zero and any(out[at:])):
                        raise SystemExit(f"layout.py: error: {self.path}: {before[5][0][0]} is longer than on the PS1")
                    del out[at:]
            put(item, at)
            before = item
        for item in items:
            if item[0] is None:
                put(item, size + 15 & ~15)
        # the relocations go with what they are in
        relocs = b""
        for n in ours:
            sec = self.sections[n - 1]
            starts = sorted(i[2] for i in items if i[1] == n)
            for k in range(sec.nrelocs):
                at, symbol, kind = struct.unpack_from("<IIH", d, sec.relocs + k * 10)
                start = max(s for s in starts if s <= at)
                relocs += struct.pack("<IIH", moved[n, start] + at - start, symbol, kind)
        for item in items:
            for s in item[5]:
                s[1], s[2] = target, moved[item[1], item[2]]
                struct.pack_into("<Ih", d, s[3] + 8, s[2], target)
        for n in ours:
            struct.pack_into("<IIIIHH", d, self.sections[n - 1].at + 16, 0, 0, 0, 0, 0, 0)
        if len(relocs) // 10 > 0xFFFF:
            raise SystemExit(f"layout.py: error: {self.path}: too many relocations")
        head = self.sections[target - 1].at
        struct.pack_into("<IIIIH", d, head + 16, size, 0 if zero else self.table, self.table + len(out), 0,
                         len(relocs) // 10)
        flags = self.sections[target - 1].flags & ~0xF00000 | 0x500000  # 16 bytes
        struct.pack_into("<I", d, head + 36, flags)
        # the symbol that stands for a section has its size
        i = 0
        while i < self.count:
            at = self.table + i * 18
            section, storage, aux = struct.unpack_from("<h2xBB", d, at + 12)
            if storage == 3 and aux and section in ours:
                new = (size, len(relocs) // 10) if section == target else (0, 0)
                struct.pack_into("<IH", d, at + 18, *new)
            i += 1 + aux
        d[self.table : self.table] = out + relocs
        for s in self.symbols:
            s[3] += len(out) + len(relocs)
        self.table += len(out) + len(relocs)
        self.strings += len(out) + len(relocs)
        struct.pack_into("<I", d, 8, self.table)
        self.sections[target - 1].size = size
        self.add([(DONE, -1, 0)])


def main():
    objects = [Object(p.strip()) for p in open(sys.argv[1], encoding="utf-8-sig") if p.strip()]
    where = collections.defaultdict(dict)  # overlay -> address -> (object, section, offset, room)
    have, want = set(), set()
    for o in objects:
        o.lay_out()
        ends = collections.defaultdict(list)
        for name, section, value, _, storage in o.symbols:
            ends[section].append(value)
        for name, section, value, _, storage in o.symbols:
            if storage != 2:
                continue
            have.add(name)
            m = NAME.fullmatch(name)
            if m:
                room = min([v for v in ends[section] if v > value], default=o.sections[section - 1].size) - value
                where[m[1]][int(m[2], 16)] = (o, section, value, room)
        want.update(o.undefined)
    added, bad = collections.defaultdict(list), 0
    for name in sorted(want - have):
        m = NAME.fullmatch(name)
        if not m:
            continue
        address = int(m[2], 16)
        start = max((a for a in where[m[1]] if a <= address), default=None)
        if start is None or address - start >= where[m[1]][start][3]:
            print(f"layout.py: error: {name[1:]} is not in any variable")
            bad = 1
            continue
        o, section, value, _ = where[m[1]][start]
        added[o].append((name, section, value + address - start))
    if bad:
        return 1
    for o, names in added.items():
        o.add(names)
    for o in objects:
        if o.changed:
            open(o.path, "wb").write(o.data)
    return 0


if __name__ == "__main__":
    sys.exit(main())
