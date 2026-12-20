#!/usr/bin/env python3
"""Tests for provision_one.py and provision-batch.py's use of it, against a fake
esptool with a simulated flash (scripts/fake_esptool.py). No board, no PlatformIO,
no network: the Worker mint, build_nvs and the --verify-url check are injected.

    python3 scripts/test_provision_one.py
"""
import contextlib
import email.message
import importlib.util
import io
import json
import os
import re
import shutil
import sys
import tempfile
import unittest
import urllib.error
from unittest import mock
from pathlib import Path

HERE = Path(__file__).resolve().parent


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, HERE / file)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


po = load("provision_one", "provision_one.py")
batch = load("provision_batch", "provision-batch.py")

FAKE = [sys.executable, str(HERE / "fake_esptool.py")]
MAC = "02:00:00:00:00:01"            # not a real board (locally administered)
SALT = "test-salt"
NVS_OFF, NVS_SIZE = "0x9000", 0x15000
TOKEN = "test-provision-token-not-a-real-one"


def fake_key(dev_id):
    return (dev_id * 4)[:64]          # a well-formed 64-hex stand-in for a minted key


def fake_mint(mac):
    """Stands in for the Worker: the id it would derive, and a key."""
    dev = po.pd.device_id(mac, SALT)
    return dev, fake_key(dev)


def fake_nvs(key, cloud_url, workdir, size):
    """Stands in for nvs_partition_gen: a deterministic image carrying the key."""
    p = Path(workdir) / "nvs.bin"
    body = b"NVS" + key.encode()
    p.write_bytes(body + b"\xff" * (size - len(body)))
    return p


class Rig(unittest.TestCase):
    def setUp(self):
        self.td = tempfile.TemporaryDirectory()
        self.dir = self.td.name
        os.environ["FAKE_ESPTOOL_DIR"] = self.dir
        # The fake models the REAL board by default: a hard reset boots firmware that
        # writes into NVS. Step 4 failed on hardware because the old fake did not.
        os.environ["FAKE_BOOT_WRITES_NVS"] = "1"
        for k in ("FAKE_FAIL", "FAKE_DROP_WRITES", "FAKE_NO_HASH", "FAKE_MAC_SEQUENCE", "FAKE_MAC"):
            os.environ.pop(k, None)
        self.verified = []

    def tearDown(self):
        self.td.cleanup()

    def calls(self):
        p = Path(self.dir) / "calls.jsonl"
        return [json.loads(l) for l in p.read_text().splitlines()] if p.exists() else []

    def flash(self):
        return (Path(self.dir) / "flash.bin").read_bytes()

    def verify_ok(self, code=200):
        def f(url, key, dev_id):
            self.verified.append((url, dev_id))
            return code
        return f

    def run_one(self, mac=MAC, code=200, verify_url="https://proxy.example", mint_fn=fake_mint, log_file=None):
        return po.provision("COMX", mac, esptool_cmd=FAKE, dashed=True, baud=921600, salt=SALT,
                            mint_fn=mint_fn, nvs_offset=NVS_OFF, nvs_size=NVS_SIZE,
                            verify_url=verify_url, build_nvs=fake_nvs, verify_fn=self.verify_ok(code),
                            log_file=log_file)


