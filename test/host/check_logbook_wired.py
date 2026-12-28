"""What test_logbook.cpp cannot see, as text: the two places outside src/Logbook.cpp that must know a part of the book is missing, and
that the book asks for PSRAM.

  K1  the leaderboard is not sent while part of the book could not be read: it would be sent as a book that shrank
  K2  the Collection page says that a part is missing, and asks again on the next open
  K3  no store is a std::map<String, ..>: each of its entries was a small block of fast memory

    python -I check_logbook_wired.py <repo-root>     exit 0 all hold, 1 one does not, 2 cannot read the tree
"""
import os
import re
import sys

ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
        return f.read()


def code(text):
    """Without comments, so a remark cannot stand in for the code."""
    return re.sub(r"//[^\n]*", "", re.sub(r"/\*.*?\*/", "", text, flags=re.S))


try:
    manager, page, header = read("src/AircraftManager.cpp"), read("src/ConfigurationWebServer.cpp"), code(read("src/Logbook.h"))
except OSError as e:
    print(f"cannot read the tree: {e}")
    sys.exit(2)

m = re.search(r"\nbool AircraftManager::QueueLeaderboardSubmit\(\)\n\{\n(.*?)\n\}\n", manager, re.S)
if m is None:
    print("QueueLeaderboardSubmit() was not found")
    sys.exit(2)
k1 = re.match(r"\s*if \([^\n]*!logbook\.WholeInMemory\(\)\)\s*return false;", code(m.group(1))) is not None
k2 = re.search(r"if \(d\.partial\) \{\s*colLoaded = false;\s*h = '[^']*could not be read[^']*' \+ h;", page) is not None
k3 = "std::map<String" not in header and len(re.findall(r"^\s*Shelf<\w+> \w+;", header, re.M)) == 4

print(f"K1 the leaderboard waits for the whole book: {k1}")
print(f"K2 the Collection page says a part is missing: {k2}")
print(f"K3 the four stores are in PSRAM: {k3}")
sys.exit(0 if k1 and k2 and k3 else 1)
