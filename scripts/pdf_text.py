"""The text in a PDF, for the checkers (scripts/check_macs.py, scripts/check_binary_strings.py). Standard library only.

    pdf_text.read(raw) -> ([line, ..], pictures), or Unread when the file is not understood in full.

STRICT, on purpose: few PDFs live here, so what is not known is refused, not guessed at. Every byte outside the objects is
the header, a table or a trailer. Every stream is of a kind listed in _roles(). Every command that draws is in OPS. Every
font has its widths, and a map to letters or a plain Latin encoding. A file saved twice, encrypted, or without any text is refused too.
It is meant for what a browser prints; other programs' PDFs are often refused. A person who has opened the file can let its
exact bytes through: a `pdf-unread` line in scripts/binary-allow.txt.

A LINE is a tuple: the same drawn line read once for each of GAPS, because a PDF says where letters are, not where words end.
The gap before a piece is measured from the end of the one before it. Every string and name in the file's objects is a line
too: the title, links, bookmarks, form fields.

NOT SEEN: words inside a picture (`pictures` counts them), letters drawn as shapes, a line whose parts are drawn out of
order, letters set more than half their own size apart.
"""
import re
import unicodedata
import zlib


class Unread(Exception):
    """This PDF is not understood in full; the message says which part, never its content."""


class Ref(int):
    """`12 0 R`: a reference to object 12."""


WS = rb"\x00\t\n\x0c\r "
ESC = {b"n": b"\n", b"r": b"\r", b"t": b"\t", b"b": b"\b", b"f": b"\f"}
TOKEN = re.compile(rb"[%s]*(/[^%s()<>\[\]{}/%%]*|<<|>>|<[0-9A-Fa-f%s]*>|[\[\]]|\(|[^%s()<>\[\]{}/%%]+)" % (WS, WS, WS, WS))
NUMBER = re.compile(rb"[-+]?(\d+\.?\d*|\.\d+)")
OPS = frozenset(rb"""q Q cm w J j M d ri i gs m l c v y h re S s f F f* B B* b b* n W W* BT ET Tf Tr Td TD Tm Tj TJ Do
    d0 d1 CS cs SC SCN sc scn G g RG rg K k sh MP DP BMC BDC EMC""".split())
GAPS = (0.08, 0.2, 0.5)     # a gap wider than this many times the letters' size is a space
MAP_WORDS = frozenset(rb"findresource begin dict def end pop defineresource currentdict begincmap endcmap CMapName".split())
OUTSIDE = re.compile(rb"\s*(?:(?:xref[\s\dnf]*)?trailer\s*(<<.*>>)\s*)?(?:startxref\s+\d+\s+%%EOF)?\s*", re.S)
TRAILER = {"/Size", "/Root", "/Info", "/ID", "/Prev", "/XRefStm"}
XREF = TRAILER | {"/Type", "/W", "/Index", "/Filter", "/DecodeParms", "/Length"}
CAP = 64 * 1024 * 1024      # inflated bytes per file


def _literal(d, i):
    """The bytes of the (string) whose "(" is at i, and where it ends."""
    out, depth, i = bytearray(), 1, i + 1
    while i < len(d):
        c = d[i:i + 1]
        if c == b"\\":
            n = d[i + 1:i + 2]
            m = re.compile(rb"[0-7]{1,3}").match(d, i + 1)
            if m:
                out.append(int(m.group(), 8) & 255)
                i = m.end()
            elif n in (b"\r", b"\n"):
                i += 3 if d[i + 1:i + 3] == b"\r\n" else 2
            else:
                out += ESC.get(n, n)
                i += 2
            continue
        depth += (c == b"(") - (c == b")")
        if depth == 0:
            return bytes(out), i + 1
        out += c
        i += 1
    raise Unread("a string that never ends")