class ProvisionOne(Rig):
    def test_ok_writes_the_minted_key_proves_it_and_verifies(self):
        status, dev_id, _ = self.run_one()
        self.assertEqual(status, "OK")
        self.assertEqual(dev_id, po.pd.device_id(MAC, SALT))
        subs = [(c["sub"], c["args"][0] if c["args"] else "", c["after"]) for c in self.calls()]
        # The write does NOT reset (its on-chip hash is the check); the MAC read then resets.
        self.assertEqual(subs, [("write-flash", NVS_OFF, "no-reset"), ("read-mac", "", "hard-reset")])
        # The key is checked in the image WRITTEN (and hash-verified on-chip), not by
        # reading NVS back after the firmware booted -- that post-boot compare is the
        # exact mistake Step 4 made, and this assertion made it too until the fake
        # modelled the boot.
        key = fake_key(dev_id)
        written = bytes.fromhex(self.calls()[0]["written_head"][0])
        self.assertTrue(written.startswith(b"NVS" + key.encode()))
        self.assertEqual(self.verified, [("https://proxy.example", dev_id)])

    def test_a_board_that_did_not_take_the_write_fails_on_the_on_chip_hash(self):
        os.environ["FAKE_DROP_WRITES"] = "1"
        status, _, detail = self.run_one()
        self.assertEqual(status, "FAIL")
        self.assertIn("failed its on-chip hash", detail)
        self.assertEqual(self.verified, [], "must not call the key good when it is not on the board")

    def test_REGRESSION_step4_firmware_writing_nvs_after_boot_is_not_a_failure(self):
        """2026-09-25: the key was present and correct, and a post-boot compare of NVS
        failed because the firmware had written its own entries. Must be DONE now."""
        self.assertEqual(os.environ.get("FAKE_BOOT_WRITES_NVS"), "1", "CONTROL: the rig models the boot")
        status, dev_id, detail = self.run_one()
        self.assertEqual(status, "OK", detail)
        self.assertNotEqual(self.flash()[0x9000 + 0x3000:0x9000 + 0x3010], b"\xff" * 16,
                            "CONTROL: the firmware boot really did write into NVS")

    def test_a_silently_skipped_hash_is_not_trusted(self):
        os.environ["FAKE_NO_HASH"] = "1"
        status, _, detail = self.run_one()
        self.assertEqual(status, "FAIL")
        self.assertIn("NOT verified on-chip", detail)
        self.assertEqual(self.verified, [])

    def test_a_different_board_after_the_reset_is_refused(self):
        os.environ["FAKE_MAC_SEQUENCE"] = "02:99:99:99:99:99"
        status, _, detail = self.run_one()
        self.assertEqual(status, "FAIL")
        self.assertIn("DIFFERENT board", detail)
        self.assertEqual(self.verified, [])

    def test_the_full_esptool_output_is_logged_and_the_key_is_not(self):
        log = Path(self.dir) / "logs" / "board.log"
        status, dev_id, _ = self.run_one(log_file=log)
        self.assertEqual(status, "OK")
        text = log.read_text(encoding="utf-8")
        self.assertIn("--after no-reset write-flash", text)
        self.assertIn("Hash of data verified.", text)
        self.assertIn("MAC: " + MAC, text)
        self.assertNotIn(fake_key(dev_id), text)

    def test_write_failure(self):
        os.environ["FAKE_FAIL"] = "write-flash"
        status, _, detail = self.run_one()
        self.assertEqual((status, "nvs write failed" in detail), ("FAIL", True))

    def test_a_refused_key_at_verify_is_a_failure(self):
        status, _, detail = self.run_one(code=401)
        self.assertEqual(status, "FAIL")
        self.assertIn("REJECTED (401)", detail)

    def test_other_http_is_inconclusive(self):
        status, _, detail = self.run_one(code=503)
        self.assertEqual(status, "FAIL")
        self.assertIn("inconclusive (HTTP 503)", detail)

    def test_bad_mac_touches_nothing(self):
        status, _, _ = self.run_one(mac="not-a-mac")
        self.assertEqual(status, "FAIL")
        self.assertEqual(self.calls(), [])

    def test_a_refused_mint_writes_nothing(self):
        def refused(mac):
            raise po.MintError("PROVISION_TOKEN rejected (403) -- the token file does not match the Worker's")
        status, _, detail = self.run_one(mint_fn=refused)
        self.assertEqual(status, "FAIL")
        self.assertIn("PROVISION_TOKEN rejected", detail)
        self.assertEqual(self.calls(), [], "no write after a refused mint")

    def test_salt_drift_is_refused_before_any_write(self):
        """The Worker returned an id this firmware would never report."""
        def drifted(mac):
            return "0" * 16, fake_key("0" * 16)
        status, _, detail = self.run_one(mint_fn=drifted)
        self.assertEqual(status, "FAIL")
        self.assertIn("salt drift", detail)
        self.assertEqual(self.calls(), [])


class _Resp(io.BytesIO):
    def __init__(self, body, status):
        super().__init__(json.dumps(body).encode())
        self.status = status

    def __enter__(self):
        return self

    def __exit__(self, *a):
        return False


