"""Every frame is begun before it is drawn, and nothing draws past the canvas unseen (REG-DRAW-21, D4).

On the 2.1 the canvas IS one of the panel's two buffers: board::Present shows the buffer just drawn, and board::BeginFrame, before the next
frame, waits until the panel has moved on and points the canvas at the other one. So three things must hold in the source, on every board,
because the same functions draw on all of them:

  F1  Every function that calls board::Present calls board::BeginFrame first, before it paints. Without it the 2.1 draws into the buffer
      that is being shown.
  F2  Every composed screen begins by filling the canvas, because the canvas then holds the frame before last. The radar's own loop clears
      or copies a whole background first (DrawWeatherUnder, else fillScreen).
  F3  Every draw that goes to the panel and not to the canvas is NAMED below with the reason it is safe. On the 2.1 such a draw lands in the
      hidden buffer, so a screen drawn that way could be missing. Found by search, in three spellings: `tft.fill...(`, a paint handed the
      panel (`paint(tft)`), and the panel under another name (`auto& g = tft`), which a search for "tft." cannot see.
  F4  The canvas that is a panel buffer and the push task (BLIPSCOPE_PUSH_TASK) are two ways of owning the buffers: main.cpp refuses both.
  F5  The screenshot page (/diag/fb) runs on another task, and on the 2.1 the next frame begins as soon as one is shown. So there it copies
      the glass with board::CopyGlass, BeginFrame moves the canvas only while it holds the same lock, and the copy is refused if something
      was drawn straight on the panel before or during it. That mark is read by two tasks, so its order is asked for too: the range before
      the kept mark, and a fence between the copy and the second look.
  F6  Every colour bit reaches the panel pin it always had. The canvas holds RGB565 with its two bytes swapped, so bit i of a colour sits at
      bit i ^ 8 of the word the panel's bus reads, and data line i must drive the pin that line i ^ 8 drove before (OLD_PINS). Both steps
      only move bits, so the 16 lines prove it for all 65,536 colours. One wrong line can look like a mere shade: magenta without its top
      red bit is violet.

Read: src/ and include/, without the probes, the benches and the hardware tests (NOT_PRODUCT). Comments are removed first.

    python scripts/check_canvas_frames.py [--root DIR]              exit 0 all pass, 1 a row failed, 2 cannot read
    python scripts/check_canvas_frames.py --plants DIR              the controls, each in a copy: each must turn its own row red
"""
import argparse
import os
import re
import shutil
import sys

NOT_PRODUCT = re.compile(r"^src/(probe/|hwtest_main|gametest_main|animtest_main|weatherscope/bench/)")
# The whole background a function starts with, when it is not a fillScreen of its own.
LOOP = ("src/main.cpp", "loop")
# F3: (file, the line with its spaces collapsed) -> why it needs neither BeginFrame nor Present.
DIRECT = {
    ("src/main.cpp", "tft.pushImageDMA(0, 0, SCREEN_SIZE, SCREEN_SIZE, (const lgfx::swap565_t*)p);"):
        "the push task's own push (BLIPSCOPE_PUSH_TASK), which F4 keeps off the 2.1",
    ("src/main.cpp", "tft.fillScreen(lgfx::color888((colors[c] >> 16) & 0xFF, (colors[c] >> 8) & 0xFF, colors[c] & 0xFF));"):
        "a bring-up build's colour test (BLIPSCOPE_BRINGUP_DIAG, in no shipped env); it shows each fill itself with DisplayFlush",
    ("include/JoinDiagScreen.h", "tft.drawString(t, SCREEN_SIZE / 2, y);"): "the join diagnostic build (BLIPSCOPE_JOIN_DIAG), the 1.28 only",
    ("include/JoinDiagScreen.h", "tft.fillScreen(lgfx::color888(0, 0, 0));"): "the join diagnostic build (BLIPSCOPE_JOIN_DIAG), the 1.28 only",
    ("include/BootScreen.h", "paint(tft);"): "only where there is no canvas at all: it failed to allocate, or the board draws in bands",
    ("include/SplashScreen.h", "paint(tft);"): "only where there is no canvas at all: it failed to allocate, or the board draws in bands",
    ("src/OtaUpdater.cpp", "auto& g = tft;"): "the update bar on panels written over a bus, which show a draw as it is made; the 2.1 composes it",
}
# F6: the 2.1's colour pins, data line 0 to 15, as main drove them before REG-DRAW-21 (a028d5ceea1e): the list the glass was right with.
OLD_PINS = [5, 45, 48, 47, 21, 14, 13, 12, 11, 10, 9, 46, 3, 8, 18, 17]
DRAW = re.compile(r"\btft\.(?:fill|draw|print|push|clear|write(?:Pixel|Fill)|setCursor)\w*\(")
ALIAS = re.compile(r"(?:auto|LGFX)\s*&\s*\w+\s*=\s*tft\s*;")
PAINT = re.compile(r"\bpaint\(\s*tft\s*\)")


