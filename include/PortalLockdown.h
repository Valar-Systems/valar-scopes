#pragma once

// PortalLockdown -- the setup network's routes that nobody in Wi-Fi range may use.
//
// THE DEFECT (fe 2026-12-20, v21; REG_SETUP_MENU). The setup network is OPEN: anyone in range of a unit sitting in setup
// can join it. WiFiManager 2.0.17 registers its firmware-upload form (/update), the upload itself (POST /u), "Erase WiFi
// config" (/erase), the chip-information page (/info, which also prints the MACs) and a reboot (/restart) on EVERY
// portal start, unconditionally (WiFiManager.cpp:644-659). So a stranger in range could flash a firmware image of their
// own onto a unit that was waiting for its owner's password.
//
// WHY A MENU CHANGE ALONE FIXES NOTHING. setMenu() and setShowInfoErase/Update() change only which BUTTONS the pages
// draw (getMenuOut, handleInfo). No handler reads the menu, so every route above still answers a typed URL.
//
// WHY THE EXISTING MIDDLEWARE CANNOT STOP AN UPLOAD. The core parses the whole request, the upload's chunks included,
// before any middleware runs: _parseRequest picks the handler (Parsing.cpp:132-137) and feeds it the chunks
// (:359/:504/:543/:622), and only then does handleClient run the middleware chain (WebServer.cpp:450-458). By the time
// a middleware sees POST /u, the library has already called Update.end(true).
//
// WHAT DOES. The core keeps handlers in registration order and takes the FIRST one that matches (WebServer.cpp:378-386,
// Parsing.cpp:132-137), and WiFiManager runs its web-server callback BEFORE it registers its own routes
// (WiFiManager.cpp:634-639). So WiFiManagerHelpers::TimePortalRequests registers a 404 for each path below inside that
// callback. Registered with NO upload function, the handler's canUpload() is false, so not one upload byte reaches the
// library. The middleware also returns early for these paths, ahead of the P4's /erase hook.
//
// Exact, case-sensitive matching, on purpose: the core's own route match is exact, so "/update/" or "/UPDATE" never
// reached the library's handler either. A prefix or case-folded match here would refuse paths nobody serves, and would
// hide a change in what the library registers.
//
// Pure: no Arduino include, so test/host/test_portal_lockdown.cpp compiles it as it ships.

#include <cstddef>
#include <cstring>

namespace portallock {

/// The routes refused on the setup network (fe's Q2 ruling (a), 2026-12-20). /exit stays: it is how the portal leaves
/// setup, and refusing it could strand the portal.
constexpr const char* kRefused[] = { "/update", "/u", "/erase", "/info", "/restart" };
constexpr size_t kRefusedCount = sizeof(kRefused) / sizeof(kRefused[0]);

/// True when `path` is exactly one of kRefused. nullptr is never refused (there is no path to answer).
inline bool Refused(const char* path)
{
    if (path == nullptr) return false;
    for (size_t i = 0; i < kRefusedCount; ++i)
        if (std::strcmp(path, kRefused[i]) == 0) return true;
    return false;
}

}  // namespace portallock