def _tokens(d):
    """bytes for a string, str for a /name, int or float for a number, (word,) for anything else. A comment is refused."""
    i, d = 0, d.rstrip(b"\x00\t\n\x0c\r ")
    while i < len(d):
        m = TOKEN.match(d, i)
        if not m:
            raise Unread("something between its parts")
        t, i = m.group(1), m.end()
        if t == b"(":
            s, i = _literal(d, m.start(1))
            yield s
        elif t[:1] == b"<" and t != b"<<":
            h = re.sub(rb"[^0-9A-Fa-f]", b"", t)
            yield bytes.fromhex((h + b"0" * (len(h) % 2)).decode("ascii"))
        elif t[:1] == b"/":
            yield re.sub(r"#([0-9A-Fa-f]{2})", lambda x: chr(int(x.group(1), 16)), t.decode("latin-1"))
        elif NUMBER.fullmatch(t):
            yield float(t) if b"." in t else int(t)
        else:
            yield (t,)


def _nest(stack, t):
    """Take one token of an object into `stack`; True if it was a part of a value, False for a word that is not."""
    if t in ((b"<<",), (b"[",)):
        stack.append([t])
    elif t == (b"]",):
        v = stack.pop()
        if v[0] != (b"[",):
            raise Unread("a list")
        stack[-1].append(v[1:])
    elif t == (b">>",):
        v = stack.pop()
        keys = v[1::2]
        if v[0] != (b"<<",) or not len(v) % 2 or not all(isinstance(k, str) for k in keys) or len(set(keys)) != len(keys):
            raise Unread("a dictionary")
        stack[-1].append(dict(zip(keys, v[2::2])))
    elif t == (b"R",):
        stack[-1][-2:] = [Ref(stack[-1][-2])]
    elif isinstance(t, tuple) and t[0] not in (b"true", b"false", b"null"):
        return False
    else:
        stack[-1].append(None if isinstance(t, tuple) else t)
    return True


def _value(d):
    """The one value an object holds."""
    stack = [[]]
    for t in _tokens(d):
        if not _nest(stack, t):
            raise Unread("a word an object cannot hold")
    if len(stack) != 1 or len(stack[0]) > 1:
        raise Unread("an object")
    return stack[0][0] if stack[0] else None


def _inflate(head, data):
    f = head.get("/Filter")
    if f is None:
        return data
    if f not in ("/FlateDecode", ["/FlateDecode"]) or head.get("/DecodeParms") is not None:
        raise Unread("a stream packed another way")
    z = zlib.decompressobj()
    d = z.decompress(data, CAP)
    if z.unconsumed_tail or not z.eof or z.unused_data.strip():
        raise Unread("a cut or oversized stream")
    return d


def _tail(d, allowed):
    """A trailer that holds what it must and nothing to read: a title belongs in an object."""
    marks = d.get("/ID", [])
    if not set(d) <= allowed or any(len(x) != 16 for x in marks) or any(
            isinstance(x, (bytes, dict)) for k, v in d.items() if k not in ("/ID", "/DecodeParms") for x in _walk(v)):
        raise Unread("its trailer")


def _objects(raw):
    """{number: (value, stream bytes or None)}: the whole file, those in object streams too."""
    m = re.compile(rb"%PDF-\d\.\d\s+(?:%[\x80-\xff]+\s+)?").match(raw)
    if not m:
        raise Unread("its header")
    objs, i = {}, m.end()

    def add(n, v, data):
        if n in objs:
            raise Unread("an object saved twice")
        objs[n] = (v, data)
    while True:
        m = re.compile(rb"(?<!\d)(\d+)\s+\d+\s+obj\b").search(raw, i)
        o = OUTSIDE.fullmatch(raw, i, m.start() if m else len(raw))
        if not o:
            raise Unread("something outside its objects")
        if o.group(1):
            _tail(_value(o.group(1)), TRAILER)
        if not m:
            break
        s = re.compile(rb"\bstream\r?\n|\bendobj\b").search(raw, m.end())
        if not s:
            raise Unread("an object that never ends")
        data, i = None, s.end()
        if s.group() != b"endobj":
            e = re.compile(rb"endstream\s+endobj\b").search(raw, i)
            if not e:
                raise Unread("a stream that never ends")
            data, i = raw[i:e.start()], e.end()
        add(int(m.group(1)), _value(raw[m.end():s.start()]), data)
    for head, data in list(objs.values()):
        if data is not None and head.get("/Type") == "/ObjStm":
            d, f = _inflate(head, data), head["/First"]
            pairs = [int(x) for x in d[:f].split()]
            ends = pairs[3::2] + [len(d) - f]
            if len(pairs) != 2 * head["/N"] or pairs[1] or sorted(pairs[1::2]) != pairs[1::2]:
                raise Unread("an object stream")
            for n, a, b in zip(pairs[0::2], pairs[1::2], ends):
                add(n, _value(d[f + a:f + b]), None)
    return objs


