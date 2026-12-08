// THE SHARP LAYER'S GUARD, in a translation unit of its own (REG-SHARP-LAYER Correction 20).
//
// include/UiScale.h static_asserts that SHARP_SCALE is this panel's SCREEN_SIZE / 240, so a 480 env that forgets
// -DSHARP_SCALE=2 does not compile. At SHARP_SCALE 1 the drawing code includes UiScale.h no longer -- only its macros, from
// UiScaleMacros.h, so the 1.28 compiles today's source token for token (Correction 19) -- and nothing else would run
// the assert. This file is where it runs in every env whose build_src_filter starts from +<*>.
//
// It should emit no code: at 1 UiScale.h holds only declarations, constexpr functions and the assert. What checks
// that, and that the guard fires: the 1.28 built with this file present, compared with the base image outside its
// three stamped regions; and the 2.1 built with its -DSHARP_SCALE=2 removed, which must not compile, while without this
// file it does (REG-SHARP-LAYER Correction 20). This comment is not the proof.

#include "Layout.h"
#include "UiScale.h"
