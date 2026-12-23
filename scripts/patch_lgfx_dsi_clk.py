"""Pre-build patch: let ESP-IDF choose the MIPI-DSI PHY clock source for the chip revision (the 4-inch, P4 envs only).

LovyanGFX 1.2.21's Bus_DSI::init (src/lgfx/v1/platforms/esp32p4/Bus_DSI.cpp) hard-sets

    bus_config.phy_clk_src = static_cast<typeof(bus_config.phy_clk_src)>(MIPI_DSI_PHY_CLK_SRC_DEFAULT);

and MIPI_DSI_PHY_CLK_SRC_DEFAULT is ..._PLLREF_CLK_SRC_DEFAULT_LEGACY = SOC_MOD_CLK_PLL_F20M: a source that exists only
below chip revision 3.0. On the ESP32-P4 v3.2 in the 4-inch the rev-3 HAL's PLL-reference switch has no case for it and
calls abort() at the first tft.init(): a boot loop, every ~1.2 s (REG-P4-THU NOTE 19; diagnosis in the 4-inch handoff,
runs/DIAG-R3-PRED.txt). esp_lcd_new_dsi_bus picks the right source for the revision it was built for (LEGACY below 3.0,
XTAL from 3.0) -- but only when phy_clk_src == 0. So this passes 0.

Runs on every build and is idempotent (.pio/ is gitignored, so the edit is re-applied after a fresh library install).
A patch that cannot apply fails the build (docs/prebuild-patches.md): neither the original line nor the patched line
present means LovyanGFX changed shape, and building on would ship the boot loop.
    python scripts/patch_lgfx_dsi_clk.py --selftest     the text rule on scratch strings, red first (no build)
"""
import os
import sys

TAG = "[patch_lgfx_dsi_clk]"
ORIGINAL = "bus_config.phy_clk_src = static_cast<typeof(bus_config.phy_clk_src)>(MIPI_DSI_PHY_CLK_SRC_DEFAULT);"
PATCHED = ("bus_config.phy_clk_src = static_cast<typeof(bus_config.phy_clk_src)>(0);"
           "  // p4 patch_lgfx_dsi_clk: 0 = esp_lcd chooses per chip revision")


def patch_text(text):
    """(new text, status): status is 'patched', 'already' or 'fatal'. The one rule, shared by the build and the selftest."""
    if PATCHED in text:
        return text, "already"
    if text.count(ORIGINAL) == 1:
        return text.replace(ORIGINAL, PATCHED, 1), "patched"
    return text, "fatal"


def _selftest():
    off = 0
    src = "  bus_config.num_data_lanes = _cfg.lane_num;\n    " + ORIGINAL + "\n    bus_config.lane_bit_rate_mbps = 1;\n"
    new, st = patch_text(src)
    diff = [(a, b) for a, b in zip(src.splitlines(), new.splitlines()) if a != b]
    for ok, what in [
        (st == "patched" and len(diff) == 1 and PATCHED in new and ORIGINAL not in new,
         "the original line -> patched, exactly one line differs"),
        (patch_text(new) == (new, "already"), "the patched text -> 'already', byte-identical"),
        (patch_text(src.replace(ORIGINAL, "bus_config.phy_clk_src = SOMETHING_ELSE;"))[1] == "fatal",
         "RED FIRST: the anchor gone -> fatal"),
        (patch_text(src + ORIGINAL)[1] == "fatal", "RED FIRST: the anchor twice -> fatal (never patch an ambiguous file)"),
    ]:
        off += not ok
        print(f"  {'ok ' if ok else 'OFF'} {what}")
    print(f"{TAG} selftest: 4 cases, {off} off")
    return 0 if off == 0 else 1


if __name__ == "__main__" and "--selftest" in sys.argv:
    sys.exit(_selftest())

Import("env")  # noqa: F821  (provided by PlatformIO's SCons environment)

sys.path.insert(0, os.path.join(env.subst("$PROJECT_DIR"), "scripts"))  # noqa: F821
import prebuild_patch  # noqa: E402  (the one rule for a missing file: docs/prebuild-patches.md)

SOURCE = prebuild_patch.target(env, TAG, "LovyanGFX", "src", "lgfx", "v1", "platforms", "esp32p4", "Bus_DSI.cpp")  # noqa: F821

if SOURCE is not None:
    with open(SOURCE, "r", encoding="utf-8", newline="") as fh:
        text = fh.read()
    new, status = patch_text(text)
    if status == "patched":
        with open(SOURCE, "w", encoding="utf-8", newline="") as fh:
            fh.write(new)
        with open(SOURCE, "r", encoding="utf-8", newline="") as fh:
            if patch_text(fh.read())[1] != "already":          # assert the edit applied, read back from disk
                print(f"{TAG} FATAL: wrote the patch but the file does not read back patched")
                env.Exit(1)  # noqa: F821
        print(f"{TAG} Bus_DSI.cpp now passes phy_clk_src = 0 (esp_lcd chooses per chip revision)")
    elif status == "already":
        print(f"{TAG} phy_clk_src already 0 in Bus_DSI.cpp; nothing to do")
    else:
        print(f"{TAG} FATAL: neither the original nor the patched phy_clk_src line is in Bus_DSI.cpp exactly once; "
              "LovyanGFX changed shape and the 4-inch would boot-loop again. Update this patch.")
        env.Exit(1)  # noqa: F821
