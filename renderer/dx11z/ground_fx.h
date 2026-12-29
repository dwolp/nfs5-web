#pragma once
#include <cstdint>
// GROUND1 (native): what lies on the ground, in the track's own shader (headlights.cpp).
// Car shadows: every near car's mesh is picked up once from what the game draws, seen from the sun into a small picture each frame
// (one tile a car) and laid over the track with an edge that softens with the distance; a soft dark patch right under the body.
// The game's own patch (0043B820) stays away for these cars. settings.ini [display] car_shadows = 0 the game's own, 1 on.
// Wet roads: while it rains a level road mirrors the finished picture of the frame before (its depth finds what a ray meets),
// past the picture's edge the surroundings' cube (car_fx.h). settings.ini [display] wet_roads = 0 off, 1 on.
struct DrawVertex;
struct GroundView { float R[3], U[3], F[3], pos[3], proj[4], vp[4]; };
bool Ground_On();                                   // anything to do in a race
bool Ground_Blur();                                 // settings.ini [display] speed_blur = 0 off, 1 on, 2 strong: rims that spin, the ground rushing by
bool Ground_Wet();                                  // the wet shader is needed
void Ground_NewFrame(const GroundView& v);          // the frame's first view of the track: the cars, their pictures
void Ground_SetView(const GroundView& v);           // constants b3
void Ground_Bind();
void Ground_SeeDraw(const float* xyzw, int stride, int count);      // a car's mesh, the depth's scale
void Ground_SeeTrack(const float* xyzw, int stride, int count);     // the track's solid parts: is there a roof over the road
bool Ground_Overcast();                             // the menus' rain on a track made for the sun: grey sky, no sun
void Ground_SceneDone();                            // before the gauges: keep the picture
void Ground_FrameEdge();
void Ground_Shutdown();
