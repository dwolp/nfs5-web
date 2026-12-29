#pragma once
#include <cstdint>
// REFLECT1 (native): the surroundings in the cars' paint and glass. The race (or the menu's room) is drawn once more into one
// face of a cube a frame (runtime/pu_cube.c); the paint shader takes its light and its clear coat's reflection from that cube.
// The shading is the browser version's (web/src/gpu/renderer.ts fs_car, fs_glass, fs_mask).
// settings.ini [display] reflections = 0 off (the game's own look, nothing extra is drawn), 1 on, 2 the cube twice as fresh.
struct DX11Device;
struct CarConstants { float camR[4], camU[4], camF[4], proj[4], vp[4], sun[4], screen[4], fog[4], fogK[4], dayl[4]; };
enum { CARFX_NONE = 0, CARFX_PAINT = 1, CARFX_GLASS = 2, CARFX_MASK = 3 };
extern bool g_carFxCapture;                 // a cube face is the target
bool CarFx_On();
bool CarFx_Drawing();                       // cars are on this screen (a race, the menus' showroom) and it is no cube face
int  CarFx_Kind(int slot);                  // CARFX_PAINT / CARFX_GLASS page or none
void CarFx_Constants(CarConstants& k);
bool CarFx_Begin(int kind, const CarConstants& k, int paintSlot);   // shaders, constants, textures
void CarFx_End();
bool CarFx_TakeArmed();                     // the game's own reflection layer comes next
struct ID3D11ShaderResourceView;
bool CarFx_IsWheel(int slot);               // a car page with its rims (upper left quarter)
ID3D11ShaderResourceView* CarFx_Cube();    // the surroundings, null until a whole cube is there
void CarFx_FrameEdge(bool begin);           // round the page flip
void CarFx_Shutdown();