def _walk(v):
    """Every value inside a value, itself first."""
    yield v
    for x in v.values() if isinstance(v, dict) else v if isinstance(v, list) else ():
        yield from _walk(x)


def _sure(s):
    """Drawn letters that are letters: no unknown, private, control or invisible ones."""
    if any(c == "\ufffd" or (unicodedata.category(c)[0] == "C" and c not in "\t\r\n") for c in s):
        raise Unread("a glyph with no letter")
    return s


def _plain(b):
    if b[:2] in (b"\xfe\xff", b"\xff\xfe"):
        return b.decode("utf-16", "replace")
    return b[3:].decode("utf-8", "replace") if b[:3] == b"\xef\xbb\xbf" else b.decode("cp1252", "replace")


def _cmap(d):
    """{code: text} from a ToUnicode map, every code of one length."""
    out, stack, run = {}, [[]], None

    def put(code, to):
        if not isinstance(to, bytes) or out.setdefault(code, to.decode("utf-16-be")) != to.decode("utf-16-be"):
            raise Unread("a glyph map")
    for t in _tokens(d):
        if isinstance(t, tuple) and t[0][:5] == b"begin" and t[0][5:] in (b"bfchar", b"bfrange", b"codespacerange"):
            run, stack = t[0][5:], [[]]
        elif run and t == (b"end" + run,):
            v = stack[0]
            step = 2 if run != b"bfrange" else 3
            if len(stack) != 1 or len(v) % step:
                raise Unread("a glyph map")
            for k in range(0, len(v) if run != b"codespacerange" else 0, step):
                if step == 2:
                    put(v[k], v[k + 1])
                    continue
                a, b, n, to = int.from_bytes(v[k], "big"), int.from_bytes(v[k + 1], "big"), len(v[k]), v[k + 2]
                if not 0 <= b - a <= 0xFFFF or (isinstance(to, list) and len(to) != b - a + 1):
                    raise Unread("a glyph map")
                for c in range(b - a + 1):
                    put((a + c).to_bytes(n, "big"), to[c] if isinstance(to, list) else to[:-2] + (int.from_bytes(to[-2:], "big") + c).to_bytes(2, "big"))
            run, stack = None, [[]]
        elif not _nest(stack, t) and (run or t[0] not in MAP_WORDS):
            raise Unread("a glyph map")
    if len({len(k) for k in out}) != 1:
        raise Unread("a glyph map")
    return out


