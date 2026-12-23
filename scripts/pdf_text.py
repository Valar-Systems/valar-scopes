"""The text in a PDF, for the checkers (scripts/check_macs.py, scripts/check_binary_strings.py). Standard library only.

    pdf_text.read(raw) -> ([line, ..], pictures), or Unread when the file is not understood in full.

STRICT, on purpose: few PDFs live here, so what is not known is refused, not guessed at. Every byte outside the objects is
the header, a table or a trailer. Every stream is of a kind listed in _roles(). Every command that draws is in OPS. Every
font has a map to letters, or a plain Latin encoding. A file saved twice, encrypted, or without any text is refused too.
It is meant for what a browser prints; other programs' PDFs are often refused. A person who has opened the file can let its
exact bytes through: a `pdf-unread` line in scripts/binary-allow.txt.

A LINE is a tuple: the same drawn line as one word per move, or with its moves as spaces, because a PDF does not say where
words end. Every string and name in the file's objects is a line too: the title, links, bookmarks, form fields.

NOT SEEN: words inside a picture (`pictures` counts them), letters drawn as shapes, a line whose parts are drawn out of order.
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
OPS = frozenset(rb"""q Q cm w J j M d ri i gs m l c v y h re S s f F f* B B* b b* n W W* BT ET Tc Tw Tz TL Tf Tr Ts Td TD Tm T*
    Tj TJ ' " d0 d1 CS cs SC SCN sc scn G g RG rg K k sh Do MP DP BMC BDC EMC""".split())
MAP_WORDS = frozenset(rb"findresource begin dict def end pop defineresource currentdict begincmap endcmap CMapName".split())
OUTSIDE = re.compile(rb"\s*(?:(?:xref[\s\dnf]*)?trailer\s*(<<.*>>)\s*)?(?:startxref\s+\d+\s+%%EOF)?\s*", re.S)
TRAILER = {"/Size", "/Root", "/Info", "/ID", "/Prev", "/XRefStm"}
XREF = TRAILER | {"/Type", "/W", "/Index", "/Filter", "/DecodeParms", "/Length"}
LATIN = re.compile(r"/(Helvetica|Times|Courier)\b")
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
        if not o or (o.group(1) and not set(_value(o.group(1))) <= TRAILER):
            raise Unread("something outside its objects")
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
        self.objs, self.used, self.readers = _objects(raw), 0, {}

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

    def reader(self, font):
        """bytes -> text for one font dictionary."""
        kind, enc = font.get("/Subtype"), self.get(font.get("/Encoding"))
        if "/ToUnicode" in font:
            if kind == "/Type0" and enc != "/Identity-H":
                raise Unread("a font's encoding")
            table = _cmap(self.stream(font["/ToUnicode"]))
            width = len(next(iter(table)))

            def read(b):
                if any(b[i:i + width] not in table for i in range(0, len(b), width)):
                    raise Unread("a glyph its font's map leaves out")
                return "".join(table[b[i:i + width]] for i in range(0, len(b), width))
            return read
        if kind not in ("/Type1", "/TrueType") or not (
                enc == "/WinAnsiEncoding" or (enc is None and "/FontDescriptor" not in font and LATIN.match(font.get("/BaseFont", "")))):
            raise Unread("a font with no map to letters")
        return lambda b: b.decode("cp1252", "replace")

    def content(self, d, resources):
        """The lines one page, form or glyph draws. See the head of this file for what a line is."""
        fonts = self.get((self.get(resources) or {}).get("/Font")) or {}
        out, cur, args, saved, wide = [], [], [[]], [], 1.2      # `wide`: letters are narrower than this many ems
        font, size, x, y, sx, sy, at = None, 1, 0, 0, 1, 1, None

        def end():
            if cur:
                ways = ["".join(w if isinstance(w, str) else " " * (w in gaps) for w in cur) for gaps in ((), (2,), (1, 2))]
                out.append(tuple(dict.fromkeys(ways)))
                cur.clear()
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
            elif op in ("Tj", "TJ", "'", '"'):
                if op in "'\"":
                    end()
                if font is None:
                    raise Unread("text with no font of its own")
                if at and at[1] != round(y, 2):
                    end()
                elif cur and at[0] != x:
                    cur.append(1 if 0 < x - at[0] <= wide * size * abs(sx) else 2)
                at = (x, round(y, 2))
                for v in a[0] if op == "TJ" else a[-1:]:
                    if isinstance(v, bytes):
                        cur.append(_sure(font(v)))
                    elif v < -200:
                        cur.append(2)
            elif [v for v in _walk(a) if isinstance(v, bytes)]:
                out += [(_plain(v),) for v in _walk(a) if isinstance(v, bytes)]       # replacement text, a note
            elif op == "BT":
                x, y, sx, sy = 0, 0, 1, 1
            elif op in ("Td", "TD"):
                x, y = x + a[0] * sx, y + a[1] * sy
            elif op == "T*":
                end()
            elif op in ("Tm", "cm"):
                if a[1] or (op == "cm" and a[2]):
                    raise Unread("text that is not level")
                if op == "cm":
                    end()
                else:
                    sx, sy, x, y = a[0], a[3], a[4], a[5]
            elif op in "qQ":
                end()
                if op == "q":
                    saved.append((font, size))
                else:
                    font, size = saved.pop()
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
            elif sub == "/Form" or head.get("/PatternType") == 1:
                out += self.content(self.stream(Ref(n)), head.get("/Resources"))
            elif (kind, sub) == ("/Metadata", "/XML"):
                d = self.stream(Ref(n)).decode("utf-8")
                if "&#" in d:
                    raise Unread("a note it cannot spell")
                out += [(s,) for s in d.splitlines()]
            elif not (kind == "/ObjStm" or head.get("/FunctionType") in (0, 4) or (kind == "/XRef" and set(head) <= XREF)):
                raise Unread("a stream of a kind it does not know")
        if not any(way.strip() for line in out for way in line):
            raise Unread("no text")
        names = set()
        for head, _ in self.objs.values():
            for v in _walk(head) if not (isinstance(head, dict) and head.get("/Type") == "/XRef") else ():
                out += [(s,) for s in re.split(r"[\r\n]+", _plain(v))] if isinstance(v, bytes) else []
                names.update([v] if isinstance(v, str) else v if isinstance(v, dict) else ())
        return out + [(s[1:],) for s in sorted(names)], pictures


