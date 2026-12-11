// LovyanGFX's platform code for the simulator.
//
// M5GFX's own hub (lgfx/v1/lgfx_v1_platforms.cpp) also builds Panel_sdl, which
// needs the real SDL2; the simulator draws through its own framebuffer panel
// (panel_wasm_fb.*) and sim/shim/SDL2 only gives a clock. So this takes the two
// pieces the simulator uses from that hub: Panel_FrameBufferBase (the base of
// the wasm panel and of the Tab5 DSI panel that ui_fb.cpp talks to) and the
// SDL platform's common code (delays, millis).
#define LGFX_V1_IMPLEMENTATION

#include "lgfx/v1/panel/Panel_FrameBufferBase.inl"
#include "lgfx/v1/platforms/sdl/common.inl"

#undef LGFX_V1_IMPLEMENTATION
