#!/usr/bin/env python3
"""The bench-board guard (REG-PROVISION-GUARD): a provisioning script refuses a missing
port and every bench board, before any esptool call and before the Worker mints a key.

No board, no network, no real registry, no real token: everything is planted. The
registry holds made-up serials only (0000000000A1, ...), and the port list is a stub.
Each test is named after its registry row (P1 ... P15).

    python3 scripts/test_provision_guard.py
"""
import contextlib
import importlib.util
import io
import json
import os
import re
import sys
import tempfile
import unittest
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, HERE / file)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


po = load("provision_one", "provision_one.py")
batch = load("provision_batch", "provision-batch.py")
pdm = load("provision_device_cli", "provision-device.py")      # provision-device.py's own main()
PDS = (po.pd, batch.pd, batch.po.pd, pdm)                        # every loaded copy of the guard

FAKE = [sys.executable, str(HERE / "fake_esptool.py")]
SALT = "test-salt"
NVS_OFF, NVS_SIZE = "0x9000", 0x15000
TOKEN = "test-provision-token-not-a-real-one"
BENCH = "0200000000A1"                 # a made-up bench serial (locally administered), in the planted registry
BENCH_COLON = "02:00:00:00:00:A1"
BENCH_DASH = "02-00-00-00-00-a1"
OTHER = "02000000FF01"                 # a made-up non-bench serial
OTHER_MAC = "02:00:00:00:ff:01"
GOLDEN = HERE.parent / "test" / "fixtures" / "provision_one_flasher_argv.golden.txt"
# The flasher's call (valar-flasher main 2b2ff04a109a, valar_flasher.py:1242-1248), with the
# TRACKED example's provisioner.args: the owner's own args are in his untracked file.
FLASHER_ARGS = ["--env", "blipscope-s3-128", "--verify-url", "https://scopes.valarsystems.com"]


def fake_mint(mac):
    dev = po.pd.device_id(mac, SALT)
    return dev, (dev * 4)[:64]


def fake_nvs(key, cloud_url, workdir, size):
    p = Path(workdir) / "nvs.bin"
    body = b"NVS" + key.encode()
    p.write_bytes(body + b"\xff" * (size - len(body)))
    return p


def mask(text):
    """The esptool log's timestamped path differs run to run; the device id is checked on its own
    (P1), so no derived id sits in the golden file (the repo's device-id hook refuses one)."""
    text = re.sub(r"(?m)^esptool log: .*$", "esptool log: <path>", text)
    return re.sub(r"(?m)^RESULT OK [0-9a-f]{16}$", "RESULT OK <device-id>", text)


