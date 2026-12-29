#pragma once
// HEAD1 (native): the cars' headlights as real light on the road, the walls and the other cars, worked out per pixel. The game's side
// (where the lamps are, which of them work) is runtime/pu_paint.c pu_head_frame / pu_head_boxes / pu_bot_lamps, the light's shape the
// browser version's (web/src/gpu/renderer.ts beam, headAt, botLamps, botCar): headlights_hlsl.inc.
// settings.ini [display] headlights = 0 the game's own, 1 on.
struct ID3D11PixelShader;
bool Head_Ready();              // lamps are lit in this view: constant buffer b2 holds them (pixel shader)
bool Head_BeginTrack(bool wheel = false);         // the track's shaders with the light in them
void Head_EndTrack();
void Head_BindForCars();        // b2 for car_fx.cpp, all zero with no lamps
void Head_SeeLight(const unsigned* argb, int stride, int count);     // vertex colours of the track: how dark it is
void Head_FrameEdge();
void Head_Shutdown();
