#pragma once

// The sharp layer's preprocessor half (REG-SHARP-LAYER Correction 19): SHARP_SCALE and the call-site macros, and
// NOTHING else -- no #include, no declaration. At SHARP_SCALE 1 it hands the compiler no token, so a translation unit
// that takes it is token for token the code it was before the layer. The rules, the static_assert that holds
// SHARP_SCALE to SCREEN_SIZE / 240, and the sharp members are in include/UiScale.h, which is included only above 1.

// The name is SHARP_SCALE, not UI_SCALE: option U (#877) declares variant::UI_SCALE in include/variants/Variant.h,
// and an object-like macro of that name would rewrite that declaration in every file that sees both.

#ifndef SHARP_SCALE
#define SHARP_SCALE 1
#endif

// A length on the 240 design, in this panel's pixels (UI_PXF for the float lengths: the darts), and the draw calls the
// layer changes. Above 1: the length times SHARP_SCALE, and BandCanvas's sharp members. At 1: today's tokens exactly.
// UI_PX(n) is then n with NO added parentheses, as the code had it, so its argument is a literal, a name, or a whole
// initializer -- never a sum inside a larger expression (check_s1_values.py reports one, since the base had brackets).
#if SHARP_SCALE > 1
#define UI_PX(n)  ((n) * SHARP_SCALE)
#define UI_PXF(n) ((n) * (float)SHARP_SCALE)
#define UI_LINE   strokeLine
#define UI_CIRCLE strokeCircle
#define UI_RECT   strokeRect
#define UI_DOT    dot
#define UI_TEXT   setTextRole
#else
#define UI_PX(n)  n
#define UI_PXF(n) n
#define UI_LINE   drawLine
#define UI_CIRCLE drawCircle
#define UI_RECT   drawRect
#define UI_DOT    fillCircle
#define UI_TEXT   setTextSize
#endif