class Unreadable(Exception):
    pass


def strip(code):
    """C++ without its comments, line for line; string and character literals are kept whole."""
    out, i, n = [], 0, len(code)
    while i < n:
        if code.startswith("//", i):
            j = code.find("\n", i)
            i = n if j < 0 else j
        elif code.startswith("/*", i):
            j = code.find("*/", i + 2)
            if j < 0:
                raise Unreadable("a comment that never ends")
            out.append("\n" * code.count("\n", i, j))
            i = j + 2
        elif code[i] in "\"'":
            q, j = code[i], i + 1
            while j < n and code[j] != q and code[j] != "\n":
                j += 2 if code[j] == "\\" else 1
            out.append(code[i:j + 1])
            i = j + 1
        else:
            out.append(code[i])
            i += 1
    return "".join(out)


def product_files(root):
    for top in ("src", "include"):
        for d, dirs, names in os.walk(os.path.join(root, top)):
            dirs.sort()
            for f in sorted(names):
                rel = os.path.relpath(os.path.join(d, f), root).replace(os.sep, "/")
                if f.endswith((".h", ".hpp", ".cpp")) and not NOT_PRODUCT.match(rel):
                    raw = open(os.path.join(root, rel), "rb").read().decode("utf-8", "replace").replace("\r\n", "\n")
                    if "tft" in raw or "board::" in raw:
                        yield rel, strip(raw)


def function_around(code, at):
    """(name, start, end) of the function whose body holds `at`: from the last line at column 0 that opens one, to its `}` at column 0."""
    heads = [m for m in re.finditer(r"^(?=[A-Za-z])[\w:<>&*\[\] ]*?\b(\w+)\s*\([^;{}]*\)\s*(?:const\s*)?\n?\{", code, re.M) if m.start() < at]
    if not heads:
        raise Unreadable("no function around a call")
    h = heads[-1]
    end = code.find("\n}", h.start())
    if end < at:
        raise Unreadable(f"the function after {h.group(1)} could not be found")
    return h.group(1), h.start(), end


def colour_lines(root):
    """What is wrong with the 2.1's colour lines, read from the three files that make them: the board's header, LGFX.h and the driver."""
    def code(rel):
        return strip(open(os.path.join(root, *rel.split("/")), "rb").read().decode("utf-8").replace("\r\n", "\n"))
    wrong = []
    pins = {int(n): int(v) for n, v in re.findall(r"#define\s+BLIPSCOPE_RGB_PIN_D(\d+)\s+(\d+)", code("include/variants/s3_21.h"))}
    given = sorted((int(n), int(m)) for n, m in re.findall(r"cfg\.pin_data\[(\d+)\]\s*=\s*BLIPSCOPE_RGB_PIN_D(\d+)\s*;", code("include/LGFX.h")))
    driver = code("src/board/Panel_ST7701_esplcd.cpp")
    loops = re.findall(r"for \(int i = 0; i < 16; \+\+i\) cfg\.data_gpio_nums\[i\] = _ecfg\.pin_data\[i(?: \^ (\d+))?\];", driver)
    if sorted(pins) != list(range(16)) or [n for n, _ in given] != list(range(16)) or len(loops) != 1 or driver.count("data_gpio_nums") != 1:
        raise Unreadable("the 2.1's colour lines: the header's 16 pins, LGFX.h's 16 entries, or the driver's one loop over them")
    cross = int(loops[0] or 0)
    if cross > 15:
        raise Unreadable("the 2.1's colour lines: the driver's loop reads past its 16 pins")
    for i in range(16):
        pin = pins[given[i ^ cross][1]]
        if pin != OLD_PINS[i ^ 8]:
            wrong.append(f"data line {i} drives pin {pin}; it carries colour bit {i ^ 8}, which was on pin {OLD_PINS[i ^ 8]}")
    for depth in ("_write_depth", "_read_depth"):
        if re.findall(depth + r"\s*=\s*lgfx::color_depth_t::(\w+)\s*;", driver) != ["rgb565_2Byte"]:
            wrong.append(f"src/board/Panel_ST7701_esplcd.cpp: {depth} is not the byte-swapped RGB565 that the crossed lines undo")
    return wrong