class Guard(unittest.TestCase):
    def setUp(self):
        self.td = tempfile.TemporaryDirectory()
        self.dir = Path(self.td.name)
        self.reg = self.dir / "boards"
        self.plant_registry(f"# EXAMPLE -- not real boards\nplanted-bench={BENCH}\n")
        os.environ["BLIPSCOPE_BOARDS_FILE"] = str(self.reg)
        os.environ["FAKE_ESPTOOL_DIR"] = str(self.dir)
        for k in ("FAKE_FAIL", "FAKE_DROP_WRITES", "FAKE_NO_HASH", "FAKE_MAC_SEQUENCE", "FAKE_MAC", "FAKE_BOOT_WRITES_NVS"):
            os.environ.pop(k, None)
        self.ports = {"COMN": OTHER, "COMB": BENCH}
        self.clock = [0.0]
        self.saved = [(m, m.PORT_LISTER, m.SLEEP, m.NOW) for m in PDS]
        for m in PDS:
            m.PORT_LISTER = lambda: list(self.ports.items())
            m.SLEEP = lambda s: self.clock.__setitem__(0, self.clock[0] + s)
            m.NOW = lambda: self.clock[0]
        self.minted = []
        self.out = []

    def tearDown(self):
        for m, lister, sleep, now in self.saved:
            m.PORT_LISTER, m.SLEEP, m.NOW = lister, sleep, now
        self.td.cleanup()

    # ---- rigs ------------------------------------------------------------------------
    def plant_registry(self, text):
        self.reg.write_text(text, encoding="ascii")
        os.chmod(self.reg, 0o600)

    def esptool_calls(self):
        p = self.dir / "calls.jsonl"
        return [json.loads(l) for l in p.read_text().splitlines()] if p.exists() else []

    def mint_fn(self, mac):
        self.minted.append(mac)
        return fake_mint(mac)

    def provision(self, port, mac):
        st = po.provision(port, mac, esptool_cmd=FAKE, dashed=True, baud=921600, salt=SALT,
                          mint_fn=self.mint_fn, nvs_offset=NVS_OFF, nvs_size=NVS_SIZE,
                          verify_url="https://proxy.example", build_nvs=fake_nvs, verify_fn=lambda *a: 200)
        self.out.append(" ".join(map(str, st)))
        return st

    def cli(self, port, mac):
        """provision_one.py main() with the flasher's exact argv shape."""
        log, tok = self.dir / "provisioned.csv", self.dir / "provision-token"
        tok.write_text(TOKEN + "\n", encoding="utf-8")
        os.environ.setdefault("FAKE_MAC", mac)      # the board that answers is the board named
        saved = (po.pd.salt_from_sources, po.pd.nvs_geometry, po.pd.find_esptool, po.pd.build_nvs, po.verify, po.mint, po.REPO)
        po.pd.salt_from_sources = lambda env: SALT
        po.pd.nvs_geometry = lambda env: (NVS_OFF, NVS_SIZE)
        po.pd.find_esptool = lambda: (FAKE, True)
        po.pd.build_nvs = fake_nvs
        po.verify = lambda url, key, dev_id: 200
        po.mint = lambda base, token, m: self.mint_fn(m)
        po.REPO = self.dir
        buf = io.StringIO()
        try:
            with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(buf):
                rc = po.main([port, mac, *FLASHER_ARGS, "--token-file", str(tok), "--log", str(log)])
        finally:
            (po.pd.salt_from_sources, po.pd.nvs_geometry, po.pd.find_esptool, po.pd.build_nvs,
             po.verify, po.mint, po.REPO) = saved
        self.out.append(buf.getvalue())
        return rc, buf.getvalue()

    def device_main(self, *argv):
        """provision-device.py main(); nothing may reach the network or a real tool."""
        tok = self.dir / "provision-token"
        tok.write_text(TOKEN + "\n", encoding="utf-8")
        saved = (pdm.salt_from_sources, pdm.nvs_geometry, pdm.find_esptool, pdm.build_nvs, pdm.pio_exe,
                 urllib.request.urlopen, sys.argv)
        self.built, self.urlopens = [], []
        pdm.salt_from_sources = lambda env: SALT
        pdm.nvs_geometry = lambda env: (NVS_OFF, NVS_SIZE)
        pdm.find_esptool = lambda: (FAKE, True)
        pdm.build_nvs = lambda *a, **k: (self.built.append(1), fake_nvs(*a, **k))[1]
        pdm.pio_exe = lambda: str(self.dir / "no-such-pio")

        def no_network(*a, **k):
            self.urlopens.append(1)
            raise OSError("the network is not reachable in this test")
        urllib.request.urlopen = no_network
        sys.argv = ["provision-device.py", "--env", "blipscope-s3-128", "--verify-url", "https://proxy.example",
                    "--token-file", str(tok), "--log", str(self.dir / "provisioned.csv"), "--skip-app", *argv]
        buf, code = io.StringIO(), None
        try:
            with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(buf):
                try:
                    pdm.main()
                except SystemExit as e:
                    code = e.code
        finally:
            (pdm.salt_from_sources, pdm.nvs_geometry, pdm.find_esptool, pdm.build_nvs, pdm.pio_exe,
             urllib.request.urlopen, sys.argv) = saved
        self.out.append(buf.getvalue())
        return code, buf.getvalue()

    def batch_cfg(self):
        image = self.dir / "factory.bin"
        image.write_bytes(b"\xe9" + b"F" * 0x20)

        class Cfg: pass
        cfg = Cfg()
        cfg.esptool_cmd, cfg.dashed, cfg.baud = FAKE, True, 921600
        cfg.salt, cfg.mint_fn, cfg.nvs_offset, cfg.nvs_size = SALT, self.mint_fn, NVS_OFF, NVS_SIZE
        cfg.image, cfg.cloud_url, cfg.verify_url = image, None, "https://proxy.example"
        cfg.dry_run, cfg.force, cfg.count, cfg.env = False, False, 0, "blipscope-s3-128"
        cfg.log = self.dir / "provisioned.csv"
        return cfg

    def batch_worker(self, port):
        spy = []
        real, saved_nvs, saved_verify = batch.po.provision, batch.po.pd.build_nvs, batch.po.verify

        def recording(*a, **k):
            spy.append(a[:2])
            return real(*a, **k)
        batch.po.provision, batch.po.pd.build_nvs, batch.po.verify = recording, fake_nvs, (lambda *a: 200)
        try:
            res = batch.provision_one(port, self.batch_cfg(), batch.State(set()))
        finally:
            batch.po.provision, batch.po.pd.build_nvs, batch.po.verify = real, saved_nvs, saved_verify
        self.out.append(" ".join(res))
        return res, spy

    def writes(self):
        return [c for c in self.esptool_calls() if c["sub"] in ("write-flash", "write_flash")]

    # ---- P1, P9: the flasher's call, unchanged --------------------------------------
    def test_P1_flasher_argv_non_bench_port_is_byte_identical_to_the_old_scripts(self):
        rc, out = self.cli("COMN", OTHER_MAC)
        self.assertEqual(rc, 0, out)
        self.assertEqual(mask(out), GOLDEN.read_text(encoding="utf-8"),
                         "the flasher's call no longer prints what the old scripts printed")
        self.assertIn(f"RESULT OK {po.pd.device_id(OTHER_MAC, SALT)}", out)

    def test_P9_control_the_same_port_passes_once_the_registry_does_not_list_it(self):
        self.ports["COMB"] = BENCH
        self.plant_registry("planted-other=0000000000C3\n")
        rc, out = self.cli("COMB", OTHER_MAC)
        self.assertEqual(rc, 0, out)
        self.assertIn("RESULT OK", out)

    # ---- P2, P3: refused, nothing minted, nothing run -------------------------------
    def test_P2_bench_port_by_usb_serial_is_refused_before_mint_and_esptool(self):
        rc, out = self.cli("COMB", OTHER_MAC)
        self.assertEqual(rc, 1)
        self.assertRegex(out, r"RESULT FAIL COMB is a bench board.*by its USB serial")
        self.assertEqual((self.esptool_calls(), self.minted), ([], []))

    def test_P3_bench_mac_argument_is_refused_before_mint_and_esptool(self):
        rc, out = self.cli("COMN", BENCH_COLON)
        self.assertEqual(rc, 1)
        self.assertRegex(out, r"RESULT FAIL COMN is a bench board.*by its MAC")
        self.assertEqual((self.esptool_calls(), self.minted), ([], []))

    # ---- P4, P5, P5b: provision-device.py --------------------------------------------
    def test_P4_no_port_is_refused_at_the_start(self):
        code, out = self.device_main()
        self.assertNotIn(code, (0, None))
        self.assertIn("no port given", out)
        self.assertEqual(self.esptool_calls(), [])

    def test_P5_bench_port_is_refused_before_read_mac(self):
        code, out = self.device_main("--port", "COMB")
        self.assertNotIn(code, (0, None))
        self.assertRegex(out, r"COMB is a bench board.*by its USB serial")
        self.assertEqual(self.esptool_calls(), [])

    def test_P5b_bench_mac_from_read_mac_is_refused_before_mint_build_and_write(self):
        os.environ["FAKE_MAC"] = BENCH_COLON.lower()
        code, out = self.device_main("--port", "COMN")
        self.assertNotIn(code, (0, None))
        self.assertRegex(out, r"COMN is a bench board.*by its MAC")
        self.assertEqual([c["sub"] for c in self.esptool_calls()], ["read-mac"])
        self.assertEqual((self.built, self.urlopens, self.writes()), ([], [], []))

    # ---- P6, P6b, P6c, P7: the batch ---------------------------------------------------
    def polls(self, busy, n, between=None):
        """n passes of the batch's poll() against a planted `pio device list`."""
        listing = json.dumps([{"port": p, "hwid": "USB VID:PID=303A:1001"} for p in sorted(self.ports)])

        class Sub:
            @staticmethod
            def run(*a, **k):
                return type("R", (), {"stdout": listing, "returncode": 0})()
        saved = batch.subprocess
        batch.subprocess = Sub
        batch._excluded = set()
        buf, seen = io.StringIO(), []
        try:
            with contextlib.redirect_stdout(buf):
                for i in range(n):
                    if between:
                        between(i)
                    seen.append(batch.poll(busy))
        finally:
            batch.subprocess = saved
        self.out.append(buf.getvalue())
        return seen, buf.getvalue()

    def test_P6_discovery_never_submits_a_bench_port_and_says_so_once(self):
        self.ports = {"COMA": "02000000FF02", "COMB": BENCH, "COMN": OTHER}
        busy = set()
        seen, out = self.polls(busy, 5)
        self.assertEqual(seen, [["COMA", "COMN"], [], [], [], []])
        self.assertEqual(busy, {"COMA", "COMN"})
        self.assertEqual(len([l for l in out.splitlines() if "excluded" in l]), 1)
        self.assertRegex(out, r"\[COMB\] excluded: COMB is a bench board")

    def test_P6d_a_port_in_flight_stays_busy_through_a_poll_where_the_registry_is_unreadable(self):
        self.ports = {"COMN": OTHER}
        busy = {"COMN"}                              # submitted on an earlier poll, still in flight

        def between(i):
            if i == 1:
                self.reg.unlink()                    # the registry is unreadable for this one poll
            if i == 2:
                self.plant_registry(f"planted-bench={BENCH}\n")
        seen, out = self.polls(busy, 4, between)
        self.assertEqual(seen, [[], [], [], []], "the board in flight was submitted to a second worker")
        self.assertEqual(busy, {"COMN"})

    def test_P6b_bench_mac_from_read_mac_is_refused_before_the_batch_write(self):
        os.environ["FAKE_MAC"] = BENCH_COLON.lower()
        (port, status, detail), spy = self.batch_worker("COMN")
        self.assertEqual(status, "FAIL")
        self.assertRegex(detail, r"by its MAC")
        self.assertEqual((self.writes(), spy, self.minted), ([], [], []))

    def test_P6c_a_port_that_turned_bench_after_discovery_is_refused_before_read_mac(self):
        self.ports["COMX"] = OTHER
        batch._excluded = set()
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(batch.bench_filter(["COMX"]), ["COMX"])     # non-bench at discovery
        self.ports["COMX"] = BENCH                   # bench by the worker's turn (a reused COM number)
        (port, status, detail), spy = self.batch_worker("COMX")
        self.assertEqual(status, "FAIL")
        self.assertRegex(detail, r"COMX is a bench board.*by its USB serial")
        self.assertEqual((self.esptool_calls(), spy, self.minted), ([], [], []))

    def test_P7_the_batch_functions_called_directly_refuse(self):
        with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()) as err:
            batch.pd.read_mac(FAKE, True, "COMB")
        self.out.append(err.getvalue())
        self.assertIn("by its USB serial", err.getvalue())
        status, dev, detail = self.provision("COMB", OTHER_MAC)
        self.assertEqual(status, "FAIL")
        self.assertEqual((self.esptool_calls(), self.minted), ([], []))

    # ---- P8: fail-closed ----------------------------------------------------------------
    def test_P8_a_missing_malformed_or_in_repo_registry_refuses_every_path(self):
        cases = {"missing": None, "malformed": "this line has no serial\n"}
        for name, text in cases.items():
            with self.subTest(name):
                if text is None:
                    self.reg.unlink()
                else:
                    self.plant_registry(text)
                st = self.provision("COMN", OTHER_MAC)
                self.assertEqual(st[0], "FAIL")
                self.assertIn(str(self.reg), st[2])
                with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
                    batch.pd.read_mac(FAKE, True, "COMN")
                code, out = self.device_main("--port", "COMN")
                self.assertNotIn(code, (0, None))
                self.assertEqual((self.esptool_calls(), self.minted), ([], []))
                self.plant_registry(f"planted-bench={BENCH}\n")
        with self.subTest("inside a git tree"):
            inside = HERE.parent / "provision-guard-test-registry.tmp"
            try:
                inside.write_text(f"planted-bench={BENCH}\n", encoding="ascii")
                os.environ["BLIPSCOPE_BOARDS_FILE"] = str(inside)
                st = self.provision("COMN", OTHER_MAC)
                self.assertEqual(st[0], "FAIL")
                self.assertIn("git working tree", st[2])
            finally:
                if inside.exists():
                    inside.unlink()
                os.environ["BLIPSCOPE_BOARDS_FILE"] = str(self.reg)

    # ---- P12: every spelling ------------------------------------------------------------
    def test_P12_every_spelling_of_a_bench_serial_refuses_and_of_another_passes(self):
        spellings = [("port", BENCH_COLON), ("port", BENCH), ("mac", BENCH_COLON.lower()), ("mac", BENCH_DASH)]
        for kind, s in spellings:
            with self.subTest(kind=kind, spelling=s):
                self.ports = {"COMN": OTHER, "COMS": s}
                st = self.provision("COMS", OTHER_MAC) if kind == "port" else self.provision("COMN", s)
                self.assertEqual(st[0], "FAIL", st)
        self.assertEqual((self.esptool_calls(), self.minted), ([], []))
        # CONTROL: the same spellings of a serial NOT in the registry pass the guard
        other = "0200000000D4"
        for kind, s in [("port", "02:00:00:00:00:D4"), ("port", other), ("mac", "02:00:00:00:00:d4"), ("mac", "02-00-00-00-00-d4")]:
            with self.subTest(control=kind, spelling=s):
                self.ports = {"COMN": OTHER, "COMS": s}
                why = po.pd.bench_refusal("COMS" if kind == "port" else "COMN", OTHER_MAC if kind == "port" else s)
                self.assertIsNone(why)

    # ---- P15: a port that re-enumerates -------------------------------------------------
    def test_P15a_a_port_listed_late_inside_the_span_passes_as_P1(self):
        appear_at = 3.0
        self.ports = {}

        def lister():
            return [("COMN", OTHER)] if self.clock[0] >= appear_at else []
        for m in PDS:
            m.PORT_LISTER = lister
        rc, out = self.cli("COMN", OTHER_MAC)
        self.assertEqual(rc, 0, out)
        self.assertEqual(mask(out), GOLDEN.read_text(encoding="utf-8"))

    def test_P15b_a_port_never_listed_is_refused_within_the_span(self):
        self.ports = {}
        rc, out = self.cli("COMN", OTHER_MAC)
        self.assertEqual(rc, 1)
        self.assertIn("the port COMN is not listed", out)
        self.assertLessEqual(self.clock[0], po.pd.PORT_WAIT_S + 1)
        self.assertGreaterEqual(self.clock[0], po.pd.PORT_WAIT_S)
        self.assertEqual((self.esptool_calls(), self.minted), ([], []))

    # ---- P10, P13: what the refusals say ------------------------------------------------
    def test_P10_P13_no_refusal_prints_a_planted_serial_in_any_spelling(self):
        self.ports = {"COMN": OTHER, "COMB": BENCH}
        self.cli("COMB", OTHER_MAC)
        self.cli("COMN", BENCH_COLON)
        self.provision("COMB", OTHER_MAC)
        self.device_main("--port", "COMB")
        os.environ["FAKE_MAC"] = BENCH_COLON.lower()
        self.device_main("--port", "COMN")
        self.batch_worker("COMN")
        text = "\n".join(self.out)

        def leaks(t):
            return [s for s in (BENCH, BENCH_COLON, BENCH_DASH) if s.lower() in t.lower()]
        # CONTROL: the scan finds each spelling when it IS there
        for s in (BENCH, BENCH_COLON, BENCH_DASH):
            self.assertEqual(leaks(f"a line carrying {s}"), [s])
        self.assertEqual(leaks(text), [], "a refusal printed a bench serial or MAC")
        refusals = [l for l in text.splitlines() if "refused" in l]
        self.assertGreaterEqual(len(refusals), 6)
        for l in refusals:
            self.assertIn("a bench board", l)
        # P13: a board board-port.py knows is named by its LABEL and name, never its serial
        self.plant_registry(f"planted-bench={BENCH}\nblipscope-bench=0000000000A2\n")
        self.ports = {"COML": "0000000000A2"}
        st = self.provision("COML", OTHER_MAC)
        self.assertEqual(st[0], "FAIL")
        self.assertIn("a bench board (E2:08, blipscope-bench)", st[2])
        self.assertNotIn("0000000000A2", st[2])


if __name__ == "__main__":
    unittest.main(verbosity=2)
