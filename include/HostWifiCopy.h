// HostWifiCopy -- the P4 keeps its own copy of the Wi-Fi credentials (REG-WIFI-HOST).
//
// ===========================================================================
// WHY A P4 NEEDS THIS AND AN S3 DOES NOT
//
// On an S3 the radio is on the same chip, and the SDK's own store keeps the
// credentials across a restart. Four paths read that store and nothing else:
// the portal-timeout arming in ConfigureWiFiManager (the power-cut self-heal),
// TryFastJoin, WiFiManager's autoConnect, and through them the setup screen.
//
// On a P4 the radio is a C6 behind ESP-Hosted, and the store is EMPTY after
// every restart and every power-up. Not flaky -- our own core asks for it:
// framework-arduinoespressif32 WiFiGeneric.cpp, under
// CONFIG_ESP_WIFI_REMOTE_ENABLED, sets `cfg.nvs_enable = false; persistent =
// false;` and then esp_wifi_set_storage(WIFI_STORAGE_RAM), and the sdkconfig
// has CONFIG_ESP_HOSTED_SLAVE_RESET_ON_EVERY_HOST_BOOTUP=y. RAM-only storage on
// a chip that is reset whenever the P4 boots. A C6 firmware update would not
// change that; the host asks for RAM whatever the slave runs.
//
// So the property every reader assumes -- "the radio's stored config holds the
// credentials" -- is restored at ONE point, before any of them reads it: the
// copy in the P4's own NVS is written into the radio at boot (SeedRadio). After
// that line a P4 is indistinguishable from an S3 to all four. Patching each
// reader instead would be four fixes with a fifth missed.
//
// AND THE SEED IS NOT ENOUGH ON ITS OWN (REG-P4-STALIST, found on the board in
// reh4b, 2026-12-05). WiFiManager's autoConnect re-initialises the Wi-Fi driver,
// and on a P4 ANY driver re-init wipes the C6's RAM-only config -- a restart is
// not the only thing that forgets. The seed arms the portal timeout correctly and
// is then gone before the join. So the copy is also handed to WiFiManager itself
// (PreloadPair -> wm.preloadWiFi), whose autoConnect joins with a pair held in its
// own memory after its re-init. The host test's fake radio forgets on a re-init
// too; it modelled a restart only before, and passed while the board failed.
//
// ---------------------------------------------------------------------------
// THIS FILE IS THE PURE CORE: no Arduino, no ESP-IDF. The radio and the store
// are injected, so test/host/test_host_wifi_copy.cpp can model a radio that
// forgets at every restart. The ESP adapter is HostWifiCopyEsp.h.
//
// NOTHING HERE PRINTS. Name() returns constant tokens; neither the network name
// nor the password can reach a log through this file, and the host test
// asserts it with planted values.
// ===========================================================================