def urlopen_returning(status, body, seen=None):
    def urlopen(req, timeout=None):
        if seen is not None:
            seen.append(req)
        if status == 200:
            return _Resp(body, 200)
        raise urllib.error.HTTPError(req.full_url, status, "x", email.message.Message(),
                                     io.BytesIO(json.dumps(body).encode()))
    return urlopen


class MintClient(unittest.TestCase):
    """The HTTP half: what the bench sends, and what each Worker answer becomes."""

    def test_ok_returns_id_and_key_and_sends_the_token_in_a_header(self):
        seen = []
        dev, key = "1111222233334444", "ab" * 32
        got = po.mint("https://proxy.example/", TOKEN, MAC,
                      urlopen=urlopen_returning(200, {"deviceId": dev, "key": key, "mintsToday": 1}, seen))
        self.assertEqual(got, (dev, key))
        req = seen[0]
        self.assertEqual(req.full_url, "https://proxy.example" + po.MINT_PATH)
        self.assertEqual(req.get_method(), "POST")
        self.assertEqual(req.get_header("X-provision-token"), TOKEN)
        self.assertEqual(json.loads(req.data), {"mac": MAC})
        self.assertNotIn(TOKEN, req.full_url, "the token never rides the URL")

    def test_403_names_the_token(self):
        with self.assertRaises(po.MintError) as e:
            po.mint("https://p", TOKEN, MAC, urlopen=urlopen_returning(403, {"error": "forbidden"}))
        self.assertIn("PROVISION_TOKEN rejected (403)", str(e.exception))

    def test_429_names_the_cap_and_the_reset(self):
        with self.assertRaises(po.MintError) as e:
            po.mint("https://p", TOKEN, MAC, urlopen=urlopen_returning(
                429, {"error": "daily_cap", "cap": 120, "resetsAt": "2026-09-26T00:00:00.000Z"}))
        self.assertIn("daily mint cap (120)", str(e.exception))
        self.assertIn("2026-09-26", str(e.exception))

    def test_a_200_without_a_well_formed_key_is_not_a_mint(self):
        with self.assertRaises(po.MintError):
            po.mint("https://p", TOKEN, MAC, urlopen=urlopen_returning(200, {"deviceId": "x", "key": "y"}))