class _File:
    def __init__(self, raw):
        self.objs, self.used, self.readers, self.names = _objects(raw), 0, {}, set()

    def get(self, v):
        for _ in range(9):
            if not isinstance(v, Ref):
                return v
            v = self.objs.get(v, (None, None))[0]
        raise Unread("a reference that never ends")

    def stream(self, ref):
        head, data = self.objs[ref]
        if not isinstance(ref, Ref) or data is None:
            raise Unread("a stream that is not there")
        d = _inflate(head, data)
        self.used += len(d)
        if self.used > CAP:
            raise Unread("too much of it")
        return d

    def widths(self, font):
        """code -> how wide its letter is, in ems."""
        if font.get("/Subtype") != "/Type0":
            first, row = font["/FirstChar"], self.get(font["/Widths"])
            em = self.get(font["/FontMatrix"])[0] if font["/Subtype"] == "/Type3" else 0.001
            return {first + k: w * em for k, w in enumerate(row)}.__getitem__
        inner = self.get(self.get(font["/DescendantFonts"])[0])
        row, table, k = self.get(inner.get("/W")) or [], {}, 0
        while k < len(row):
            if isinstance(self.get(row[k + 1]), list):
                table.update((row[k] + n, w) for n, w in enumerate(self.get(row[k + 1])))
                k += 2
            else:
                table.update((c, row[k + 2]) for c in range(row[k], min(row[k + 1], 0xFFFF) + 1))
                k += 3
        return lambda c: table.get(c, inner.get("/DW", 1000)) * 0.001

    def reader(self, font):
        """bytes -> (text, width in ems) for one font dictionary."""
        kind, enc, wide = font.get("/Subtype"), self.get(font.get("/Encoding")), self.widths(font)
        if "/ToUnicode" in font:
            if kind == "/Type0" and enc != "/Identity-H":
                raise Unread("a font's encoding")
            table = _cmap(self.stream(font["/ToUnicode"]))
            step = len(next(iter(table)))
        elif kind in ("/Type1", "/TrueType") and enc == "/WinAnsiEncoding":
            table, step = {bytes([c]): bytes([c]).decode("cp1252", "replace") for c in range(256)}, 1
        else:
            raise Unread("a font with no map to letters")

        def read(b):
            codes = [b[i:i + step] for i in range(0, len(b), step)]
            text = [table.get(c) for c in codes]
            if None in text:
                raise Unread("a glyph its font's map leaves out")
            return "".join(text), sum(wide(int.from_bytes(c, "big")) for c in codes)
        return read

    def content(self, d, resources):
        """The lines one page, form or glyph draws. See the head of this file for what a line is."""
        fonts = self.get((self.get(resources) or {}).get("/Font")) or {}
        out, line, args, saved, font, size = [], [], [[]], [], None, 1
        page = text = (1, 1, 0, 0)          # each: scale along and up, then the place; `text` lies within `page`
        pen = after = height = 0            # `pen`: how far along its text; `after`, `height`: where the last piece ended

        def end():
            if line:
                out.append(tuple(dict.fromkeys("".join(" " * (gap > g or gap < -0.5) + s for gap, s in line) for g in GAPS)))
                line.clear()

        def within(m, a, d, x, y):
            return m[0] * a, m[1] * d, m[2] + m[0] * x, m[3] + m[1] * y
        for t in _tokens(d):
            if _nest(args, t):
                continue
            op, a = t[0].decode("latin-1"), args[0]
            if t[0] not in OPS or len(args) != 1:
                raise Unread("a drawing command")
            if op == "Tf":
                f = self.get(fonts.get(a[0]))
                if not f:
                    raise Unread("a font it does not name")
                if id(f) not in self.readers:
                    self.readers[id(f)] = self.reader(f)
                font, size = self.readers[id(f)], abs(a[1])
            elif op in ("Tj", "TJ"):
                if font is None:
                    raise Unread("text with no font of its own")
                along, _, x, y = within(page, *text)
                if along <= 0 or not size:
                    raise Unread("text that is mirrored, or has no size")
                if round(y, 2) != height:
                    end()
                height = round(y, 2)
                for v in a[0] if op == "TJ" else a:
                    if isinstance(v, bytes):
                        s, w = font(v)
                        line.append(((x + along * pen - after) / (along * size) if line else 0, _sure(s)))
                        pen += w * size
                        after = x + along * pen
                    else:
                        pen -= v / 1000 * size
            elif op == "BT":
                text, pen = (1, 1, 0, 0), 0
            elif op in ("Td", "TD"):
                text, pen = within(text, 1, 1, a[0], a[1]), 0
            elif op in ("Tm", "cm"):
                if a[1] or (op == "cm" and a[2]):
                    raise Unread("text that is not level")
                if op == "cm":
                    page = within(page, a[0], a[3], a[4], a[5])
                else:
                    text, pen = (a[0], a[3], a[4], a[5]), 0
            elif op == "q":
                saved.append((font, size, page))
            elif op == "Q":
                font, size, page = saved.pop()
            else:                                   # a note beside the text, a replacement for it, a name
                out += [(_plain(v),) for v in _walk(a) if isinstance(v, bytes)]
                self.names.update(k for v in _walk(a) for k in ([v] if isinstance(v, str) else v if isinstance(v, dict) else ()))
            args[0].clear()
        end()
        if args != [[]]:
            raise Unread("a drawing command")
        for k in range(len(out) - 5):
            if all(len(way[0].strip()) == 1 for way in out[k:k + 6]):
                raise Unread("letters set one below another")
        return out

    def lines(self):
        """The drawn lines, the pictures, and a refusal for any stream that is none of these."""
        out, pictures, known = [], 0, set()
        for v in [x for value, _ in self.objs.values() for x in _walk(value)]:
            if isinstance(v, list) and v[:1] == ["/ICCBased"]:
                known.add(v[1])
            if not isinstance(v, dict):
                continue
            known.update(v[k] for k in ("/ToUnicode", "/FontFile", "/FontFile2", "/FontFile3") if k in v)
            if isinstance(v.get("/Font"), list) or "/F" in v and "/Length" in v:
                raise Unread("a font set another way, or a stream kept elsewhere")
            if v.get("/Type") == "/Page" and "/Contents" in v:
                c, node, up = self.get(v["/Contents"]), v, 0
                parts = c if isinstance(c, list) else [v["/Contents"]]
                while "/Resources" not in node and up < 50:
                    node, up = self.get(node.get("/Parent")) or {}, up + 1
                out += self.content(b"\n".join(self.stream(p) for p in parts), node.get("/Resources"))
                known.update(parts)
            if v.get("/Subtype") == "/Type3":
                glyphs = list(self.get(v["/CharProcs"]).values())
                out += [w for g in glyphs for w in self.content(self.stream(g), v.get("/Resources"))]
                known.update(glyphs)
        for n, (head, data) in self.objs.items():
            if data is None or n in known:
                continue
            kind, sub = head.get("/Type"), head.get("/Subtype")
            if sub == "/Image":
                pictures += 1
                if b"Exif\0" in data or b"ns.adobe.com/xap" in data:
                    raise Unread("a picture with notes of its own")
            elif sub == "/Form" or head.get("/PatternType") == 1:
                out += self.content(self.stream(Ref(n)), head.get("/Resources"))
            elif (kind, sub) == ("/Metadata", "/XML"):
                d = self.stream(Ref(n)).decode("utf-8")
                if "&#" in d or "\0" in d:
                    raise Unread("a note it cannot spell")
                out += [(s,) for s in d.splitlines()]
            elif kind == "/XRef":
                _tail(head, XREF)
            elif kind != "/ObjStm" and head.get("/FunctionType") not in (0, 4):
                raise Unread("a stream of a kind it does not know")
        if not any(way.strip() for line in out for way in line):
            raise Unread("no text")
        for head, _ in self.objs.values():
            for v in _walk(head) if not (isinstance(head, dict) and head.get("/Type") == "/XRef") else ():
                out += [(s,) for s in re.split(r"[\r\n]+", _plain(v))] if isinstance(v, bytes) else []
                self.names.update([v] if isinstance(v, str) else v if isinstance(v, dict) else ())
        return out + [(s[1:],) for s in sorted(self.names)], pictures


