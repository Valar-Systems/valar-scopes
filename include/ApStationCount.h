// ApStationCount -- how many phones are on the setup network, counted from the
// radio's own events (REG-P4-STALIST, fix b3).
//
// On a P4, asking the C6 for its station list is an RPC, and when the C6 does not
// answer, ESP-Hosted's wrapper dereferences a NULL response (rpc_wrap.c:1866). The
// 4-inch crashed three times on it in one rehearsal (reh4b, 2026-12-05): twice via
// our setup-screen watcher, once via WiFiManager's own portal-timeout check. The
// C6 PUSHES connect/disconnect events to the host, so counting them asks nothing.
//
// Pure: no Arduino. src/ApStaListWrap.cpp feeds it from the Wi-Fi events and
// answers esp_wifi_ap_get_sta_list() from it, on the P4 only.
//
// RESIDUAL RISK, stated: a lost DISCONNECTED event leaves the count high (the QR
// stays off, a timed portal stays open); a lost CONNECTED leaves it low. Reset()
// at every portal start bounds either to one portal.

#ifndef BLIPSCOPE_AP_STATION_COUNT_H
#define BLIPSCOPE_AP_STATION_COUNT_H

#include <atomic>

namespace apsta
{
    class Counter
    {
      public:
        void Connected() { n_.fetch_add(1); }
        /// Never below zero: a disconnect with nobody counted is a lost connect
        /// event, and a negative count would read as "nobody" for the next phone.
        void Disconnected()
        {
            int v = n_.load();
            while (v > 0 && !n_.compare_exchange_weak(v, v - 1)) {}
        }
        void Reset() { n_.store(0); }
        int Count() const { return n_.load(); }

      private:
        std::atomic<int> n_{0};
    };
}

#endif  // BLIPSCOPE_AP_STATION_COUNT_H
