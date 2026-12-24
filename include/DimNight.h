#pragma once
// Is it night, for the panel? (docs/no-location-dim.md). Pure, so test/host/test_dim_night.cpp can ask it.
//
// With no location saved, lat and lon parse to 0,0, and 0,0 is a real place: its night runs 10 AM to 10 PM Pacific in
// December. So no location is "not night", and the panel sits at the owner's own level. Not "no change", as DayNight.h
// answers: a unit already carrying the dimmed level would then stay dim. 0,0 saved on purpose is still a location.

namespace dimnight {

/// sunIsDown is asked only when a clock and a location make its answer mean something.
template <class SunFn>
inline bool IsNight(bool clockSet, bool haveLocation, SunFn sunIsDown)
{
    return clockSet && haveLocation && sunIsDown();
}

}  // namespace dimnight