def rows(root):
    bad = {"F1": [], "F2": [], "F3": [], "F4": [], "F5": [], "F6": colour_lines(root)}
    seen = {"present": 0, "direct": set()}
    files = dict(product_files(root))
    if "src/main.cpp" not in files or "include/Board.h" not in files:
        raise Unreadable("src/main.cpp or include/Board.h")
    for rel, code in files.items():
        if rel.startswith("src/board/") or rel == "include/Board.h":
            continue   # where Present and BeginFrame are defined
        for m in re.finditer(r"board::Present\s*\(", code):
            seen["present"] += 1
            name, a, b = function_around(code, m.start())
            body, at = code[a:b], m.start() - a
            begin = body.rfind("board::BeginFrame(", 0, at)
            first = min((x.start() for x in re.finditer(r"\bpaint\(\s*fb\s*\)|\.fillScreen\(|DrawWeatherUnder\(", body) if x.start() > max(begin, 0)), default=-1)
            earlier = [x.start() for x in re.finditer(r"\bpaint\(\s*fb\s*\)|DrawWeatherUnder\(", body[:max(begin, 0)])]
            if begin < 0 or earlier:
                bad["F1"].append(f"{rel}: {name}() shows a frame that board::BeginFrame did not begin before it painted")
            if (rel, name) == LOOP:
                if "DrawWeatherUnder(canvas)" not in body or "canvas.fillScreen(" not in body:
                    bad["F2"].append(f"{rel}: {name}() does not start from a whole background")
            elif name == "ComposeFullScreen":   # its callers paint: each one's first canvas call is a fill
                for c in re.finditer(r"ComposeFullScreen\(\s*tft\s*,\s*fb\s*,", code):
                    cname, ca, cb = function_around(code, c.start())
                    if not re.search(r"\bg\.fillScreen\(", code[ca:cb]):
                        bad["F2"].append(f"{rel}: {cname}() composes a screen without filling it first")
            else:
                g = re.search(r"\bg\.(\w+)\(", body)
                if not g or g.group(1) != "fillScreen":
                    bad["F2"].append(f"{rel}: {name}() does not begin its picture by filling it ({g.group(1) if g else 'nothing drawn'})")
        for line in code.split("\n"):
            if DRAW.search(line) or ALIAS.search(line) or PAINT.search(line):
                key = (rel, " ".join(line.split()).split("{")[-1].strip() if PAINT.search(line) else " ".join(line.split()))
                seen["direct"].add(key)
                if key not in DIRECT:
                    bad["F3"].append(f"{rel}: draws past the canvas and is not named here: {key[1]}")
    for key in DIRECT:
        if key not in seen["direct"]:
            bad["F3"].append(f"named here and no longer in the source: {key[0]}: {key[1]}")
    ota = files.get("src/OtaUpdater.cpp", "")
    if ota:
        g = [m.group(1) for m in re.finditer(r"#if ([^\n]*)\n\s*auto& g = fb;", ota)]
        if len(g) != 1 or "BLIPSCOPE_VARIANT_S3_21" not in g[0]:
            bad["F3"].append("src/OtaUpdater.cpp: the update bar is not composed in the canvas on the 2.1")
    if not seen["present"]:
        raise Unreadable("board::Present is called nowhere")
    if not re.search(r"#if defined\(BLIPSCOPE_PUSH_TASK\) && defined\(BLIPSCOPE_VARIANT_S3_21\)\s*\n\s*#error", files["src/main.cpp"]):
        bad["F4"].append("src/main.cpp does not refuse the push task on the 2.1")
    page = files.get("src/ConfigurationWebServer.cpp", "")
    if not re.search(r"#elif defined\(BLIPSCOPE_VARIANT_S3_21\)(?:(?!#e)[\s\S])*?board::CopyGlass\(", page):
        bad["F5"].append("src/ConfigurationWebServer.cpp: the 2.1's screenshot does not come from board::CopyGlass")
    panel = files.get("src/board/board_s3_touch21.cpp", "")
    for name, inside in (("BeginFrame", r"canvas\.setBuffer\("), ("CopyGlass", r"DirectDrawn\(\)[\s\S]*memcpy\([\s\S]*atomic_thread_fence\([\s\S]*DirectDrawn\(\)")):
        m = re.search(r"board::" + name + r"\([^)]*\)\s*\{([\s\S]*?)\n\}", panel)
        if not m or not re.search(r"xSemaphoreTake\(s_swing[\s\S]*" + inside + r"[\s\S]*xSemaphoreGive\(s_swing", m.group(1)):
            bad["F5"].append(f"src/board/board_s3_touch21.cpp: {name} does not hold the lock around its work")
    try:
        head = strip(open(os.path.join(root, "include", "Panel_ST7701_esplcd.hpp"), encoding="utf-8").read().replace("\r\n", "\n"))
    except OSError:
        head = ""
    if not re.search(r"DirectDrawn\(\) const\s*\{[^}]*_range_mod\.empty\(\)[^}]*atomic_thread_fence\([^}]*_direct\.load\(", head):
        bad["F5"].append("include/Panel_ST7701_esplcd.hpp: DirectDrawn() does not read the range before the kept mark")
    return bad, seen


