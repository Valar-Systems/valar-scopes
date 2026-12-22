#!/usr/bin/env python3
"""provision-device.py -- one command per board: MAC -> id -> key -> NVS -> flash.

WHY THIS EXISTS. Per-device keys are the right auth model for a fleet (a leaked
device revokes one device, not all 600 -- see proxy/src/deviceauth.ts), but they
only work if every board leaves the bench with its OWN minted key. Pasting that
into a web form 600 times is not a plan. This does the whole chain unattended:

    MAC (read over USB)
      -> deviceId  = SHA-256(MAC || LEADERBOARD_SALT)[:8]      (16 hex chars)
      -> deviceKey = MINTED BY THE WORKER from the MAC        (64 hex chars)
      -> NVS partition image containing that key
      -> flash app + NVS

KEYS ARE MINTED BY THE WORKER (docs/provisioning-mint.md): the key is
HMAC-SHA256(DEVICE_KEY_SECRET, deviceId), and DEVICE_KEY_SECRET is Worker-only by
design -- nobody holds a copy, and nothing on the bench reads it.

The key insight that makes it unattended: LeaderboardId() is a pure function of
the factory MAC and a compile-time salt (include/DeviceIdentity.h), and esptool
can read the MAC over USB WITHOUT booting the app. So nothing has to be typed,
read off a serial log, or copied between windows.

    python scripts/provision-device.py --env blipscope-s3-128-cloud
    python scripts/provision-device.py --env ... --verify-url https://scopes.valarsystems.com
    python scripts/provision-device.py --env ... --skip-app        # NVS only, app already on
    python scripts/provision-device.py --env ... --dry-run         # compute + report, flash nothing

The bench's PROVISION_TOKEN is read from a file (--token-file) and never printed;
only the minted per-device key reaches the NVS image, and only the deviceId is logged.

!! FLASHING NVS ERASES ALL DEVICE CONFIG, including saved Wi-Fi credentials.
   That is correct for a factory board (the customer does Wi-Fi setup via the
   device's own AP) and WRONG for a configured bench board -- use --skip-nvs
   there, or expect to re-join Wi-Fi afterwards.
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import hmac
import importlib.util
import os
import re
import subprocess
import sys
import tempfile
import time
from datetime import datetime, timezone
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
PIO_HOME = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio"))

# NVS geometry is READ FROM THE ENV'S PARTITION TABLE, never assumed. It used to
# be hardcoded 0x9000/0x5000 -- true for min_spiffs.csv and default_16MB.csv, and
# silently wrong the moment a SKU moved to partitions-s3-16mb-bignvs.csv (84 KB).
# A short image written into a long partition leaves whatever was there before
# beyond its end, and the platform's uploader writes boot_app0 at a hardcoded
# 0xe000 -- inside an enlarged NVS -- so the tail is not blank, it is garbage.
# Generating the image at the FULL partition size overwrites all of it, which is
# what makes the result deterministic.
NVS_DEFAULT_OFFSET, NVS_DEFAULT_SIZE = "0x9000", 0x5000
NVS_NAMESPACE = "config"
KEY_NVS_KEY = "cloud-key"        # the editable override, masked on the config page
KEY_NVS_FACTORY = "cloud-key-fac"  # read-only factory identity; the recovery source
URL_NVS_KEY = "cloud-url"

# Must match include/DeviceIdentity.h. Parsed from source below rather than
# hardcoded, because a drifted salt silently changes EVERY device id and
# invalidates every key already minted -- a failure that would only surface
# after the boards had shipped.
SALT_HEADER = REPO / "include" / "DeviceIdentity.h"


def die(msg: str) -> None:
    print(f"ERROR: {msg}", file=sys.stderr)
    sys.exit(1)


def salt_from_sources(env: str) -> str:
    """The salt actually compiled into this env, cross-checked against the header.

    Two places can define it: the #ifndef default in DeviceIdentity.h and a
    -DLEADERBOARD_SALT build flag. If a build flag exists it wins at compile
    time, so it must win here too -- otherwise we would mint keys against ids
    the firmware never produces.
    """
    header_default = None
    if SALT_HEADER.exists():
        m = re.search(r'define\s+LEADERBOARD_SALT\s+"([^"]*)"', SALT_HEADER.read_text(encoding="utf-8"))
        if m:
            header_default = m.group(1)

    override = None
    ini = (REPO / "platformio.ini").read_text(encoding="utf-8")
    in_env = False
    for line in ini.splitlines():
        if line.startswith("[env:"):
            in_env = line.strip() == f"[env:{env}]"
        if in_env:
            m = re.search(r'-DLEADERBOARD_SALT=\\?"([^"\\]*)', line)
            if m:
                override = m.group(1)

    salt = override or header_default
    if not salt:
        die("could not determine LEADERBOARD_SALT from DeviceIdentity.h or platformio.ini")
    if override and header_default and override != header_default:
        print(f"  note: env overrides the header salt ({header_default!r} -> {override!r})")
    return salt


def nvs_geometry(env: str) -> tuple[str, int]:
    """(offset, size) of the nvs partition for this env, from its partition CSV.

    Resolution mirrors PlatformIO's: `board_build.partitions` inside the env (or
    the [env] it extends) names either a repo-local CSV or one shipped with the
    framework. Parsed rather than assumed, for the same reason the salt is --
    a mismatch here is invisible until the boards are already provisioned.
    """
    ini = (REPO / "platformio.ini").read_text(encoding="utf-8")
    blocks, cur = {}, None
    for line in ini.splitlines():
        if line.startswith("["):
            cur = line.strip().strip("[]")
            blocks[cur] = []
        elif cur:
            blocks[cur].append(line)

    def find(section: str, depth: int = 0) -> str | None:
        if depth > 5 or section not in blocks:
            return None
        for line in blocks[section]:
            m = re.match(r"\s*board_build\.partitions\s*=\s*(\S+)", line)
            if m:
                return m.group(1)
        for line in blocks[section]:  # follow `extends = ...` only if not set here
            m = re.match(r"\s*extends\s*=\s*(\S+)", line)
            if m:
                return find(m.group(1), depth + 1)
        return None

    csv_name = find(f"env:{env}")
    if not csv_name:
        return NVS_DEFAULT_OFFSET, NVS_DEFAULT_SIZE

    for cand in (REPO / csv_name,
                 PIO_HOME / "packages" / "framework-arduinoespressif32" / "tools" / "partitions" / csv_name):
        if cand.exists():
            for row in cand.read_text(encoding="utf-8").splitlines():
                if row.strip().startswith("#") or not row.strip():
                    continue
                f = [c.strip() for c in row.split(",")]
                if len(f) >= 5 and f[0] == "nvs":
                    off, size = f[3], int(f[4], 0)
                    print(f"  partitions {csv_name}: nvs at {off}, {size // 1024} KB")
                    return off, size
    die(f"could not find an nvs row in {csv_name}")


def pio_exe() -> str:
    """PlatformIO's launcher, by absolute path.

    A bare "pio" is frequently NOT on PATH -- it lives in PlatformIO's own venv,
    and the VS Code / IDE integrations add it per-shell. Combined with a silent
    `except: return []` in port discovery that cost 15 minutes of a batch watcher
    finding zero boards with nothing on stdout to say why.
    """
    for c in (PIO_HOME / "penv" / "Scripts" / "platformio.exe",   # Windows
              PIO_HOME / "penv" / "bin" / "platformio"):           # POSIX
        if c.exists():
            return str(c)
    return "pio"


def pio_python() -> str:
    """PlatformIO's OWN interpreter, not ours.

    esptool ships as a PlatformIO package but its dependencies (rich_click et al)
    are installed only inside PlatformIO's venv -- running it with the system
    python fails with ModuleNotFoundError. Same for nvs_partition_gen.
    """
    for c in (PIO_HOME / "penv" / "Scripts" / "python.exe",   # Windows
              PIO_HOME / "penv" / "bin" / "python"):           # POSIX
        if c.exists():
            return str(c)
    print("  note: PlatformIO venv not found, falling back to this interpreter")
    return sys.executable


def find_esptool() -> tuple[list[str], bool]:
    """(command prefix, uses_dashed_subcommands).

    esptool 5 renamed every subcommand from snake_case to kebab-case and warns
    loudly on the old spelling; esptool 4 only accepts the old one. Detect rather
    than pin, so this keeps working across a platform bump.
    """
    base = PIO_HOME / "packages" / "tool-esptoolpy"
    if not ((base / "esptool" / "__init__.py").exists() or (base / "esptool.py").exists()):
        die(f"esptool not found under {base} -- run a `pio run` once first")
    os.environ["PYTHONPATH"] = str(base) + os.pathsep + os.environ.get("PYTHONPATH", "")
    cmd = [pio_python(), "-m", "esptool"]
    try:
        ver = subprocess.run(cmd + ["version"], capture_output=True, text=True, timeout=60).stdout
        major = int(re.search(r"(\d+)\.", ver).group(1))
    except Exception:
        major = 4
    return cmd, major >= 5


def find_nvs_gen() -> Path:
    p = (PIO_HOME / "packages" / "framework-espidf" / "components" / "nvs_flash"
         / "nvs_partition_generator" / "nvs_partition_gen.py")
    if not p.exists():
        die(f"nvs_partition_gen.py not found at {p}")
    return p


# ---------------------------------------------------------------------------
# THE BENCH-BOARD GUARD (REG-PROVISION-GUARD; the owner, 2026-12-17 and 2026-12-22).
#
# A provisioning script touches a port only if (a) a port was given, (b) the port's
# USB serial is not a bench board's -- decided BEFORE any esptool call, because
# read_mac itself resets the chip -- and (c) the MAC is not a bench board's, decided
# as soon as the MAC is known and BEFORE any write, build or mint. Minting comes
# before writing in provision(), so a late check would mint production keys for
# bench MACs.
#
# The bench list is the owner's local board registry, read through board-port.py's
# own read_registry() (one reader for one file): BLIPSCOPE_BOARDS_FILE, else
# ~/.config/blipscope/boards. FAIL-CLOSED: a registry that is missing, malformed or
# inside a git tree refuses every port. Serials and MACs are compared as 12 upper-case
# hex digits, colons and dashes removed (USB-Serial-JTAG spells the MAC with colons,
# TinyUSB without). A refusal names a board by its label, never its serial or MAC.
#
# NOT CLAIMED: the port list is the HOST's word ("a port list is never a
# board-present signal"), so (b) is a host-side screen; the MAC check is the
# backstop for writes and mints, not for read_mac's own reset. A bench board reached
# through its USB-UART bridge (a CH343 port, whose serial is not the MAC) passes (b);
# only (c) stops it, after read_mac has reset it -- a by-hand path (the batch sees
# native USB ports only). Registering each bridge's serial is a later item. On provision_one's
# CLI path the MAC is the caller's argument, not read off the board, so there the
# port's identity rests on (b) and on valar-flasher's own two refusals upstream.
# ---------------------------------------------------------------------------
PORT_WAIT_S = 10.0     # a port that is not listed is looked for this long (esptool's connect span)
PORT_POLL_S = 0.5
PORT_LISTER = None     # tests plant a function -> [(device, serial-or-None)]; None = pyserial
SLEEP = time.sleep     # tests plant a fake clock
NOW = time.monotonic
_board_port = None


def _bp():
    """scripts/board-port.py, loaded once: its read_registry() and its BOARDS labels."""
    global _board_port
    if _board_port is None:
        spec = importlib.util.spec_from_file_location("board_port", Path(__file__).parent / "board-port.py")
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        _board_port = mod
    return _board_port


def norm_hex12(s) -> str | None:
    """'90:70:..' / '90-70-..' / '9070..' -> twelve upper-case hex digits; else None."""
    h = re.sub(r"[^0-9A-Fa-f]", "", str(s or "")).upper()
    return h if len(h) == 12 else None


class BenchListError(Exception):
    pass


def bench_list() -> dict:
    """{SERIAL: registry name}. Raises BenchListError (naming the path, never a value)."""
    bp = _bp()
    try:
        reg = bp.read_registry()
    except bp.NoRegistry as e:
        raise BenchListError(str(e))
    out = {}
    for name, serial in reg.items():
        n = norm_hex12(serial)
        if n is None:
            raise BenchListError(f"the board registry {bp.registry_path()}: an entry is not a serial")
        out[n] = name
    return out


def _who(name: str) -> str:
    """'a bench board (E2:08, blipscope-bench)', or 'a bench board' when no label is known."""
    try:
        label = _bp().BOARDS.get(name, (None,))[0]
    except Exception:
        label = None
    return f"a bench board ({label}, {name})" if label else "a bench board"


def _list_ports():
    if PORT_LISTER is not None:
        return list(PORT_LISTER())
    from serial.tools import list_ports  # pyserial; a missing module is a refusal, below
    return [(p.device, getattr(p, "serial_number", None)) for p in list_ports.comports()]


_NOT_LISTED = object()


def _port_serial(port: str, wait: float):
    """The port's USB serial (normalised, or None if it has none), or _NOT_LISTED after
    looking for `wait` seconds. No port is opened."""
    end = NOW() + wait
    while True:
        for dev, serial in _list_ports():
            if str(dev).upper() == str(port).upper():
                return norm_hex12(serial)
        if NOW() >= end:
            return _NOT_LISTED
        SLEEP(PORT_POLL_S)


def bench_refusal(port, mac=None, *, wait: float | None = None) -> str | None:
    """None = go on. Otherwise ONE line saying why this port must not be touched.
    Never raises: a guard that crashes is a guard that was skipped."""
    try:
        if not port:
            return "no port given -- refused: a provisioning script never picks a board itself"
        try:
            reg = bench_list()
        except BenchListError as e:
            return f"{e} -- refused, nothing touched"
        try:
            serial = _port_serial(port, PORT_WAIT_S if wait is None else wait)
        except ImportError:
            return "cannot list the USB ports (pyserial is missing) -- refused, nothing touched"
        if serial is _NOT_LISTED:
            return f"the port {port} is not listed -- refused, nothing touched"
        if serial is not None and serial in reg:
            return f"{port} is {_who(reg[serial])}, by its USB serial -- refused, nothing touched"
        m = norm_hex12(mac) if mac else None
        if m is not None and m in reg:
            return f"{port} is {_who(reg[m])}, by its MAC -- refused, nothing written"
        return None
    except Exception as e:
        return f"the bench-board guard failed ({type(e).__name__}) -- refused, nothing touched"


def require_bench_list() -> None:
    """At a script's start: an unusable registry stops the run before anything is touched."""
    try:
        bench_list()
    except BenchListError as e:
        die(f"{e} -- refusing to provision without the bench-board list")