class Cli(Rig):
    """main(): the token FILE gates everything; exit 0 only on verified AND recorded."""

    def setUp(self):
        super().setUp()
        self.log = Path(self.dir) / "provisioned.csv"
        self.token_file = Path(self.dir) / "provision-token"
        self.token_file.write_text(TOKEN + "\n", encoding="utf-8")
        pd = po.pd
        self.saved = (pd.salt_from_sources, pd.nvs_geometry, pd.find_esptool, pd.build_nvs, po.verify, po.mint)
        pd.salt_from_sources = lambda env: SALT
        pd.nvs_geometry = lambda env: (NVS_OFF, NVS_SIZE)
        pd.find_esptool = lambda: (FAKE, True)
        pd.build_nvs = fake_nvs
        self.code = 200
        self.checked = []
        po.verify = lambda url, key, dev_id, model: (self.checked.append(model), self.code)[1]
        self.minted = []
        po.mint = lambda base, token, mac: (self.minted.append(token), fake_mint(mac))[1]

    def tearDown(self):
        pd = po.pd
        pd.salt_from_sources, pd.nvs_geometry, pd.find_esptool, pd.build_nvs, po.verify, po.mint = self.saved
        super().tearDown()

    def main(self, *extra):
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            rc = po.main(["COMX", MAC, "--env", "blipscope-s3-128", "--verify-url", "https://proxy.example",
                          "--token-file", str(self.token_file), "--log", str(self.log),
                          "--esptool-log", str(Path(self.dir) / "esptool.log"), *extra])
        return rc, out.getvalue()

    def test_ok_exits_zero_records_one_row_and_never_prints_the_token(self):
        rc, out = self.main()
        self.assertEqual(rc, 0, out)
        dev_id = po.pd.device_id(MAC, SALT)
        self.assertTrue(out.strip().endswith(f"RESULT OK {dev_id}"), out)
        self.assertIn("provision token present: True", out)
        self.assertEqual([l for l in out.splitlines() if l.startswith("STEP ")], ["STEP write", "STEP verify"])
        rows = self.log.read_text().splitlines()
        self.assertEqual(len(rows), 2)                       # header + this board
        self.assertIn(dev_id, rows[1])
        self.assertEqual(self.minted, [TOKEN], "the file's token (trimmed) is what was sent")
        self.assertNotIn(TOKEN, out)
        self.assertIsNone(re.search(r"[0-9a-f]{64}", out), "the device key must not be printed")

    def test_no_token_file_refuses_before_touching_the_board(self):
        self.token_file.unlink()
        rc, out = self.main()
        self.assertEqual(rc, 1)
        self.assertIn("provision token present: False", out)
        self.assertIn("no provisioning token at", out)
        self.assertEqual(self.calls(), [])
        self.assertEqual(self.minted, [])

    def test_an_empty_token_file_is_no_token(self):
        self.token_file.write_text("  \n", encoding="utf-8")
        rc, out = self.main()
        self.assertEqual(rc, 1)
        self.assertIn("provision token present: False", out)

    def test_rejected_key_exits_nonzero_and_records_nothing(self):
        self.code = 401
        rc, out = self.main()
        self.assertEqual(rc, 1)
        self.assertEqual(len(self.checked), 1, "the key check ran: the 401 is why it failed")
        self.assertIn("RESULT FAIL", out)
        self.assertFalse(self.log.exists() and self.log.stat().st_size > 0)

    def test_the_cli_names_its_envs_model(self):
        # The REAL verify, the network recorded: what the key check would have sent. Not the s3-128 env,
        # which matches the old hard-coded model and so passed before the fix.
        po.verify = self.saved[4]
        seen = []
        with mock.patch("urllib.request.urlopen", urlopen_returning(200, {}, seen)):
            rc, out = self.main("--env", "blipscope-p4-40-r3")
        self.assertEqual(rc, 0, out)
        self.assertEqual(len(seen), 1)
        h = headers_of(seen[0])
        self.assertIn("x-blip-key", h, "CONTROL: the request carries its headers at all")
        self.assertEqual(h.get("x-blip-model"), "p4-40")
        self.assertEqual([k for k in h if k.startswith("x-blip-fw")], [])

    def test_verify_url_is_required(self):
        with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
            po.main(["COMX", MAC, "--env", "blipscope-s3-128"])


class NoBenchSecret(unittest.TestCase):
    """DEVICE_KEY_SECRET is Worker-only: no bench script reads it."""

    READ = re.compile(r"(environ|getenv)[^\n]{0,40}DEVICE_KEY_SECRET")

    def test_no_bench_script_reads_the_secret(self):
        for name in ("provision_one.py", "provision-batch.py", "provision-device.py", "mint-fixture.py"):
            src = (HERE / name).read_text(encoding="utf-8")
            self.assertIsNone(self.READ.search(src), f"{name} reads DEVICE_KEY_SECRET")

    def test_control_the_pattern_finds_a_read(self):
        self.assertIsNotNone(self.READ.search('secret = os.environ.get("DEVICE_KEY_SECRET", "")'))


class BatchUsesTheSameFunction(Rig):
    def test_batch_writes_factory_first_then_calls_provision(self):
        self.assertEqual(Path(batch.po.__file__).resolve(), Path(po.__file__).resolve())
        image = Path(self.dir) / "factory.bin"
        image.write_bytes(b"\xe9" + b"F" * 0x20)

        class Cfg: pass
        cfg = Cfg()
        cfg.esptool_cmd, cfg.dashed, cfg.baud = FAKE, True, 921600
        cfg.salt, cfg.mint_fn, cfg.nvs_offset, cfg.nvs_size = SALT, fake_mint, NVS_OFF, NVS_SIZE
        cfg.image, cfg.cloud_url, cfg.verify_url = image, None, "https://proxy.example"
        cfg.dry_run, cfg.force, cfg.count, cfg.env = False, False, 0, "blipscope-s3-128"
        cfg.log = Path(self.dir) / "provisioned.csv"
        state = batch.State(set())
        spy = []
        real, saved_nvs, saved_verify = batch.po.provision, batch.po.pd.build_nvs, batch.po.verify

        def recording(*a, **k):
            spy.append(a[:2])
            return real(*a, **k)
        batch.po.provision, batch.po.pd.build_nvs, batch.po.verify = recording, fake_nvs, (lambda *a: 200)
        os.environ["FAKE_MAC"] = MAC
        try:
            port, status, detail = batch.provision_one("COMX", cfg, state)
        finally:
            batch.po.provision, batch.po.pd.build_nvs, batch.po.verify = real, saved_nvs, saved_verify
        self.assertEqual(status, "OK", detail)
        self.assertEqual(spy, [("COMX", MAC)])
        subs = [(c["sub"], c["args"][0] if c["args"] else "") for c in self.calls()]
        self.assertEqual(subs, [("read-mac", ""), ("write-flash", "0x0"),
                                ("write-flash", NVS_OFF), ("read-mac", "")])