PLANTS = [
    ("a frame not begun", "include/SplashScreen.h", "            board::BeginFrame(tft, fb);\n", "", "F1"),
    ("the loop's frame not begun", "src/main.cpp", "    if (firstPass) board::BeginFrame(tft, backbuffer);", "    if (false) {}", "F1"),
    ("a screen that keeps the last picture", "include/SplashScreen.h", "        g.fillScreen(lgfx::color888(0, 0, 0));\n", "", "F2"),
    ("a direct draw", "src/OtaUpdater.cpp", "void drawStatus(LGFX& tft, LGFX_Sprite& fb, const String& msg)\n{\n",
     "void drawStatus(LGFX& tft, LGFX_Sprite& fb, const String& msg)\n{\n    tft.fillRect(0, 0, 4, 4, 0);\n", "F3"),
    ("a direct draw under another name", "src/OtaUpdater.cpp", "void drawStatus(LGFX& tft, LGFX_Sprite& fb, const String& msg)\n{\n",
     "void drawStatus(LGFX& tft, LGFX_Sprite& fb, const String& msg)\n{\n    auto& screen = tft;\n", "F3"),
    ("the update bar direct on the 2.1 again", "src/OtaUpdater.cpp", " || defined(BLIPSCOPE_VARIANT_S3_21)\n    auto& g = fb;", "\n    auto& g = fb;", "F3"),
    ("both ways of owning the buffers", "src/main.cpp", "#if defined(BLIPSCOPE_PUSH_TASK) && defined(BLIPSCOPE_VARIANT_S3_21)", "#if 0", "F4"),
    ("the screenshot copied the old way on the 2.1", "src/ConfigurationWebServer.cpp", "finished = board::CopyGlass(snap, total, kWaitBoundUs / 1000);", "finished = true;", "F5"),
    ("the canvas moved without the lock", "src/board/board_s3_touch21.cpp", "    const bool held = s_swing != nullptr && xSemaphoreTake(s_swing, pdMS_TO_TICKS(SWING_MS)) == pdTRUE;\n", "    const bool held = true;\n", "F5"),
    ("a copy that does not look for direct draws after it", "src/board/board_s3_touch21.cpp", "        whole = !s_glass->DirectDrawn();\n", "", "F5"),
    ("no fence after the copy", "src/board/board_s3_touch21.cpp", "        std::atomic_thread_fence(std::memory_order_seq_cst);   // a pixel copied after a mark: the look below must see the mark\n", "", "F5"),
    ("the kept mark read before the range", "include/Panel_ST7701_esplcd.hpp", "    const bool now = !_range_mod.empty();\n    std::atomic_thread_fence(std::memory_order_seq_cst);\n    return now || _direct.load(std::memory_order_relaxed);\n",
     "    return _direct.load(std::memory_order_relaxed) || !_range_mod.empty();\n", "F5"),
    ("the data lines not crossed", "src/board/Panel_ST7701_esplcd.cpp", "_ecfg.pin_data[i ^ 8];", "_ecfg.pin_data[i];", "F6"),
    ("one pair of lines swapped in LGFX.h", "include/LGFX.h",
     "cfg.pin_data[0]  = BLIPSCOPE_RGB_PIN_D0;\n            cfg.pin_data[1]  = BLIPSCOPE_RGB_PIN_D1;",
     "cfg.pin_data[0]  = BLIPSCOPE_RGB_PIN_D1;\n            cfg.pin_data[1]  = BLIPSCOPE_RGB_PIN_D0;", "F6"),
    ("red's top bit and the next one on each other's pins", "include/variants/s3_21.h",
     "#define BLIPSCOPE_RGB_PIN_D14     18\n#define BLIPSCOPE_RGB_PIN_D15     17",
     "#define BLIPSCOPE_RGB_PIN_D14     17\n#define BLIPSCOPE_RGB_PIN_D15     18", "F6"),
    ("the canvas's bytes no longer swapped", "src/board/Panel_ST7701_esplcd.cpp",
     "_write_depth = lgfx::color_depth_t::rgb565_2Byte;", "_write_depth = lgfx::color_depth_t::rgb565_nonswapped;", "F6"),
]


