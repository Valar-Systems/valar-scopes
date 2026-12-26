#!/usr/bin/env python3
"""provision-batch.py -- burn a whole batch: N boards at once, each with its own key.

WHY THIS EXISTS. scripts/provision-device.py does one board correctly; fifty of
them one at a time is an hour of plugging, waiting, and unplugging. The slow part
is not the tooling, it is that a single board is idle for most of its ~60 s while
esptool talks to it. Run eight at once on a powered hub and the batch is ~10 min,
and you touch the bench 7 times instead of 50.

    python scripts/provision-batch.py --env blipscope-s3-128 \
        --verify-url https://scopes.valarsystems.com --count 50

Plug in a hub-full, walk away, come back, swap them out. It keeps watching for
newly-attached boards until --count is reached (or Ctrl-C).

HOW IT DIFFERS FROM THE SINGLE-BOARD SCRIPT (both matter at batch scale):

  * ONE build, up front. The per-board path never invokes `pio` -- eight
    concurrent `pio run -t upload` would race on the same .pio/build directory.
    We build once, then drive esptool directly.

  * TWO esptool calls per board, in this order and no other:
        write_flash 0x0     firmware.factory.bin
        write_flash <nvs>   <that board's nvs.bin>
    The factory image spans 0x0..end-of-app, so it CONTAINS the NVS region and
    blanks it with 0xFF gap fill -- the key must therefore be written after it.
    They cannot be combined into one call: esptool 5 rejects overlapping regions.
    NVS offset and size come from the env's partition table, never hardcoded.

  * IDEMPOTENT BY MAC, not by port. COM numbers are recycled the moment you
    unplug, so port identity means nothing here. A board whose MAC is already in
    provisioned.csv is recognised and skipped, which makes "did I already do this
    one?" a question you never have to answer.

  * FAILURE-ISOLATED. One board that won't talk fails alone; the other seven
    finish. Failures are listed again at the end so nothing is lost in scrollback.

KEYS ARE MINTED BY THE WORKER (docs/provisioning-mint.md). Nobody on the bench
holds DEVICE_KEY_SECRET and nothing here reads it; the bench's PROVISION_TOKEN is
read from a file (--token-file) and never printed.

!! Every board is fully erased and re-provisioned: this writes the factory image,
   so any existing Wi-Fi credentials and config are gone. That is correct for
   factory boards and wrong for a configured bench board.

!! Stop the bench serial capture first (scripts/bench-capture.ps1). It reattaches
   to any ESP32-S3 it finds and will fight this for the port.
"""
from __future__ import annotations

import argparse
import csv
import importlib.util
import os
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timezone
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent

# Reuse the single-board script's logic rather than restating it. The salt
# parsing, id derivation and key derivation MUST stay bit-identical to the
# firmware's -- a second copy that drifts would mint keys for ids no device ever
# produces, and it would only surface after the boards had shipped.
_spec = importlib.util.spec_from_file_location(
    "provision_device", Path(__file__).parent / "provision-device.py")
pd = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(pd)
# The per-board step (NVS key -> proof it is on the board -> --verify-url) lives in
# provision_one.py, and this calls the same function valar-flasher's bench mode
# does. One copy, for the same reason as above.
_spec1 = importlib.util.spec_from_file_location("provision_one", Path(__file__).parent / "provision_one.py")
po = importlib.util.module_from_spec(_spec1)
_spec1.loader.exec_module(po)

FACTORY_OFFSET = "0x0"
# NVS offset/size come from the env's partition table at run time (see
# provision-device.nvs_geometry): this SKU moved to an 84 KB nvs, and a hardcoded
# 0x5000 would leave 64 KB of the partition holding whatever was there before.

print_lock = threading.Lock()


def say(msg: str) -> None:
    """Serialised print. Eight workers writing at once otherwise interleave
    mid-line and the log becomes unreadable exactly when something goes wrong."""
    with print_lock:
        print(msg, flush=True)