def read(raw):
    """([line, ..], how many pictures), or Unread."""
    try:
        return _File(raw).lines()
    except (LookupError, ValueError, TypeError, AttributeError, OverflowError, RecursionError, zlib.error):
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
        font = b"<</Type /Font /Subtype /Type1 /BaseFont /Helvetica>>"
    else:
        draw = [b" ".join(b"<" + code[c] + b"> Tj 6 0 Td" for c in s) for s in text]
        font = b"<</Type /Font /Subtype /Type0 /Encoding /Identity-H" + (b"" if shape == "unmapped" else b" /ToUnicode 6 0 R") + b">>"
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
    latin = b"<</Type /Font /Subtype /Type1 /BaseFont /Helvetica>>"
    two = b"<</F1 5 0 R /F2 9 0 R>>"
    mapped = b"<</Type /Font /Subtype /Type0 /Encoding /Identity-H /ToUnicode 6 0 R>>"

    def pdf(page, more=None, contents=b"4 0 R", tail=b""):
        objs = {**TREE, 4: _packed(page), 5: latin, 7: b"<</F1 5 0 R>>", **(more or {})}
        objs[3] = objs[3].replace(b"4 0 R", contents)
        return _bytes(objs) + tail

    def climbing(m, dy, k):
        return ok + b"BT /F1 9 Tf " + b" ".join(b"%s 20 %d Tm (%s) Tj" % (m, 90 + dy * i, n[i:i + k]) for i in range(0, len(n), k)) + b" ET"
    both = b"[4 0 R 6 0 R]"
    return {
        "a": ("the font set in one stream, the text in the next", pdf(ok + b"BT /F1 9 Tf", {6: _packed(b"(" + n + b") Tj ET")}, both)),
        "b": ("a form that uses the page's font", pdf(ok + b"/F1 9 Tf /X Do", {6: _packed(b"BT (" + n + b") Tj ET", b"/Subtype /Form ")})),
        "c": ("a filter given by reference", pdf(ok, {6: _packed(show).replace(b"/FlateDecode", b"9 0 R"), 9: b"/FlateDecode"}, both)),
        "d": ("an attached file", pdf(ok, {6: _packed(n, b"/Type /EmbeddedFile ")})),
        "e": ("an embedded font with codes of its own", pdf(ok + b"BT /F2 9 Tf (" + bytes(x + 1 for x in n) + b") Tj ET", {7: two, 9: latin.replace(b">>", b" /FontDescriptor 10 0 R>>"), 10: b"<<>>"})),
        "f": ("a map to no letter at all", pdf(ok + b"BT /F2 9 Tf <0001> Tj ET", {7: two, 9: mapped, 6: _packed(b"1 beginbfchar <0001> <FFFD> endbfchar")})),
        "g": ("a code moved along its line", pdf(b"BT /F1 9 Tf (Board) Tj 90 0 Td (" + c + b") Tj ET")),
        "h": ("a code beside a word, letter by letter", pdf(b"BT /F1 9 Tf " + b" ".join(b"(%c) Tj 6 0 Td" % ch for ch in b"Board") + b" 40 0 Td " +
                                                            b" ".join(b"(%c) Tj 6 0 Td" % ch for ch in c) + b" ET")),
        "i": ("turned text", pdf(climbing(b"0 1 -1 0", 6, 2))),
        "j": ("letters one below another", pdf(climbing(b"1 0 0 1", -9, 1))),
        "k": ("replacement text", pdf(b"/Span <</ActualText (" + n + b")>> BDC " + ok + b"EMC")),
        "l": ("a glyph its font's map leaves out", pdf(ok + b"BT /F2 9 Tf <0002> Tj ET", {7: two, 9: mapped, 6: _packed(b"1 beginbfchar <0001> <0041> endbfchar")})),
        "m": ("a stream nothing points to", pdf(ok, {6: _packed(show)})),
        "n": ("something after the end", pdf(ok, tail=b"% " + n + b"\n")),
        "o": ("an object saved twice", pdf(ok).replace(b"trailer", b"5 0 obj\n" + latin + b"\nendobj\ntrailer")),
        "p": ("a word where no word belongs", pdf(ok).replace(b"/Count 1>>", b"/Count 1>> stream ")),
        "q": ("a drawing command nobody knows", pdf(ok + b"/F1 9 Zz")),
        "r": ("a name in the objects", pdf(ok, {6: b"<</Dest /" + n.replace(b"-", b"#2D") + b">>"})),
    }
