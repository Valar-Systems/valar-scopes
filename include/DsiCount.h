#pragma once
// REG-P4-FLICKER instrument (811f7719b44a + AMENDMENT 1), bench image "dsicount" only: counts the DSI bridge's DPI
// UNDERRUN events, to tell a PSRAM-bandwidth underrun from a link or power drop behind the 4-inch's blue flash.
// Compiled only with -DBLIPSCOPE_DSI_COUNT on the P4; an empty inline everywhere else.
namespace dsicount {
#if defined(BLIPSCOPE_VARIANT_P4_40) && defined(BLIPSCOPE_DSI_COUNT)
// Once, after tft.init() (the DPI and its bridge are up): prints "[dsi] int_ena=..." and starts the 1-ms poll task,
// which prints one "[dsi] s=..." line a second.
void Start();
#else
inline void Start() {}
#endif
}  // namespace dsicount