def read(raw):
    """([line, ..], how many pictures), or Unread."""
    try:
        return _File(raw).lines()
    except (LookupError, ValueError, TypeError, AttributeError, ArithmeticError, RecursionError, zlib.error):
        raise Unread("something malformed") from None     # Python's own message could quote the file


def is_pdf(rel, raw):
    return rel.lower().endswith(".pdf") or raw[:5] == b"%PDF-"


# ------------------------------------------------------------------------------------------- for the selftests

def _packed(d, more=b""):
    z = zlib.compress(d)
    return b"<<%s/Filter /FlateDecode /Length %d>>stream\n%s\nendstream" % (more, len(z), z)


def _bytes(objs, trailer=b""):
    """A PDF file holding {number: body}."""
    body = b"".join(b"%d 0 obj\n%s\nendobj\n" % kv for kv in objs.items())
    return b"%PDF-1.4\n%\xd3\xeb\xe9\xe1\n" + body + b"trailer <</Root 1 0 R" + trailer + b">>\nstartxref\n0\n%%EOF\n"


LATIN = b"<</Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding /FirstChar 32 /Widths [" + b"667 " * 224 + b"]>>"
MAPPED = b"<</Type /Font /Subtype /Type0 /Encoding /Identity-H /DescendantFonts [<</Subtype /CIDFontType2 /DW 667>>] /ToUnicode 6 0 R>>"
TREE = {1: b"<</Type /Catalog /Pages 2 0 R>>", 2: b"<</Type /Pages /Kids [3 0 R] /Count 1>>",
        3: b"<</Type /Page /Parent 2 0 R /Contents 4 0 R /Resources <</Font 7 0 R>>>>"}


