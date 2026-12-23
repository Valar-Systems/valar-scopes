#pragma once
#include <Arduino.h>

// Escape a user-sourced value before it is echoed into the config page. Without
// this a stored value containing ' " < > & either shreds the form on the next
// load (a legit apostrophe in a watchlist/URL/username terminates the attribute)
// or plants stored XSS that runs in the owner's browser on the device origin.
// Applied to every free-text value returned by the template callbacks. Escaping
// the toggle/enum/number defaults ("true"/"km"/"255") is a harmless no-op.
inline String HtmlEscape(const String& in)
{
    String out;
    out.reserve(in.length());
    for (size_t i = 0; i < in.length(); ++i) {
        const char c = in[i];
        switch (c) {
            case '&': out += "&amp;";  break;
            case '<': out += "&lt;";   break;
            case '>': out += "&gt;";   break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default:  out += c;
        }
    }
    return out;
}
