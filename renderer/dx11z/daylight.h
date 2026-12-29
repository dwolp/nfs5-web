#pragma once
// TOD (native): a race by day or by night on any track. The hour's light on each draw as in the browser version (runtime/web/r_web.c
// emit_state, look_apply, night_car_of, sky_stars): the track by its night colours (runtime/pu_night.c), a car by the light of the road
// under it, the sky, its clouds and the backdrop by their own values, no sun; stars; NFS4's lit windows.
// The result is g_dx.dayl (rgb, alpha), g_dx.dayFog (rgb, density) and g_dx.nightTex, constants of the draw.
struct DrawVertex;
struct ID3D11ShaderResourceView;
void Daylight_Draw(const DrawVertex* v, int n, bool triangles);     // before a draw's constants go up
void Daylight_AfterDraw(const DrawVertex* v, int n, bool triangles);     // the stars behind this piece of the sky's clouds
bool Daylight_NoSun();
unsigned Daylight_Backdrop(unsigned argb);   // what the picture is cleared to: the sky's colour where nothing is drawn
bool Daylight_Flash();                      // the lightning's patch: added
void Daylight_OnUpload(int slot, int w, int h, const unsigned* rgba);
void Daylight_OnFree(int slot);
void Daylight_OnReset();
void Daylight_Shutdown();
const char* TexAnim_Name();                 // the texture being uploaded, by its name in the track's archive
void Draw_Stars(const DrawVertex* v, int n);