def read_mac(esptool_cmd: list[str], dashed: bool, port: str | None) -> str:
    """Read the factory MAC over USB. No app boot required, so this works on a
    blank board straight off the reel. Refuses a missing port and a bench board's
    port BEFORE its esptool call: read_mac resets the chip."""
    why = bench_refusal(port)
    if why:
        die(why)
    cmd = esptool_cmd + (["--port", port] if port else []) + ["read-mac" if dashed else "read_mac"]
    print(f"  $ {' '.join(cmd[2:])}")
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=90)
        out = r.stdout + r.stderr
    except subprocess.TimeoutExpired:
        die("esptool read_mac timed out -- is the board connected? (hold BOOT, tap RESET)")
    # esptool prints "MAC: aa:bb:.." (and on some versions "BASE MAC: ..").
    macs = re.findall(r"(?:BASE\s+)?MAC:\s*((?:[0-9a-fA-F]{2}[:-]){5}[0-9a-fA-F]{2})", out)
    if not macs:
        die("could not parse a MAC from esptool output:\n" + out)
    return macs[0].replace("-", ":").lower()


def device_id(mac: str, salt: str) -> str:
    """SHA-256(raw 6 MAC bytes || salt bytes), first 8 bytes as hex.

    Byte-for-byte what DeviceIdentity::LeaderboardId() computes on-device:
    the RAW mac bytes (not the printable string) followed by the salt's ASCII.
    """
    raw = bytes(int(o, 16) for o in mac.split(":"))
    return hashlib.sha256(raw + salt.encode("ascii")).digest()[:8].hex()