REPO = HERE.parent
pd = po.pd


def refused(fn, *a, **k):
    """die()'s message, asserting it died."""
    err = io.StringIO()
    with contextlib.redirect_stderr(err):
        try:
            fn(*a, **k)
        except SystemExit:
            return err.getvalue()
    raise AssertionError(f"{fn.__name__}{a} was not refused")


class ModelForEnv(unittest.TestCase):
    """The key check names the board's model the way the firmware does: the env's variant flag, through
    Variant.h's own map, to that header's SLUG. Never a default: a default is how a 4-inch's mint was
    checked as an "s3-128"."""

    def test_shipping_envs_resolve_to_their_slug(self):
        self.assertEqual(pd.model_for_env("blipscope-s3-128"), "s3-128")      # via ${s3128_hw.build_flags}
        self.assertEqual(pd.model_for_env("blipscope-pro-s3-21"), "s3-21")
        self.assertEqual(pd.model_for_env("blipscope-p4-40-r3"), "p4-40")     # via extends = env:blipscope-p4-40

    def test_an_env_without_a_variant_is_refused(self):
        self.assertIn("probe-s3-128", refused(pd.model_for_env, "probe-s3-128"))

    def test_an_env_that_does_not_exist_is_refused(self):
        self.assertIn("blipscope-no-such-env", refused(pd.model_for_env, "blipscope-no-such-env"))

    def test_control_the_map_is_read_from_variant_h(self):
        # A wrong map planted in a copy must change the answer, or the answer came from somewhere else.
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            shutil.copy(REPO / "platformio.ini", root / "platformio.ini")
            shutil.copytree(REPO / "include" / "variants", root / "include" / "variants")
            vh = root / "include" / "variants" / "Variant.h"
            before = vh.read_text(encoding="utf-8")
            needle = '#include "variants/p4_40.h"'
            self.assertEqual(before.count(needle), 1)
            vh.write_text(before.replace(needle, '#include "variants/s3_128.h"'), encoding="utf-8")
            self.assertNotEqual(vh.read_text(encoding="utf-8"), before, "the plant applied")
            self.assertEqual(pd.model_for_env("blipscope-p4-40-r3", repo=root), "s3-128")

    def test_a_commented_undefined_or_doubled_flag_is_not_a_variant(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            shutil.copytree(REPO / "include" / "variants", root / "include" / "variants")
            (root / "platformio.ini").write_text(
                "[env:commented]\nbuild_flags =\n    ; -DBLIPSCOPE_VARIANT_P4_40\n    -DFOO=1\n"
                "[env:undefined]\nbuild_flags =\n    -DBLIPSCOPE_VARIANT_P4_40\n    -UBLIPSCOPE_VARIANT_P4_40\n"
                "[env:two]\nbuild_flags =\n    -DBLIPSCOPE_VARIANT_P4_40\n    -DBLIPSCOPE_VARIANT_S3_21\n"
                "[env:plain]\nbuild_flags =\n    -DBLIPSCOPE_VARIANT_S3_21\n", encoding="utf-8")
            for env in ("commented", "undefined", "two"):
                with self.subTest(env=env):
                    self.assertIn(env, refused(pd.model_for_env, env, repo=root))
            self.assertEqual(pd.model_for_env("plain", repo=root), "s3-21", "CONTROL: the fake ini resolves")


def headers_of(req):
    return {k.lower(): v for k, v in req.header_items()}


class KeyCheckNamesTheModel(Rig):
    """What the key check sends: the board's model and NO firmware version. The proxy records any
    X-Blip-FW once the key passes (proxy/src/metrics.ts) and reads a change in it as an OTA (fleet.ts),
    so a version the provisioner made up would put a false firmware row on the board."""

    def assertModelAndNoVersion(self, req, model):
        h = headers_of(req)
        self.assertIn("x-blip-key", h, "CONTROL: the request carries its headers at all")
        self.assertEqual(h.get("x-blip-model"), model)
        self.assertEqual([k for k in h if k.startswith("x-blip-fw")], [])

    def test_verify_sends_the_model_it_is_given_and_no_version(self):
        seen = []
        with mock.patch("urllib.request.urlopen", urlopen_returning(200, {}, seen)):
            self.assertEqual(po.verify("https://proxy.example/", "ab" * 32, "1111222233334444", "p4-40"), 200)
        self.assertEqual(len(seen), 1)
        self.assertEqual(seen[0].full_url, "https://proxy.example/v1/config")
        self.assertModelAndNoVersion(seen[0], "p4-40")

    def test_provision_device_builds_the_same_request(self):
        req = pd.verify_request("https://proxy.example/", "ab" * 32, "1111222233334444", "s3-21")
        self.assertEqual(req.full_url, "https://proxy.example/v1/config")
        self.assertModelAndNoVersion(req, "s3-21")

    def test_provision_hands_the_model_to_the_real_verify(self):
        seen = []
        with mock.patch("urllib.request.urlopen", urlopen_returning(200, {}, seen)):
            status, _, detail = po.provision("COMX", MAC, esptool_cmd=FAKE, dashed=True, baud=921600, salt=SALT,
                                             mint_fn=fake_mint, nvs_offset=NVS_OFF, nvs_size=NVS_SIZE,
                                             verify_url="https://proxy.example", build_nvs=fake_nvs, model="p4-40")
        self.assertEqual(status, "OK", detail)
        self.assertEqual(len(seen), 1)
        self.assertModelAndNoVersion(seen[0], "p4-40")

    def test_no_model_refuses_before_the_mint(self):
        minted, sent = [], []
        with mock.patch("urllib.request.urlopen", urlopen_returning(200, {}, sent)):
            status, _, detail = po.provision("COMX", MAC, esptool_cmd=FAKE, dashed=True, baud=921600, salt=SALT,
                                             mint_fn=lambda m: minted.append(m) or fake_mint(m), nvs_offset=NVS_OFF,
                                             nvs_size=NVS_SIZE, verify_url="https://proxy.example", build_nvs=fake_nvs)
        self.assertEqual(status, "FAIL")
        self.assertIn("model", detail)
        self.assertEqual(minted, [], "nothing minted")
        self.assertEqual(self.calls(), [], "nothing touched the board")
        self.assertEqual(sent, [], "nothing sent")

    def test_the_batch_sends_its_envs_model(self):
        # Not the s3-128 env: the old hard-coded model was "s3-128", so that env passed before the fix.
        image = Path(self.dir) / "factory.bin"
        image.write_bytes(b"\xe9" + b"F" * 0x20)

        class Cfg: pass
        cfg = Cfg()
        cfg.esptool_cmd, cfg.dashed, cfg.baud = FAKE, True, 921600
        cfg.salt, cfg.mint_fn, cfg.nvs_offset, cfg.nvs_size = SALT, fake_mint, NVS_OFF, NVS_SIZE
        cfg.image, cfg.cloud_url, cfg.verify_url = image, None, "https://proxy.example"
        cfg.dry_run, cfg.force, cfg.count, cfg.env = False, False, 0, "blipscope-p4-40-r3"
        cfg.log = Path(self.dir) / "provisioned.csv"
        seen, saved_nvs = [], batch.po.pd.build_nvs
        batch.po.pd.build_nvs = fake_nvs
        os.environ["FAKE_MAC"] = MAC
        try:
            with mock.patch("urllib.request.urlopen", urlopen_returning(200, {}, seen)):
                port, status, detail = batch.provision_one("COMX", cfg, batch.State(set()))
        finally:
            batch.po.pd.build_nvs = saved_nvs
        self.assertEqual(status, "OK", detail)
        self.assertEqual(len(seen), 1)
        self.assertModelAndNoVersion(seen[0], "p4-40")


if __name__ == "__main__":
    unittest.main(verbosity=2)