def factory_image(env: str) -> Path:
    """The merged bootloader+partitions+app image, built by the platform as
    `firmware.factory.bin`. We flash this rather than the OTA `firmware.bin`:
    the OTA image is app-only, and writing it at 0x0 yields a board with no
    bootloader that looks bricked."""
    p = REPO / ".pio" / "build" / env / "firmware.factory.bin"
    if not p.exists():
        pd.die(f"{p} not found -- the build did not produce a merged factory image")
    return p


def build_once(env: str) -> None:
    say(f"  building {env} (once, for the whole batch) ...")
    r = subprocess.run([pd.pio_exe(), "run", "-e", env], cwd=REPO)
    if r.returncode != 0:
        pd.die("build failed")


_discovery_complained = False


def list_esp_ports() -> list[str]:
    """Attached Espressif USB devices. VID 303A covers the S3's native USB-CDC
    and USB-JTAG; a hub full of identical boards all present as 303A:1001.

    Discovery failures are REPORTED, once. This swallowed its exception silently
    and, with a bare "pio" that was not on PATH, presented as a watcher sitting
    at zero boards forever with no clue on stdout."""
    global _discovery_complained
    try:
        import json
        out = subprocess.run([pd.pio_exe(), "device", "list", "--json-output"],
                             capture_output=True, text=True, timeout=60).stdout
        return sorted(d["port"] for d in json.loads(out) if "303A" in (d.get("hwid") or "").upper())
    except Exception as e:
        if not _discovery_complained:
            _discovery_complained = True
            say(f"  !! port discovery failing ({type(e).__name__}: {e}) -- no boards will be seen")
        return []


_excluded: set[str] = set()


def bench_filter(ports: list[str]) -> list[str]:
    """Discovery sees EVERY Espressif board on this PC, bench boards included. Drop each
    port the bench-board guard refuses (pd.bench_refusal: one reader of one fact), with
    no waiting -- the watch loop must never stall on an unlisted port. Each refusal is
    said ONCE per port, and a port is forgotten when it leaves the list (as busy is)."""
    global _excluded
    keep, refused = [], {}
    for p in ports:
        why = pd.bench_refusal(p, wait=0)
        if why:
            refused[p] = why
        else:
            keep.append(p)
    _excluded &= set(refused)
    for p in sorted(set(refused) - _excluded):
        say(f"  [{p}] excluded: {refused[p]}")
    _excluded |= set(refused)
    return keep


def poll(busy: set[str]) -> list[str]:
    """One pass of the watch loop's discovery: the ports to submit now. `busy` follows the
    UNFILTERED port list, so a port in flight stays busy even in a poll where the guard
    refuses it (an unreadable registry refuses every port); only the ports to submit go
    through bench_filter. Otherwise a refused poll would drop a board in flight from busy,
    and the next poll would hand it to a second worker, whose read_mac resets it mid-write."""
    ports = set(list_esp_ports())
    busy &= ports
    new = bench_filter(sorted(ports - busy))
    busy |= set(new)
    return new


def already_done(log_path: Path) -> set[str]:
    """MACs already provisioned, from the manufacturing record. Survives restarts,
    so an interrupted batch resumes instead of re-burning what it finished."""
    done: set[str] = set()
    if log_path.exists():
        with log_path.open(newline="", encoding="utf-8") as f:
            for row in csv.DictReader(f):
                if row.get("mac"):
                    done.add(row["mac"].lower())
    return done


verify = po.verify  # kept importable under its old name


