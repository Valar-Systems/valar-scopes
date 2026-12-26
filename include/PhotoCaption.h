#pragma once
// The caption for a library photo: "stock photo: B739" on the photo page, "stock photo" on the details page, whose own
// rows name the type. Both pages ask Shows() and take the words from here, so they can't drift apart.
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

constexpr const char* PLAIN = "stock photo";   // the details page; on the photo page, no type in the address or no room
constexpr int SIZE = 20;                       // "stock photo: B739" is 17 letters and the end

/**
 * Whether a card says its photo is a stock photo: only a library photo (the server's pk "type") of a known type. An
 * aircraft's own photo is never captioned. Nor is Santa's: his card has no type code, and the picture is of him. The
 * library is looked up by the type, so a library photo always has one.
 */
inline bool Shows(bool representative, const char* typeCode)
{
    return representative && typeCode && *typeCode;
}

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