def device_key(secret: str, dev_id: str) -> str:
    """HMAC-SHA256(secret, deviceId) hex -- what deviceauth.ts recomputes.

    FIXTURE-ONLY. The bench no longer derives keys (the Worker mints them), so the
    one caller left is scripts/mint-fixture.py, which pins the Worker's mint to this
    exact computation with a TEST secret."""
    return hmac.new(secret.encode("utf-8"), dev_id.encode("utf-8"), hashlib.sha256).hexdigest()


def build_nvs(key: str, cloud_url: str | None, workdir: Path, size: int = NVS_DEFAULT_SIZE) -> Path:
    csv_path, bin_path = workdir / "nvs.csv", workdir / "nvs.bin"
    # TWO copies of the same key, and the second one is the whole support story.
    #   cloud-key      -- the editable override shown (masked) on the config page
    #   cloud-key-fac  -- the factory identity, never rendered and never writable
    #                     from the web UI, so no browser action can destroy it
    # AircraftManager falls back to -fac whenever the override is empty, which makes
    # "clear the box and save" the customer-side repair for a mangled key. Without
    # it, a wiped key is unrecoverable on the device and every occurrence becomes an
    # email asking the operator to re-derive it from the fleet secret.
    rows = [["key", "type", "encoding", "value"],
            [NVS_NAMESPACE, "namespace", "", ""],
            [KEY_NVS_KEY, "data", "string", key],
            [KEY_NVS_FACTORY, "data", "string", key]]
    if cloud_url:
        rows.append([URL_NVS_KEY, "data", "string", cloud_url])
    with csv_path.open("w", newline="", encoding="utf-8") as f:
        csv.writer(f).writerows(rows)
    subprocess.run([pio_python(), str(find_nvs_gen()), "generate",
                    str(csv_path), str(bin_path), str(size)],
                   check=True, capture_output=True, text=True)
    csv_path.unlink()  # it contains the device key in plaintext -- do not leave it around
    return bin_path


