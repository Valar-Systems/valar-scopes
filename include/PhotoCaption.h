#pragma once
// The photo page's caption for a library photo: "stock photo: B739".
//
// WHY IT NAMES THE TYPE. The library holds one photo per type of plane, and a photo of an airliner shows some airline's
// paint. An Alaska flight whose card shows a Delta jet reads as a mistake. Naming the type says what the picture is of.
//
// THE PICTURE'S TYPE, NOT THE PLANE'S. A few variants borrow another type's photo (TYPE_PHOTO_ALIAS in proxy/src/photos.ts:
// a C82S shows the C182's). The caption is about the picture, so it's read from the picture's own address, which the server
// builds as ".../photo/photo:<TYPE>-<8 hex digits>" (deriveBlobKey in proxy/src/photolicense.ts).
//
// Pure C++11 with no Arduino, LovyanGFX or ESP-IDF, so test/host/run.sh's include gate holds.
#include <cstdio>
#include <cstring>

namespace photocaption {

constexpr const char* PLAIN = "stock photo";   // no type in the address, or no room for it
constexpr int SIZE = 20;                       // "stock photo: B739" is 17 letters and the end

/** "stock photo: <TYPE>" for a library photo's address, or PLAIN when it names no type. */
inline void Write(char (&out)[SIZE], const char* url)
{
    snprintf(out, sizeof out, "%s", PLAIN);
    const char* key = url ? strstr(url, "photo:") : nullptr;
    if (!key)
        return;
    key += 6;
    int n = 0;   // an ICAO type code: 2 to 4 of A-Z and 0-9, then the "-" before the hash
    while ((key[n] >= 'A' && key[n] <= 'Z') || (key[n] >= '0' && key[n] <= '9'))
        ++n;
    if (n < 2 || n > 4 || key[n] != '-')
        return;
    snprintf(out, sizeof out, "%s: %.*s", PLAIN, n, key);
}

} // namespace photocaption