def made_up(text, shape="glyphs", extra=None):
    """A small PDF that draws `text`, one line per entry, for a checker's selftest. `extra` is {number: body}, from 9 up.

    glyphs     as a browser prints one: glyph numbers in hex, a compressed page, a compressed map to letters
    letters    the text itself in (strings), a few letters at a time; the fonts' dictionary packed in an object stream
    unmapped   as glyphs, with no map to letters
    encrypted  as glyphs, marked as encrypted
    empty      a page that draws no text
    """
    letters = sorted(set("".join(text)))
    code = {c: b"%04X" % (i + 3) for i, c in enumerate(letters)}
    if shape == "letters":
        def part(s):
            return b"(" + re.sub(rb"([()\\])", rb"\\\1", s.encode("cp1252")) + b")"
        draw = [b"[" + b" -20 ".join(part(s[i:i + 3]) for i in range(0, len(s), 3)) + b"] TJ" for s in text]
        font = LATIN
    else:
        draw = [b" ".join(b"<" + code[c] + b"> Tj 6 0 Td" for c in s) for s in text]
        font = MAPPED.replace(b" /ToUnicode 6 0 R", b"") if shape == "unmapped" else MAPPED
    page = b"".join(b"BT /F1 9 Tf 1 0 0 1 20 %d Tm %s ET\n" % (700 - 12 * i, d) for i, d in enumerate(draw))
    chars = b"\n".join(b"<" + code[c] + b"> <" + c.encode("utf-16-be").hex().encode() + b">" for c in letters)
    objs = dict(TREE)
    objs[4] = _packed(b"0 0 10 10 re f" if shape == "empty" else page)
    objs[5], objs[6] = font, _packed(b"%d beginbfchar\n%s\nendbfchar" % (len(letters), chars))
    if shape == "letters":
        del objs[6]
        objs[8] = _packed(b"7 0 <</F1 5 0 R>>", b"/Type /ObjStm /N 1 /First 4 ")
    else:
        objs[7] = b"<</F1 5 0 R>>"
    return _bytes({**objs, **(extra or {})}, b" /Encrypt 9 0 R" if shape == "encrypted" else b"")


