#pragma once
// HighlightAirlines: the 48 airline boxes of "Color these aircraft" (HIGHLIGHT_FINAL a6), as ONE table.
//
// Every US airline with at least 10,000 departures in the latest 12 months of the US DOT's flight data, under the
// three-letter code the FAA's operator list gives it, in order of departures. A box colors flights whose callsign
// starts with its code. No airline is added or removed by hand: the rule chose them.
//
// THE NAMES: the DOT name's "doing business as" name where it has one, else the DOT name without its legal suffix,
// checked by hand (13 changed, each with a reason, on the owner's sheet), then the owner's word of 17 Dec (RYA, LYM
// and the sentence under the box changed). A name changes here and nowhere else.
//
// One table, two readers, so they cannot disagree: the settings page's markup, HL_AIRLINES(HL_BOX_HTML), a string
// literal built at compile time (serving the page allocates nothing per box), and the code that ticks a box and
// fills the custom box, HL_AIRLINES(HL_CODE). test/host/test_highlight_page.cpp checks the table (A1-A5).
//
// A label may not hold " \ % < > or &: the page carries it unescaped, and % starts a placeholder.

#define HL_AIRLINES(X) \
    X("SWA", "Southwest Airlines") \
    X("AAL", "American Airlines") \
    X("DAL", "Delta Air Lines") \
    X("UAL", "United Airlines") \
    X("SKW", "SkyWest Airlines") \
    X("RPA", "Republic Airways") \
    X("ENY", "Envoy Air") \
    X("ASA", "Alaska Airlines") \
    X("JBU", "JetBlue Airways") \
    X("EDV", "Endeavor Air") \
    X("JIA", "PSA Airlines") \
    X("FDX", "FedEx") \
    X("FFT", "Frontier Airlines") \
    X("UPS", "UPS") \
    X("PDT", "Piedmont Airlines") \
    X("AAY", "Allegiant Air") \
    X("NKS", "Spirit Airlines") \
    X("QXE", "Horizon Air") \
    X("GUN", "Grant Aviation") \
    X("KAP", "Cape Air") \
    X("GJS", "GoJet Airlines") \
    X("UCA", "CommuteAir") \
    X("ASH", "Mesa Airlines") \
    X("MXY", "Breeze Airways") \
    X("SCX", "Sun Country Airlines") \
    X("MHO", "Mokulele Airlines") \
    X("TUD", "Yute Commuter Service") \
    X("JSX", "JSX") \
    X("BRG", "Bering Air") \
    X("ATN", "Air Transport International") \
    X("VTE", "Contour Airlines") \
    X("HAL", "Hawaiian Airlines") \
    X("GTI", "Atlas Air") \
    X("WRF", "Wright Air Service") \
    X("KEN", "Kenmore Air") \
    X("ABX", "ABX Air") \
    X("RYA", "Ryan Air (Alaska)") \
    X("VXP", "Avelo Airlines") \
    X("LYM", "Denver Air Connection (Key Lime Air)") \
    X("GPD", "Tradewind Aviation") \
    X("GXA", "GlobalX") \
    X("CFS", "Empire Airlines") \
    X("AER", "Alaska Central Express") \
    X("STT", "Lanai Air (Western Aircraft)") \
    X("FTO", "Tropic Ocean Airways") \
    X("VTS", "Everts Air") \
    X("AJT", "Amerijet International") \
    X("BBQ", "Eastern Air Express") \

// One checkbox. The value is the code; %HLA_<code>% is answered "checked" or "" when the page is served.
#define HL_BOX_HTML(code, label) \
    "<label class=\"check\"><input name=\"hl-a\" type=\"checkbox\" value=\"" code "\" %HLA_" code "%><span>" label \
    "</span></label>"

// The codes alone, for an array: const char* const codes[] = { HL_AIRLINES(HL_CODE) };
#define HL_CODE(code, label) code,