# ---------------------------------------------------------------------------
# THE MANUFACTURING RECORD. Not optional, and checked BEFORE the board is touched.
#
# On 2026-09-01 a reconcile found three of four known boards absent from this
# log. The cause turned out to be a second key-issuance path (web self-enrolment)
# that never calls this script at all -- so these two functions do not fix that,
# and cannot. What they fix is the failure mode this script owns: the log write
# used to be the LAST statement in the run, which put every way it can fail
# (unwritable path, --log into a directory that does not exist, a read-only
# file, a full disk) strictly AFTER the flash. That is the one ordering where
# the record becomes unreconstructible -- the board is programmed and the only
# remaining copy of what happened is in an operator's head.
#
# So: prove the record is writable first, write it, then read it back. At fifty
# units the difference between "the run failed" and "the run failed and we do
# not know which board" is the difference between a retry and a support ticket.
# ---------------------------------------------------------------------------

LOG_COLUMNS = ["utc", "env", "mac", "device_id", "source"]


def log_preflight(log: Path) -> None:
    """Fail before flashing if the record cannot be written afterwards."""
    try:
        log.parent.mkdir(parents=True, exist_ok=True)
        with log.open("a", encoding="utf-8"):
            pass
    except OSError as e:
        die(f"the provisioning record {log} is not writable ({e}).\n"
            f"       Refusing to flash: a board programmed without a record is a board\n"
            f"       nobody can identify later. Fix the path or pass --log elsewhere.")


