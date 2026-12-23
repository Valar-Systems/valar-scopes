"""The text in a PDF, for the checkers (scripts/check_macs.py, scripts/check_binary_strings.py). Standard library only.

    pdf_text.lines(raw) -> [str], or Unread when some of the text cannot be read. It never returns less text quietly.

IT READS MORE THAN A VIEWER SHOWS, on purpose. It does not walk the pages: every stream that draws text is read, one left
over from an earlier save included, and where a font name means several fonts, once with each. Then every string in the
file's objects: the title, links, notes, bookmarks, form fields.

UNREAD, so a person has to look: an encrypted file, a stream packed in a way this does not know, a font with no map from
its glyphs to letters, a file with no text at all (a scan, say).

NOT SEEN: words inside a picture, and letters drawn as shapes.
"""
import re
import zlib


class Unread(Exception):
    """Some of this PDF's text cannot be read; the message says which part, never its content."""


WS = b"\x00\t\n\x0c\r "
OBJ = re.compile(rb"(?<![0-9])(\d+)\s+\d+\s+obj\b")
REF = re.compile(rb"(\d+)\s+\d+\s+R\b")
ESC = {b"n": b"\n", b"r": b"\r", b"t": b"\t", b"b": b"\b", b"f": b"\f"}
TOKEN = re.compile(rb"%[^\r\n]*|/[^\x00\t\n\x0c\r ()<>\[\]{}/%]*|<<|>>|<[0-9A-Fa-f\x00\t\n\x0c\r ]*>|[\[\]{}]|\(|[^\x00\t\n\x0c\r ()<>\[\]{}/%]+")
SHOW = (b"Tj", b"TJ", b"'", b'"')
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


def _hex(t):
    h = re.sub(rb"[^0-9A-Fa-f]", b"", t)
    return bytes.fromhex((h + b"0" * (len(h) % 2)).decode("ascii"))


def _tokens(d):
    """(kind, value): "str" for a string's bytes, "op" for everything else."""
    i = 0
    while True:
        m = TOKEN.search(d, i)
        if not m:
            return
        t, i = m.group(), m.end()
        if t == b"(":
            s, i = _literal(d, m.start())
            yield "str", s
        elif t[:1] == b"<" and t != b"<<":
            yield "str", _hex(t)
        elif t == b"ID":                        # an inline image's bytes, up to its EI
            e = re.compile(rb"[\x00\t\n\x0c\r ]EI(?![^\x00\t\n\x0c\r ])").search(d, i)
            if not e:
                raise Unread("an inline picture that never ends")
            i = e.end()
        elif t[:1] != b"%":
            yield "op", t


def _utf16(b):
    return b.decode("utf-16-be", "replace")


def _plain(b):
    if b[:2] in (b"\xfe\xff", b"\xff\xfe"):
        return b.decode("utf-16", "replace")
    if b[:3] == b"\xef\xbb\xbf":
        return b[3:].decode("utf-8", "replace")
    return b.decode("cp1252", "replace")


def _objects(raw):
    """[(number, dictionary bytes, stream bytes or None)], every version of every object, those in object streams too."""
    out, i, used = [], 0, 0
    while True:
        m = OBJ.search(raw, i)
        if not m:
            break
        s = re.compile(rb"\bstream\r?\n|\bendobj\b").search(raw, m.end())
        if not s:
            out.append((int(m.group(1)), raw[m.end():], None))
            break
        head = raw[m.end():s.start()]
        if s.group() == b"endobj":
            out.append((int(m.group(1)), head, None))
            i = s.end()
            continue
        e = raw.find(b"endstream", s.end())
        e = len(raw) if e < 0 else e
        out.append((int(m.group(1)), head, raw[s.end():e]))
        i = e
    more = []
    for _, head, data in out:
        if data is not None and re.search(rb"/Type\s*/ObjStm\b", head):
            d = _inflate(head, data)
            used += len(d)
            first = re.search(rb"/First\s+(\d+)", head)
            if not first or used > CAP:
                raise Unread("an object stream")
            f = int(first.group(1))
            pairs = [int(x) for x in d[:f].split()]
            starts = pairs[1::2] + [len(d) - f]
            more += [(n, d[f + a:f + b], None) for n, a, b in zip(pairs[0::2], starts, starts[1:])]
    return out + more