#ifndef BLIPSCOPE_HOST_WIFI_COPY_H
#define BLIPSCOPE_HOST_WIFI_COPY_H

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace hostwifi
{
    // The radio's own limits: wifi_sta_config_t holds uint8_t ssid[32] and
    // uint8_t password[64]. A 32-byte name fills its array with no NUL.
    constexpr std::size_t SSID_MAX = 32;
    constexpr std::size_t PASS_MAX = 64;

    struct Pair
    {
        char ssid[SSID_MAX + 1] = {};
        char pass[PASS_MAX + 1] = {};
        bool Empty() const { return ssid[0] == '\0'; }
    };

    /// From the radio's fixed arrays, which need not be NUL-terminated at full length.
    inline void FromRaw(const uint8_t* ssid, std::size_t ssidCap, const uint8_t* pass, std::size_t passCap,
                        Pair& out)
    {
        out = Pair{};
        std::size_t n = 0;
        while (n < ssidCap && n < SSID_MAX && ssid[n]) { out.ssid[n] = static_cast<char>(ssid[n]); ++n; }
        n = 0;
        while (n < passCap && n < PASS_MAX && pass[n]) { out.pass[n] = static_cast<char>(pass[n]); ++n; }
    }

    /// From strings (the NVS copy). REFUSES a value that does not fit rather than
    /// truncating it: a truncated password is a wrong password with a plausible
    /// shape, and the join failure it causes would be blamed on the network.
    inline bool FromStrings(const char* ssid, const char* pass, Pair& out)
    {
        out = Pair{};
        if (!ssid || !pass) return false;
        const std::size_t ns = std::strlen(ssid), np = std::strlen(pass);
        if (ns > SSID_MAX || np > PASS_MAX) return false;
        std::memcpy(out.ssid, ssid, ns);
        std::memcpy(out.pass, pass, np);
        return true;
    }

    inline bool Same(const Pair& a, const Pair& b)
    {
        return std::strcmp(a.ssid, b.ssid) == 0 && std::strcmp(a.pass, b.pass) == 0;
    }

    /// The radio: on a P4 the C6 over ESP-Hosted. read() false = unreadable.
    struct Radio
    {
        void* ctx;
        bool (*read)(void* ctx, Pair& out);
        bool (*write)(void* ctx, const Pair& in);
    };

    /// The P4's own NVS. load() false = no copy.
    struct Store
    {
        void* ctx;
        bool (*load)(void* ctx, Pair& out);
        bool (*save)(void* ctx, const Pair& in);
    };

    enum class Seed : uint8_t { NotNeeded, NoCopy, Seeded, RadioUnreadable, WriteFailed };
    enum class Keep : uint8_t { Saved, Unchanged, RadioEmpty, RadioUnreadable, SaveFailed };

    /// AT BOOT, before anything reads the radio's stored config. Writes the copy
    /// into the radio only when the radio holds nothing: a radio that kept its
    /// network (an S3, or a P4 after some future change) is left alone.
    /// Unreadable -> no seed, the existing convention (cannot prove credentials
    /// -> behave as if there are none, the direction a customer can recover from).
    inline Seed SeedRadio(const Radio& radio, const Store& store)
    {
        Pair have;
        if (!radio.read(radio.ctx, have)) return Seed::RadioUnreadable;
        if (!have.Empty()) return Seed::NotNeeded;
        Pair copy;
        if (!store.load(store.ctx, copy) || copy.Empty()) return Seed::NoCopy;
        return radio.write(radio.ctx, copy) ? Seed::Seeded : Seed::WriteFailed;
    }

    /// AFTER A CONFIRMED JOIN, never at the portal's save callback: that fires
    /// before the join is tried, so its pair is unproven. Writes only when the
    /// pair changed, so an ordinary boot costs no flash wear, and never lets an
    /// empty radio overwrite a good copy.
    inline Keep KeepAfterJoin(const Radio& radio, const Store& store)
    {
        Pair joined;
        if (!radio.read(radio.ctx, joined)) return Keep::RadioUnreadable;
        if (joined.Empty()) return Keep::RadioEmpty;
        Pair copy;
        if (store.load(store.ctx, copy) && Same(copy, joined)) return Keep::Unchanged;
        return store.save(store.ctx, joined) ? Keep::Saved : Keep::SaveFailed;
    }

    enum class Preload : uint8_t { Handed, NoCopy };

    /// The pair for WiFiManager's preloadWiFi(), read from the STORE, never from
    /// the radio: by the time autoConnect joins, its own driver re-init has wiped
    /// whatever the radio held.
    inline Preload PreloadPair(const Store& store, Pair& out)
    {
        out = Pair{};
        if (!store.load(store.ctx, out) || out.Empty()) { out = Pair{}; return Preload::NoCopy; }
        return Preload::Handed;
    }

    /// Constant log tokens. Never a value.
    inline const char* Name(Preload p)
    {
        switch (p) {
            case Preload::Handed: return "handed to WiFiManager";
            case Preload::NoCopy: return "no copy to hand over";
        }
        return "?";
    }

    inline const char* Name(Seed s)
    {
        switch (s) {
            case Seed::NotNeeded:       return "not needed (the radio holds a network)";
            case Seed::NoCopy:          return "no copy";
            case Seed::Seeded:          return "seeded the radio";
            case Seed::RadioUnreadable: return "radio unreadable";
            case Seed::WriteFailed:     return "radio refused the write";
        }
        return "?";
    }

    inline const char* Name(Keep k)
    {
        switch (k) {
            case Keep::Saved:           return "saved";
            case Keep::Unchanged:       return "unchanged";
            case Keep::RadioEmpty:      return "radio empty after a join";
            case Keep::RadioUnreadable: return "radio unreadable";
            case Keep::SaveFailed:      return "save failed";
        }
        return "?";
    }
}

#endif  // BLIPSCOPE_HOST_WIFI_COPY_H
