#pragma once
#include <string>

// Host render: the fixture scene. SYNTHETIC and deterministic, adapted from the web renderer's retired compiled-in
// scene (tools/web-renderer/web/web_scene.cpp). The centre is not written here: the harness takes it from the
// firmware's own baked airport table (include/Airports.h) by IATA code, so the scene sits on a public airport and
// this file holds no position at all -- every aircraft is an offset in km from that centre.
namespace scene {
void SetCentre(double lat, double lon);
// Multiplies every distance in the scene (track offsets, along-track starts, the disc) by k; speeds are unchanged.
// 1 unless the harness is run with default-range (host_main.cpp).
void SetScale(double k);
// The /blips body the Worker would serve at this moment ({"v":1,"t":..,"a":[[...]]}).
std::string Blips(long nowEpoch, double nowSec);
// The /enrich/<hex> body for one of the scene's aircraft; false for any other hex.
bool Enrich(const std::string& hex, std::string& out);
}