def _inflate(head, data):
    flt = re.findall(rb"/(\w+)", (re.search(rb"/Filter\s*(\[[^\]]*\]|/\w+)", head) or [b"", b""])[1])
    if not flt:
        return data
    if flt != [b"FlateDecode"] or re.search(rb"/Predictor\s+(?!1\b)\d", head):
        raise Unread("a stream packed another way")
    try:
        z = zlib.decompressobj()
        d = z.decompress(data, CAP)
    except zlib.error:
        raise Unread("a damaged stream")
    if z.unconsumed_tail or not z.eof:
        raise Unread("a cut or oversized stream")
    return d


def _cmap(d):
    """(bytes per code, {code: text}) from a ToUnicode map."""
    out, width = {}, 0
    toks = list(_tokens(d))
    i = 0
    while i < len(toks):
        if toks[i] == ("op", b"beginbfchar"):
            i += 1
            while i + 1 < len(toks) and toks[i][0] == "str" and toks[i + 1][0] == "str":
                out[toks[i][1]] = _utf16(toks[i + 1][1])
                i += 2
        elif toks[i] == ("op", b"beginbfrange"):
            i += 1
            while i + 2 < len(toks) and toks[i][0] == "str":
                lo, hi = toks[i][1], toks[i + 1][1]
                a, b, n = int.from_bytes(lo, "big"), int.from_bytes(hi, "big"), len(lo)
                if b - a > 0xFFFF:
                    raise Unread("a glyph map")
                if toks[i + 2] == ("op", b"["):
                    i += 3
                    for c in range(a, b + 1):
                        if i < len(toks) and toks[i][0] == "str":
                            out[c.to_bytes(n, "big")] = _utf16(toks[i][1])
                            i += 1
                    i += 1
                else:
                    to = toks[i + 2][1]
                    for c in range(a, b + 1):
                        end = int.from_bytes(to[-2:], "big") + c - a
                        out[c.to_bytes(n, "big")] = _utf16(to[:-2] + (end & 0xFFFF).to_bytes(2, "big"))
                    i += 3
        else:
            i += 1
    widths = {len(k) for k in out}
    if len(widths) != 1:
        raise Unread("a glyph map")
    width = widths.pop()
    return width, out


def _font(head, streams):
    """A font's reader, bytes -> text; None when nothing maps its glyphs to letters."""
    m = re.search(rb"/ToUnicode\s+(\d+)\s+\d+\s+R", head)
    if m:
        maps = [_cmap(_inflate(h, d)) for h, d in streams.get(int(m.group(1)), [])]
        if not maps:
            return None
        width, table = maps[-1]

        def read(b):
            out = []
            for i in range(0, len(b), width):
                if b[i:i + width] not in table:
                    raise Unread("a glyph its font's map leaves out")
                out.append(table[b[i:i + width]])
            return "".join(out)
        return read
    if re.search(rb"/Subtype\s*/(Type0|Type3)\b", head) or re.search(rb"/Encoding\s*(<<|\d)", head):
        return None
    return lambda b: b.decode("cp1252", "replace")


def _balanced(d, i):
    """The << ... >> that starts at i."""
    depth = 0
    for m in re.compile(rb"<<|>>").finditer(d, i):
        depth += 1 if m.group() == b"<<" else -1
        if depth == 0:
            return d[i:m.end()]
    return d[i:]


def _fonts(objs):
    """{resource name: [reader, ..]}: every font any resource list gives that name."""
    heads, streams, names = {}, {}, {}
    for n, head, data in objs:
        heads.setdefault(n, []).append(head)
        if data is not None:
            streams.setdefault(n, []).append((head, data))
    for _, head, _ in objs:
        for m in re.finditer(rb"/Font\s*(<<|(\d+)\s+\d+\s+R\b)", head):
            lists = [_balanced(head, m.start(1))] if m.group(1) == b"<<" else heads.get(int(m.group(2)), [])
            for d in lists:
                for name, num in re.findall(rb"(/[^\x00\t\n\x0c\r ()<>\[\]{}/%]+)\s+(\d+)\s+\d+\s+R\b", d):
                    names.setdefault(name, set()).add(int(num))
    return {name: [_font(h, streams) for n in sorted(nums) for h in heads.get(n, [])] for name, nums in names.items()}