def provision_one(port: str, cfg, state) -> tuple[str, str, str]:
    """Returns (port, status, detail). Never raises: a board that fails must not
    take the batch down with it."""
    # (b) again, right before read_mac resets the chip: the port may have waited in the
    # queue, or its COM number been reused, since discovery screened it.
    why = pd.bench_refusal(port)
    if why:
        return port, "FAIL", why
    try:
        mac = pd.read_mac(cfg.esptool_cmd, cfg.dashed, port)
    except SystemExit:
        return port, "FAIL", "could not read MAC (bad cable, or hold BOOT + tap RESET)"
    except Exception as e:
        return port, "FAIL", f"could not read MAC: {e}"
    # (c): the MAC the chip just gave, before it is printed, and before the factory
    # write and the mint.
    why = pd.bench_refusal(port, mac)
    if why:
        return port, "FAIL", why

    with state.lock:
        if mac in state.done and not cfg.force:
            return port, "SKIP", f"{mac} already provisioned (--force to redo)"
        if mac in state.inflight:
            return port, "SKIP", f"{mac} already in flight"
        state.inflight.add(mac)

    try:
        dev_id = pd.device_id(mac, cfg.salt)
        say(f"  [{port}] {mac} -> {dev_id}  flashing ...")

        if cfg.dry_run:
            return port, "DRY", f"{mac} -> {dev_id} (nothing flashed)"

        # TWO writes, factory FIRST then NVS -- not one call with both offsets.
        # The factory image spans 0x0..end-of-app, which contains the NVS
        # region, and esptool 5 rejects overlapping regions within a single
        # write_flash. Order is load-bearing: the factory image blanks NVS
        # (0xFF gap fill), so the key must be written after it, not before.
        write = "write-flash" if cfg.dashed else "write_flash"
        cmd = cfg.esptool_cmd + ["--port", port, "--baud", str(cfg.baud),
                                 write, FACTORY_OFFSET, str(cfg.image)]
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
        if r.returncode != 0:
            tail = (r.stdout + r.stderr).strip().splitlines()[-3:]
            return port, "FAIL", f"{mac}: factory write failed -- " + " / ".join(tail)

        # The full esptool output per board, as provision_one's CLI keeps it: Step 4's
        # diagnosis needed the write's output and only three lines had survived.
        log_file = REPO / "provision-logs" / (
            f"{datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%SZ')}-{mac.replace(':', '')}.log")
        status, dev_id, detail = po.provision(
            port, mac, esptool_cmd=cfg.esptool_cmd, dashed=cfg.dashed, baud=cfg.baud,
            salt=cfg.salt, mint_fn=cfg.mint_fn, nvs_offset=cfg.nvs_offset, nvs_size=cfg.nvs_size,
            cloud_url=cfg.cloud_url, verify_url=cfg.verify_url, log_file=log_file)
        if status != "OK":
            return port, "FAIL", detail

        with state.lock:
            state.done.add(mac)
            # One implementation of the record write, shared with the single-board
            # script -- it manages the header, matches the file's column width and
            # reads the row back. A second copy here would be the one that goes
            # stale, which is the same reason the pre-commit hook and the CI check
            # share an allowlist file instead of each keeping a list.
            pd.append_log(cfg.log, cfg.env, mac, dev_id)
            n = len(state.done) - state.preexisting
        return port, "OK", f"{mac} -> {dev_id}   [{n}" + (f"/{cfg.count}]" if cfg.count else "]")
    except Exception as e:
        return port, "FAIL", f"{mac}: {e}"
    finally:
        with state.lock:
            state.inflight.discard(mac)


class State:
    def __init__(self, done: set[str]):
        self.lock = threading.Lock()
        self.done = done
        self.inflight: set[str] = set()
        self.preexisting = len(done)