def append_log(log: Path, env: str, mac: str, dev_id: str, source: str = "provisioned") -> None:
    """Append one row, then READ IT BACK before calling the run a success.

    The read-back is not paranoia about the filesystem; it is the same rule this
    project applies to every other write it depends on (see the KV bulk-put
    entry in CLAUDE.md): the writer reporting success is not evidence that the
    write landed. Here it is one line and one re-read, so there is no excuse.

    Row width follows the FILE's existing header, so a log created before the
    `source` column still gets valid 4-column rows instead of ragged ones.
    """
    header = LOG_COLUMNS
    if log.exists() and log.stat().st_size > 0:
        with log.open(newline="", encoding="utf-8") as f:
            first = next(csv.reader(f), None)
        if first:
            header = first
    row = {"utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
           "env": env, "mac": mac, "device_id": dev_id, "source": source}

    try:
        new = not log.exists() or log.stat().st_size == 0
        with log.open("a", newline="", encoding="utf-8") as f:
            w = csv.writer(f)
            if new:
                w.writerow(header)
            w.writerow([row.get(c, "") for c in header])
    except OSError as e:
        die(f"FAILED to write the provisioning record {log} ({e}).\n"
            f"       THE BOARD IS ALREADY FLASHED. Record it by hand, now:\n"
            f"         {row['utc']},{env},{mac},{dev_id},{source}")

    # Read back. A run that cannot prove its row exists does not exit 0.
    try:
        with log.open(newline="", encoding="utf-8") as f:
            landed = any((r.get("device_id") or "").strip() == dev_id
                         for r in csv.DictReader(f))
    except OSError as e:
        die(f"wrote the record but could not read {log} back ({e}) -- treat as unrecorded.")
    if not landed:
        die(f"the provisioning row for {dev_id} is NOT in {log} after writing it.\n"
            f"       THE BOARD IS ALREADY FLASHED. Record it by hand, now:\n"
            f"         {row['utc']},{env},{mac},{dev_id},{source}")