def _content(d, fonts, pick):
    """The lines one content stream draws: a new line wherever the pen leaves the line it is on."""
    out, cur, args, font, y = [], [], [], None, None

    def end():
        if cur:
            out.append("".join(cur))
            cur.clear()

    def num(k):
        try:
            return float(args[k][1])
        except (IndexError, ValueError):
            return 1.0
    for kind, t in _tokens(d):
        if kind == "str" or t[:1] == b"/" or re.fullmatch(rb"[-+.\d]+|\[|\]", t):
            args.append((kind, t))
            continue
        if t == b"Tf":
            name = next((a for k, a in args if k == "op" and a[:1] == b"/"), b"")
            readers = fonts.get(name) or [None]
            font = readers[min(pick, len(readers) - 1)]
        elif t in SHOW:
            if t in (b"'", b'"'):
                end()
            if any(k == "str" for k, _ in args) and font is None:
                raise Unread("a font with no map to letters")
            for k, a in args:
                if k == "str":
                    cur.append(font(a))
                elif t == b"TJ" and re.fullmatch(rb"-\d{3,}(\.\d*)?", a) and float(a) < -200:
                    cur.append(" ")             # a wide gap inside one run of text is a space
        elif t in (b"BT", b"ET", b"T*") or (t in (b"Td", b"TD") and num(-1) != 0):
            end()
        elif t == b"Tm":
            if num(-1) != y:
                end()
            y = num(-1)
        args.clear()
    end()
    return out


def lines(raw):
    """Every line of text in the PDF, then every string in its objects."""
    try:
        return _lines(raw)
    except (LookupError, ValueError, zlib.error):
        raise Unread("something malformed") from None     # Python's own message could quote the file


def _lines(raw):
    if re.search(rb"/Encrypt\b", raw):
        raise Unread("an encrypted file")
    objs = _objects(raw)
    fonts = _fonts(objs)
    out, used = [], 0
    for _, head, data in objs:
        if data is None or re.search(rb"/Subtype\s*/Image\b|/Type\s*/(XRef|ObjStm)\b|/Length1\b|/FontFile", head):
            continue
        d = _inflate(head, data)
        used += len(d)
        if used > CAP:
            raise Unread("too much of it")
        if re.search(rb"/Type\s*/Metadata\b", head):
            out += re.split(r"[\r\n]+", d.decode("utf-8", "replace"))
        elif re.search(rb"\bBT\b", d) and re.search(rb"\bTf\b", d):
            for pick in range(max([len(fonts.get(n, [])) for n in set(re.findall(rb"(/\S+)\s+[-+.\d]+\s+Tf\b", d))] or [1]) or 1):
                out += _content(d, fonts, pick)
    if not any(s.strip() for s in out):
        raise Unread("no text")
    for _, head, _ in objs:
        out += [_plain(v) for k, v in _tokens(head) if k == "str"]
    return [s for line in out for s in re.split(r"[\r\n]+", line)]


def is_pdf(rel, raw):
    return rel.lower().endswith(".pdf") or raw[:5] == b"%PDF-"


# ------------------------------------------------------------------------------------------- for the selftests

def made_up(text, shape="glyphs", extra=b""):
    """A small PDF that draws `text`, one line per entry, for a checker's selftest.

    glyphs     as a browser prints one: glyph numbers in hex, a compressed page, a compressed map to letters
    letters    the text itself in (strings), a few letters at a time; the fonts' dictionary packed in an object stream
    unmapped   as glyphs, with no map to letters
    encrypted  as glyphs, marked as encrypted
    empty      a page that draws no text
    """
    def stream(d, more=b""):
        z = zlib.compress(d)
        return b"<<%s/Filter /FlateDecode /Length %d>>stream\n%s\nendstream" % (more, len(z), z)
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
    objs = [b"<</Type /Catalog /Pages 2 0 R>>", b"<</Type /Pages /Kids [3 0 R] /Count 1>>",
            b"<</Type /Page /Parent 2 0 R /Contents 4 0 R /Resources <</Font 7 0 R>>>>",
            stream(b"0 0 10 10 re f" if shape == "empty" else page), font,
            stream(b"1 beginbfchar\n" + chars + b"\nendbfchar")]
    fonts = b"<</F1 5 0 R>>"
    objs.append(fonts if shape != "letters" else b"<<>>")
    if shape == "letters":
        objs.append(stream(b"7 0 " + fonts, b"/Type /ObjStm /N 1 /First 4 "))
    body = b"".join(b"%d 0 obj\n%s\nendobj\n" % (i + 1, o) for i, o in enumerate(objs))
    return b"%PDF-1.4\n%\xd3\xeb\xe9\xe1\n" + body + extra + b"trailer <</Root 1 0 R" + (b" /Encrypt 9 0 R" if shape == "encrypted" else b"") + b">>\n%%EOF\n"