def main() -> None:
    ap = argparse.ArgumentParser(description="Provision a batch of boards in parallel.")
    ap.add_argument("--env", required=True, help="PlatformIO env, e.g. blipscope-s3-128 (the release env; there is no -prodburn)")
    ap.add_argument("--jobs", type=int, default=0, help="boards in parallel (default: however many are attached, max 8)")
    ap.add_argument("--count", type=int, default=0, help="stop after this many NEW boards")
    ap.add_argument("--verify-url", required=True, help="the Worker to mint from and verify against")
    ap.add_argument("--token-file", default=str(po.DEFAULT_TOKEN_FILE), help="the bench's PROVISION_TOKEN (file)")
    ap.add_argument("--cloud-url", help="also bake this into NVS as cloud-url")
    ap.add_argument("--baud", type=int, default=921600)
    ap.add_argument("--once", action="store_true", help="do what's attached now, then exit (no watching)")
    # Rework/RMA: re-provision a board that is already in the record. Not the
    # default, because the skip is what makes a re-plugged board safe to ignore
    # during a batch -- and re-provisioning ERASES the board's config and Wi-Fi.
    ap.add_argument("--force", action="store_true", help="re-provision boards already in the log")
    ap.add_argument("--dry-run", action="store_true", help="compute and report; flash nothing")
    ap.add_argument("--skip-build", action="store_true", help="reuse the existing build")
    ap.add_argument("--log", default=str(REPO / "provisioned.csv"))
    args = ap.parse_args()

    token = po.read_token(args.token_file)
    print(f"provision token present: {token is not None}")   # a boolean, never the value
    if not token:
        pd.die(f"no provisioning token at {args.token_file} -- set it once from the password manager")
    pd.require_bench_list()   # the bench-board guard's list must be usable before any board is seen

    print(f"\n=== batch provisioning [{args.env}] ===")
    salt = pd.salt_from_sources(args.env)
    nvs_offset, nvs_size = pd.nvs_geometry(args.env)
    esptool_cmd, dashed = pd.find_esptool()   # once: it mutates PYTHONPATH
    if not args.skip_build and not args.dry_run:
        build_once(args.env)

    class Cfg: pass
    cfg = Cfg()
    cfg.env, cfg.salt = args.env, salt
    cfg.mint_fn = lambda mac: po.mint(args.verify_url, token, mac)
    cfg.esptool_cmd, cfg.dashed, cfg.baud = esptool_cmd, dashed, args.baud
    cfg.nvs_offset, cfg.nvs_size = nvs_offset, nvs_size
    cfg.image = factory_image(args.env) if not args.dry_run else None
    cfg.verify_url, cfg.cloud_url = args.verify_url, args.cloud_url
    cfg.count, cfg.dry_run, cfg.force = args.count, args.dry_run, args.force
    cfg.log = Path(args.log)
    # Before the build, and long before any board is written to. At batch scale
    # this is the difference between finding out now and finding out on board 50.
    pd.log_preflight(cfg.log)

    done = already_done(cfg.log)
    state = State(done)
    if done:
        print(f"  {len(done)} board(s) already in {cfg.log.name} -- they will be skipped if re-plugged")

    failures: list[str] = []
    busy: set[str] = set()
    # Sized for the hub, NOT for what happens to be plugged in right now: the
    # normal flow is to start this and THEN load the hub, so sizing from the
    # current port count would pin the whole batch at one-at-a-time.
    jobs = args.jobs or 8
    print(f"  up to {jobs} board(s) in parallel; "
          + ("single pass" if args.once else "watching for boards -- Ctrl-C when done") + "\n")

    try:
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            futures = {}
            while True:
                # A vanished port frees its slot: COM numbers are recycled, so the
                # next board to appear there must be read fresh, not assumed done.
                # Bench boards are never submitted (poll -> bench_filter).
                new = poll(busy)
                for port in new:
                    futures[pool.submit(provision_one, port, cfg, state)] = port

                for fut in [f for f in futures if f.done()]:
                    port = futures.pop(fut)
                    p, status, detail = fut.result()
                    say(f"  [{p}] {status}  {detail}")
                    if status == "FAIL":
                        failures.append(f"[{p}] {detail}")
                    # Leave the port in `busy` until it is physically unplugged,
                    # otherwise a finished board sitting on the hub is re-flashed
                    # in a loop.

                newly = len(state.done) - state.preexisting
                if cfg.count and newly >= cfg.count:
                    say(f"\n  reached --count {cfg.count}")
                    break
                if args.once and not futures and not new:
                    break
                time.sleep(2)
    except KeyboardInterrupt:
        print("\n  stopping (letting in-flight boards finish) ...")

    newly = len(state.done) - state.preexisting
    print(f"\n=== batch complete: {newly} newly provisioned, {len(failures)} failed ===")
    for f in failures:
        print(f"  FAILED  {f}")
    print(f"  record: {cfg.log}\n")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