def show(bad, seen):
    for k in sorted(bad):
        print(f"{k} {'PASS' if not bad[k] else 'FAIL'}" + "".join("\n    " + w for w in bad[k]))
    print(f"frames shown: {seen['present']} places; draws past the canvas: {len(seen['direct'])}, each named")
    return not any(bad.values())


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--root", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
    ap.add_argument("--plants", metavar="DIR", help="run the plants on copies under DIR, which must not exist")
    a = ap.parse_args()
    try:
        ok = show(*rows(a.root))
    except (Unreadable, OSError) as e:
        print("CANNOT READ:", e)
        return 2
    print("CANVAS FRAMES", "PASS" if ok else "FAIL")
    if not a.plants or not ok:
        return 0 if ok else 1
    if os.path.exists(a.plants):
        print("SETUP: the plants' folder exists; give a new one")
        return 2
    good = 0
    for i, (name, rel, old, new, row) in enumerate(PLANTS):
        dst = os.path.join(a.plants, str(i))
        for top in ("src", "include"):
            shutil.copytree(os.path.join(a.root, top), os.path.join(dst, top))
        p = os.path.join(dst, rel)
        s = open(p, "rb").read().decode("utf-8").replace("\r\n", "\n")
        if s.count(old) != 1:
            print(f"PLANT {name}: NOT APPLIED (its line is there {s.count(old)} times)")
            continue
        open(p, "wb").write(s.replace(old, new).encode("utf-8"))
        red = [k for k, v in rows(dst)[0].items() if v]
        hit = red == [row]
        good += hit
        print(f"PLANT {name}: red {red}, expected [{row!r}] -> {'PASS' if hit else 'FAIL'}")
        shutil.rmtree(dst)
    print(f"PLANTS {good} of {len(PLANTS)}")
    return 0 if good == len(PLANTS) else 1


if __name__ == "__main__":
    sys.exit(main())