def main() -> None:
    ap = argparse.ArgumentParser(description="Provision one board with a per-device key.")
    ap.add_argument("--env", required=True, help="PlatformIO env, e.g. blipscope-s3-128-cloud")
    ap.add_argument("--port", help="serial port (required: a provisioning script never picks a board itself)")
    ap.add_argument("--cloud-url", help="also bake this into NVS as cloud-url")
    ap.add_argument("--verify-url", required=True, help="the Worker to mint from and verify against")
    ap.add_argument("--token-file", help="the bench's PROVISION_TOKEN (default: provision_one.DEFAULT_TOKEN_FILE)")
    ap.add_argument("--skip-app", action="store_true", help="flash NVS only (app already present)")
    ap.add_argument("--skip-nvs", action="store_true", help="do NOT touch NVS (preserves Wi-Fi)")
    ap.add_argument("--dry-run", action="store_true", help="compute and report; flash nothing")
    ap.add_argument("--log", default=str(REPO / "provisioned.csv"), help="append a record here")
    args = ap.parse_args()
    # The bench-board guard, before anything else runs. Auto-detecting a port is how
    # a bench board gets provisioned; a missing or unusable registry stops here too.
    if not args.port:
        die(bench_refusal(None))
    require_bench_list()

    # Imported here, not at the top: provision_one imports THIS module.
    import importlib.util as _ilu
    _s = _ilu.spec_from_file_location("provision_one", Path(__file__).parent / "provision_one.py")
    po = _ilu.module_from_spec(_s)
    _s.loader.exec_module(po)
    token_file = args.token_file or str(po.DEFAULT_TOKEN_FILE)
    token = po.read_token(token_file)
    print(f"provision token present: {token is not None}")   # a boolean, never the value
    if not token and not args.dry_run:
        die(f"no provisioning token at {token_file} -- set it once from the password manager")

    # Before anything touches hardware. --dry-run flashes nothing and so has no
    # record to keep, but every other path must be able to write one.
    if not args.dry_run:
        log_preflight(Path(args.log))

    print(f"\n=== provisioning [{args.env}] ===")
    salt = salt_from_sources(args.env)
    nvs_offset, nvs_size = nvs_geometry(args.env)
    esptool_cmd, dashed = find_esptool()

    mac = read_mac(esptool_cmd, dashed, args.port)
    # (c): the MAC the chip just gave, before it is printed, minted or written.
    why = bench_refusal(args.port, mac)
    if why:
        die(why)
    dev_id = device_id(mac, salt)
    print(f"  MAC        {mac}")
    print(f"  deviceId   {dev_id}          (salt {salt!r})")

    if args.dry_run:
        # No mint on a dry run: it would spend one of the day's capped mints.
        print("\n  dry run: nothing minted, nothing flashed\n")
        return
    try:
        minted_id, key = po.mint(args.verify_url, token, mac)
    except po.MintError as e:
        die(str(e))
    if minted_id != dev_id:
        die("the Worker's device id differs from this firmware's -- salt drift; nothing written")
    print(f"  deviceKey  minted by the Worker (not logged)")

    if not args.skip_app:
        print("\n  flashing app ...")
        r = subprocess.run([pio_exe(), "run", "-e", args.env, "-t", "upload"]
                           + (["--upload-port", args.port] if args.port else []),
                           cwd=REPO)
        if r.returncode != 0:
            die("app upload failed")

    if not args.skip_nvs:
        print("\n  building + flashing NVS (ERASES Wi-Fi and all device config) ...")
        with tempfile.TemporaryDirectory() as td:
            nvs_bin = build_nvs(key, args.cloud_url, Path(td), nvs_size)
            cmd = esptool_cmd + (["--port", args.port] if args.port else []) \
                + ["write-flash" if dashed else "write_flash", nvs_offset, str(nvs_bin)]
            r = subprocess.run(cmd)
            if r.returncode != 0:
                die("NVS flash failed")

    if args.verify_url:
        # Verifies the key end to end: the Worker that minted it must accept it.
        import urllib.request
        # UA matters: Cloudflare 403s the default Python-urllib one at the edge,
        # which is indistinguishable from a rejected key unless you know.
        req = urllib.request.Request(
            args.verify_url.rstrip("/") + "/v1/config",
            headers={"X-Blip-Key": key, "X-Blip-Device": dev_id, "X-Blip-Model": "s3-128",
                     "User-Agent": "Blipscope-Provisioner/1"})
        try:
            code = urllib.request.urlopen(req, timeout=30).status
        except Exception as e:
            code = getattr(e, "code", 0)
        print(f"\n  verify {args.verify_url}: HTTP {code}"
              + ("  OK - key accepted" if code == 200 else "  *** KEY REJECTED ***"))
        if code != 200:
            die("minted key was rejected -- the verify URL is not the Worker that minted it")

    # Provisioning record. deviceId only: the Worker can re-mint the key, so there
    # is no reason to persist it and every reason not to. append_log
    # reads the row back and die()s if it is not there, so reaching the next line
    # means the record exists -- which is what "DONE" is now allowed to claim.
    append_log(Path(args.log), args.env, mac, dev_id)
    print(f"\n  logged to {args.log}")
    print("  DONE\n")


if __name__ == "__main__":
    main()