def odd(name, code):
    """{letter: (what, PDF)}: a name or a code kept where a simpler reader misses it. Each must be found, or refused."""
    n, c = name.encode(), code.encode()
    ok = b"BT /F1 9 Tf 1 0 0 1 20 700 Tm (An ordinary page) Tj ET\n"
    show = b"BT /F1 9 Tf (" + n + b") Tj ET"
    two = b"<</F1 5 0 R /F2 9 0 R>>"

    def pdf(page, more=None, contents=b"4 0 R", tail=b"", trailer=b""):
        objs = {**TREE, 4: _packed(page), 5: LATIN, 7: b"<</F1 5 0 R>>", **(more or {})}
        objs[3] = objs[3].replace(b"4 0 R", contents)
        return _bytes(objs, trailer) + tail

    def climbing(m, dy, k):
        return ok + b"BT /F1 9 Tf " + b" ".join(b"%s 20 %d Tm (%s) Tj" % (m, 90 + dy * i, n[i:i + k]) for i in range(0, len(n), k)) + b" ET"
    both = b"[4 0 R 6 0 R]"
    return {
        "a": ("the font set in one stream, the text in the next", pdf(ok + b"BT /F1 9 Tf", {6: _packed(b"(" + n + b") Tj ET")}, both)),
        "b": ("a form that uses the page's font", pdf(ok + b"/F1 9 Tf /X Do", {6: _packed(b"BT (" + n + b") Tj ET", b"/Subtype /Form ")})),
        "c": ("a filter given by reference", pdf(ok, {6: _packed(show).replace(b"/FlateDecode", b"9 0 R"), 9: b"/FlateDecode"}, both)),
        "d": ("an attached file", pdf(ok, {6: _packed(n, b"/Type /EmbeddedFile ")})),
        "e": ("an embedded font with codes of its own", pdf(ok + b"BT /F2 9 Tf (" + bytes(x + 1 for x in n) + b") Tj ET", {7: two, 9: LATIN.replace(b" /Encoding /WinAnsiEncoding", b"")})),
        "f": ("a map to no letter at all", pdf(ok + b"BT /F2 9 Tf <0001> Tj ET", {7: two, 9: MAPPED, 6: _packed(b"1 beginbfchar <0001> <FFFD> endbfchar")})),
        "g": ("a code moved along its line", pdf(b"BT /F1 9 Tf (Board) Tj 90 0 Td (" + c + b") Tj ET")),
        "h": ("a code beside a word, letter by letter", pdf(b"BT /F1 9 Tf " + b" ".join(b"(%c) Tj 6 0 Td" % ch for ch in b"Board") + b" 40 0 Td " +
                                                            b" ".join(b"(%c) Tj 6 0 Td" % ch for ch in c) + b" ET")),
        "i": ("turned text", pdf(climbing(b"1 1 -1 1", 6, 2))),
        "j": ("letters one below another", pdf(climbing(b"1 0 0 1", -9, 1))),
        "k": ("replacement text", pdf(b"/Span <</ActualText (" + n + b")>> BDC " + ok + b"EMC")),
        "l": ("a glyph its font's map leaves out", pdf(ok + b"BT /F2 9 Tf <0002> Tj ET", {7: two, 9: MAPPED, 6: _packed(b"1 beginbfchar <0001> <0041> endbfchar")})),
        "m": ("a stream nothing points to", pdf(ok, {6: _packed(show)})),
        "n": ("something after the end", pdf(ok, tail=b"% " + n + b"\n")),
        "o": ("an object saved twice", pdf(ok).replace(b"trailer", b"5 0 obj\n" + LATIN + b"\nendobj\ntrailer")),
        "p": ("a word where no word belongs", pdf(ok).replace(b"/Count 1>>", b"/Count 1>> stream ")),
        "q": ("a drawing command nobody knows", pdf(ok + b"/F1 9 Zz")),
        "r": ("a name in the objects", pdf(ok, {6: b"<</Dest /" + n.replace(b"-", b"#2D") + b">>"})),
        "s": ("a code in two pieces, a word on each side", pdf(b"BT /F1 9 Tf (Board) Tj 40 0 Td (" + c[:4] + b") Tj 24 0 Td (" + c[4:] + b") Tj 22 0 Td (ok) Tj ET")),
        "t": ("a code in two pieces, each placed by moving the page", pdf(ok + b"q 1 0 0 1 20 60 cm BT /F1 9 Tf (" + c[:3] + b") Tj ET Q q 1 0 0 1 38 60 cm BT /F1 9 Tf (" + c[3:] + b") Tj ET Q")),
        "u": ("a title in the trailer", pdf(ok, trailer=b" /Info <</Title (" + n + b")>>")),
        "v": ("a note with a zero after each letter", pdf(ok, {6: _packed(name.encode("utf-16-le"), b"/Type /Metadata /Subtype /XML ")})),
        "w": ("a name in a drawing command", pdf(ok + b"/" + n + b" BMC EMC")),
        "x": ("a photo with notes of its own", pdf(ok, {6: b"<</Subtype /Image /Filter /DCTDecode>>stream\n\xff\xd8\xff\xe1..Exif\0\0 " + n + b"\nendstream"})),
    }
