#include <windows.h>
#include <d3d11.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "daylight.h"
#include "car_fx.h"
#include "draw_vertex.h"
#include "dx11_device.h"
#include "dx11_state.h"
#include "thrash_api.h"
#include "dx11_texture.h"
extern "C" {
#include "../../runtime/pu_nlook.h"
extern uint8_t* g_mem;
float pu_look(int id);
int pu_night_cars(float* out, int max, int light);
}
extern int g_drawBoxW;
extern long g_frames;
extern "C" float pu_weather(void);

namespace {
const int kCars = 64, kSlots = 4096;
bool g_on = false, g_domeOn = false, g_rainLit = false, g_precip = false;
float g_world[3], g_sky[3], g_dome[3], g_rain[3], g_k = 0, g_track[3] = {1, 1, 1}, g_lum = 1;
int g_kind = 0, g_base = -2; float g_flash = 0;      // the layer; its first texture (-1: none)
struct { long frame = -1; bool on; float car, sky, hue, hills, clouds, cloudlight, fog, foglight; } g_lk;

float F32(uint32_t a) { float f; memcpy(&f, g_mem + a, 4); return f; }
uint32_t U32(uint32_t a) { uint32_t v; memcpy(&v, g_mem + a, 4); return v; }
float Lum(const float* c) { return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; }

struct View { float R[3], U[3], F[3], pos[3], proj[4], vp[4]; };
bool Look(View& v) {
    const uint32_t eagl = U32(0x0069E0D4u), engine = U32(0x00628130u), view = engine ? U32(engine + 0x10) : 0, cam = view ? U32(view + 0x0C) : 0;
    if (!eagl || !cam) return false;
    memcpy(v.R, g_mem + view + 0xE8, 48);
    v.proj[0] = F32(cam + 0x148); v.proj[1] = -F32(cam + 0x15C); v.proj[2] = -F32(cam + 0x168); v.proj[3] = -F32(cam + 0x16C);
    v.vp[0] = F32(eagl + 0x38); v.vp[1] = F32(eagl + 0x3C); v.vp[2] = F32(eagl + 0x2C); v.vp[3] = F32(eagl + 0x30);
    return fabsf(v.proj[0]) > 1e-6f && fabsf(v.proj[1]) > 1e-6f && fabsf(v.vp[2]) > 1e-6f && fabsf(v.vp[3]) > 1e-6f;
}
// the car whose box holds every corner of the draw: the light under it
const float* CarOf(const DrawVertex* v, int n) {
    static float cars[kCars * 16]; static int nc; static long frame = -1;
    if (n <= 0) return nullptr;
    if (frame != g_frames) { frame = g_frames; nc = pu_night_cars(cars, kCars, 1); }
    if (!nc || pu_night_cars(cars, nc, 0) != nc) return nullptr;
    View c; if (!Look(c)) return nullptr;
    uint64_t in = ~0ull; float mid[3] = {};
    for (int i = 0; i < n && in; ++i) {
        if (!(v[i].w > 1e-6f)) return nullptr;
        const float z = 1.0f / v[i].w, x = ((v[i].x - c.vp[0]) / c.vp[2] - c.proj[2]) / c.proj[0] * z, y = -((v[i].y - c.vp[1]) / c.vp[3] - c.proj[3]) / c.proj[1] * z;
        float p[3]; for (int a = 0; a < 3; ++a) { p[a] = c.pos[a] + c.R[a] * x + c.U[a] * y + c.F[a] * z; mid[a] += p[a]; }
        uint64_t here = 0;
        for (int k = 0; k < nc; ++k) {
            if (!(in >> k & 1)) continue;
            const float* q = cars + 16 * k; const float d[3] = {p[0] - q[0], p[1] - q[1], p[2] - q[2]};
            const float lx = d[0] * q[3] + d[1] * q[4] + d[2] * q[5], ly = d[0] * q[6] + d[1] * q[7] + d[2] * q[8], lz = d[0] * q[9] + d[1] * q[10] + d[2] * q[11];
            if (fabsf(lx) <= 1.5f && ly >= -1.5f && ly <= 1.6f && fabsf(lz) <= 3.0f) here |= 1ull << k;
        }
        in &= here;
    }
    int best = -1; float bd = 3.4e38f;
    for (int k = 0; k < nc; ++k) if (in >> k & 1) {
        const float* q = cars + 16 * k; float d2 = 0; for (int a = 0; a < 3; ++a) { const float d = mid[a] / n - q[a]; d2 += d * d; }
        if (d2 < bd) { bd = d2; best = k; }
    }
    return best < 0 ? nullptr : cars + 16 * best + 12;
}
void ReadLook() {
    if (g_lk.frame == g_frames) return;
    g_lk.frame = g_frames;
    g_lk.car = pu_look(NL_CAR); g_lk.sky = pu_look(NL_SKY); g_lk.hue = pu_look(NL_SKYHUE); g_lk.hills = pu_look(NL_HILLS); g_lk.clouds = pu_look(NL_CLOUDS);
    g_lk.cloudlight = pu_look(NL_CLOUDLIGHT); g_lk.fog = pu_look(NL_FOG); g_lk.foglight = pu_look(NL_FOGLIGHT);
    g_lk.on = g_lk.car != 1 || g_lk.sky != 1 || g_lk.hue != 1 || g_lk.hills != 1 || g_lk.clouds != 1 || g_lk.cloudlight != 1 || g_lk.fog != 1 || g_lk.foglight != 1;
}

// ---- the lit windows and a night track's day textures: a second picture over a wall, by its name in the track's archive ----
struct Map { char tag[4]; int w, h, mode; std::vector<uint32_t> px; ID3D11Texture2D* t; ID3D11ShaderResourceView* srv; };
std::vector<Map> g_map; float g_gain = 1;
char g_tag[kSlots][4]; short g_size[kSlots][2], g_of[kSlots];
void Match(int s) {
    g_of[s] = 0;
    if (g_tag[s][0]) for (size_t i = 0; i < g_map.size(); ++i) if (!memcmp(g_map[i].tag, g_tag[s], 4) && g_size[s][0] * g_map[i].h == g_size[s][1] * g_map[i].w) { g_of[s] = (short)(i + 1); return; }
}
ID3D11ShaderResourceView* Srv(Map& m) {
    if (m.srv || m.t) return m.srv;
    D3D11_TEXTURE2D_DESC d = {}; d.Width = m.w; d.Height = m.h; d.MipLevels = 0; d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    if (FAILED(g_dx.device->CreateTexture2D(&d, nullptr, &m.t))) return nullptr;
    g_dx.context->UpdateSubresource(m.t, 0, nullptr, m.px.data(), m.w * 4, 0);
    if (SUCCEEDED(g_dx.device->CreateShaderResourceView(m.t, nullptr, &m.srv))) g_dx.context->GenerateMips(m.srv);
    return m.srv;
}
void Drop(Map& m) { if (m.srv) m.srv->Release(); if (m.t) m.t->Release(); m.srv = nullptr; m.t = nullptr; }
void Add(int n, const uint8_t* p, int mode) {
    for (int i = 0; i < n; ++i) {
        Map m = {}; memcpy(m.tag, p, 4); m.w = p[4] | p[5] << 8; m.h = p[6] | p[7] << 8; m.mode = mode; p += 8;
        m.px.resize((size_t)m.w * m.h); memcpy(m.px.data(), p, m.px.size() * 4); p += m.px.size() * 4;
        g_map.push_back(std::move(m));
    }
    int early = 0; for (int s = 0; s < kSlots; ++s) { Match(s); early += g_of[s] != 0; }
    fprintf(stderr, "[night] %d %s, %d textures there already\n", n, mode ? "day textures" : "window maps", early);
}
}  // namespace

extern "C" {
void r_daylight(int on, const float* world, const float* sky) {
    g_on = on != 0;
    if (g_on) { memcpy(g_world, world, 12); memcpy(g_sky, sky, 12); g_lum = Lum(world); }
}
void r_sky_dome(int on, const float* rgb) { g_domeOn = on && rgb; if (g_domeOn) memcpy(g_dome, rgb, 12); }
void r_rain_light(const float* rgb) { g_rainLit = rgb != nullptr; if (rgb) memcpy(g_rain, rgb, 12); }
void r_precip(int on) { g_precip = on != 0; }
void r_night_track(float k, const float* rgb) { g_k = k > 0 ? k : 0; if (rgb) memcpy(g_track, rgb, 12); }
void r_sky_layer(int kind) { g_kind = kind; g_base = -2; }
void r_sky_flash(float k) { g_flash = k; g_base = -2; }
void r_night_windows(int n, const uint8_t* maps, float gain) {
    for (Map& m : g_map) Drop(m);
    g_map.clear(); memset(g_of, 0, sizeof g_of); g_gain = gain;
    if (n > 0 && maps) Add(n, maps, 0);
}
void r_night_daymaps(int n, const uint8_t* maps) { if (n > 0 && maps) Add(n, maps, 1); }
}

unsigned Daylight_Backdrop(unsigned c) {
    if (!g_on || !State_RaceVideoMode() || U32(0x0065B928u)) return c;
    const float* s = g_domeOn ? g_dome : g_sky; unsigned o = c & 0xFF000000u;
    for (int j = 0; j < 3; ++j) { const float x = (float)((c >> (16 - 8 * j)) & 255) * s[j]; o |= (unsigned)(x > 255 ? 255 : x) << (16 - 8 * j); }
    return o;
}
bool Daylight_NoSun() { return g_on && g_lum < 0.55f; }
bool Daylight_Flash() { return g_flash > 0 && g_kind == 1 && g_dx.depthComparison == 7; }

void Daylight_Draw(const DrawVertex* v, int n, bool triangles) {
    float L[4] = {1, 1, 1, 1}, fog[4] = {1, 1, 1, 1}, w[2] = {0, 0}; ID3D11ShaderResourceView* win = nullptr;
    const bool race = State_RaceVideoMode() && !U32(0x0065B928u) && (g_drawBoxW <= 0 || v[0].w != 1.0f);     // the mirror comes among the gauges, which are flat
    if (race && (g_on || g_kind)) {
        const bool sky = g_dx.depthComparison == 7, add = State_Peek(THRASH_STATE_BLEND_MODE) == 1;
        const int slot = Tex_BoundSlot();
        ReadLook();
        if (sky && g_kind == 1 && g_base < -1) g_base = slot;
        if (Daylight_Flash()) {
            L[0] = L[1] = L[2] = g_flash; L[3] = slot == g_base ? 1.0f : fmaxf(g_lk.clouds, 1e-3f); fog[0] = fog[1] = fog[2] = 0;
        } else if (!(sky && !g_kind)) {
            const float* car = nullptr; bool lit = false;
            if (g_on) {
                const float* s = g_domeOn ? g_dome : g_sky;
                const float* l = g_precip ? g_rainLit ? g_rain : g_world : sky ? s : add ? nullptr : g_world;
                if (l) { memcpy(L, l, 12); lit = true; }
                if (l == g_world && g_k > 0 && !g_precip) {
                    if (triangles && !g_carFxCapture) car = CarOf(v, n);
                    const bool page = CarFx_Kind(slot) != 0;
                    if (car || !page) { const float* t = car ? car : g_track; for (int j = 0; j < 3; ++j) L[j] += (t[j] - L[j]) * g_k; }
                    for (int j = 0; j < 3; ++j) if (car || !page) fog[j] = g_world[j] / fmaxf(L[j], 1e-3f);
                }
                if (lit) for (int j = 0; j < 3; ++j) fog[j] *= L[j];           // the fog has the hour's light
                if (!sky && triangles && !g_carFxCapture && slot >= 0 && slot < kSlots && g_of[slot]) {
                    Map& m = g_map[g_of[slot] - 1]; win = Srv(m);
                    if (win) { w[0] = m.mode ? g_k - 1.0f : g_k; w[1] = g_gain; if (w[0] == 0) win = nullptr; }
                }
            }
            if (g_lk.on && !g_precip && (sky || !add)) {
                float m = 1; 
                if (sky) {
                    const bool cloud = g_kind == 1 && slot != g_base;
                    m = g_kind == 2 ? g_lk.hills : cloud ? g_lk.cloudlight : g_lk.sky;
                    if (cloud) L[3] = fmaxf(g_lk.clouds, 1e-3f);
                } else if (!car && CarFx_Kind(slot)) m = g_lk.car;
                for (int j = 0; j < 3; ++j) L[j] *= m;
                if (sky && g_kind != 2 && g_lk.hue != 1) { const float g = Lum(L); for (int j = 0; j < 3; ++j) L[j] = fmaxf(0, g + (L[j] - g) * g_lk.hue); }
                for (int j = 0; j < 3; ++j) fog[j] *= g_lk.foglight;
                fog[3] = g_lk.fog;
            }
        }
    }
    { static const char* e = getenv("SKYLOG"); static int left = 60;
      if (e && g_frames >= atoi(e) && left > 0 && g_kind) { --left; fprintf(stderr, "[skylog] %ld race %d box %d kind %d slot %d base %d blend %d n %d w %.6f fogon %d dens %.6f light %.3f %.3f %.3f %.3f fog %.3f %.3f %.3f %.2f argb %08x col %08x\n", g_frames, race, g_drawBoxW, g_kind, Tex_BoundSlot(), g_base,
          State_Peek(THRASH_STATE_BLEND_MODE), n, v[0].w, g_dx.fogEnabled, g_dx.fogDensity, L[0], L[1], L[2], L[3], fog[0], fog[1], fog[2], fog[3], g_dx.fogColorArgb, v[0].color); } }
    if (memcmp(L, g_dx.dayl, 16) || memcmp(fog, g_dx.dayFog, 16) || memcmp(w, g_dx.night, 8)) {
        memcpy(g_dx.dayl, L, 16); memcpy(g_dx.dayFog, fog, 16); memcpy(g_dx.night, w, 8); DX11_MarkScreenCBDirty(g_dx);
    }
    if (win) g_dx.context->PSSetShaderResources(8, 1, &win);
}

// ---- stars: a fixed sky of them, many faint and few bright, some along a band, fading into the haze above the horizon; behind the clouds ----
namespace {
const int kStars = 3000;
struct { float d[3], f; uint8_t c[3]; } g_star[kStars];
struct { float x, y, r; uint32_t color; } g_at[kStars];
float Rnd(uint32_t* s) { *s = *s * 1664525u + 1013904223u; return (float)(*s >> 8) / 16777216.0f; }
void MakeStars() {
    uint32_t s = 19990307u;
    static const uint8_t tint[5][3] = {{255, 255, 255}, {205, 222, 255}, {226, 236, 255}, {255, 244, 224}, {255, 222, 186}};
    for (int i = 0; i < kStars;) {
        const float a = 6.2831853f * Rnd(&s); float d[3];
        if (i > 150 && Rnd(&s) < 0.35f) {
            const float h = 0.28f * (Rnd(&s) + Rnd(&s) + Rnd(&s) - 1.5f), ca = cosf(a), sa = sinf(a);
            const float A[3] = {0.80f, 0.0f, 0.60f}, B[3] = {-0.42f, 0.714f, 0.56f}, N[3] = {-0.4284f, -0.70f, 0.5712f};
            for (int k = 0; k < 3; ++k) d[k] = A[k] * ca + B[k] * sa + N[k] * h;
            const float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); for (float& x : d) x /= l;
        } else { const float y = Rnd(&s), q = sqrtf(1.0f - y * y); d[0] = q * cosf(a); d[1] = y; d[2] = q * sinf(a); }
        const int t = (int)(Rnd(&s) * 5.0f);
        if (d[1] < 0.03f) continue;
        memcpy(g_star[i].d, d, 12);
        const float haze = d[1] < 0.30f ? (d[1] - 0.03f) / 0.27f : 1.0f;
        g_star[i].f = powf((float)(i + 6) / 14.0f, -0.36f) * haze * (2.0f - haze);
        memcpy(g_star[i].c, tint[t > 4 ? 4 : t], 3); ++i;
    }
}
}  // namespace
void Daylight_AfterDraw(const DrawVertex* v, int n, bool triangles) {
    if (g_kind != 1 || !triangles || n < 3 || g_carFxCapture || g_dx.depthComparison != 7 || g_flash > 0 || Tex_BoundSlot() != g_base || !State_RaceVideoMode()) return;
    const float k = pu_look(NL_STARS);
    if (!(k > 0) || pu_weather() > 0) return;
    static long frame = -1; static View key; static int count;
    View c; if (!Look(c)) return;
    if (frame != g_frames || memcmp(&key, &c, sizeof c)) {
        frame = g_frames; key = c; count = 0;
        if (g_star[0].f == 0) MakeStars();
        const float H = (float)g_dx.logicalH, W = (float)g_dx.logicalW, px = H / 1080.0f < 0.6f ? 0.6f : H / 1080.0f;
        for (const auto& s : g_star) {
            const float *d = s.d, z = c.F[0] * d[0] + c.F[1] * d[1] + c.F[2] * d[2];
            if (z < 0.1f) continue;
            float a = k * s.f * 1.6f - 0.16f; if (a < 0.03f) continue;
            const float x = ((c.R[0] * d[0] + c.R[1] * d[1] + c.R[2] * d[2]) / z * c.proj[0] + c.proj[2]) * c.vp[2] + c.vp[0];
            const float y = (c.proj[3] - (c.U[0] * d[0] + c.U[1] * d[1] + c.U[2] * d[2]) / z * c.proj[1]) * c.vp[3] + c.vp[1];
            if (x < -8 || y < -8 || x > W + 8 || y > H + 8) continue;
            const float big = a > 1 ? a - 1 : 0; if (a > 1) a = 1;
            g_at[count].x = x; g_at[count].y = y; g_at[count].r = px * (1.35f + 0.45f * a + 0.55f * (big > 3 ? 3 : big));
            g_at[count++].color = (uint32_t)(a * 255.0f) << 24 | (uint32_t)s.c[0] << 16 | (uint32_t)s.c[1] << 8 | s.c[2];
        }
    }
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (int i = 0; i < n; ++i) { x0 = fminf(x0, v[i].x); x1 = fmaxf(x1, v[i].x); y0 = fminf(y0, v[i].y); y1 = fmaxf(y1, v[i].y); }
    static DrawVertex o[12 * 256]; int m = 0;
    for (int i = 0; i < count; ++i) {
        const float x = g_at[i].x, y = g_at[i].y, r = g_at[i].r;
        if (x < x0 || x > x1 || y < y0 || y > y1) continue;
        bool in = false;
        for (int t = 0; t + 2 < n && !in; t += 3) {
            const DrawVertex* q = v + t;
            const float a = (q[1].x - q[0].x) * (y - q[0].y) - (q[1].y - q[0].y) * (x - q[0].x), b = (q[2].x - q[1].x) * (y - q[1].y) - (q[2].y - q[1].y) * (x - q[1].x),
                        e = (q[0].x - q[2].x) * (y - q[2].y) - (q[0].y - q[2].y) * (x - q[2].x);
            in = (a >= 0 && b >= 0 && e >= 0) || (a <= 0 && b <= 0 && e <= 0);
        }
        if (!in) continue;
        static const float cx[4] = {0, 1, 0, -1}, cy[4] = {-1, 0, 1, 0};
        for (int j = 0; j < 4; ++j, m += 3) {
            memset(o + m, 0, 3 * sizeof *o);
            for (int e = 0; e < 3; ++e) { DrawVertex& p = o[m + e]; p.x = x; p.y = y; p.z = 0.99999f; p.w = 0.001f; p.color = g_at[i].color; }
            o[m + 1].x += r * cx[j]; o[m + 1].y += r * cy[j]; o[m + 2].x += r * cx[(j + 1) & 3]; o[m + 2].y += r * cy[(j + 1) & 3];
            o[m + 1].color &= 0xFFFFFFu; o[m + 2].color &= 0xFFFFFFu;
        }
        if (m == 12 * 256) { Draw_Stars(o, m); m = 0; }
    }
    if (m) Draw_Stars(o, m);
}

void Daylight_OnUpload(int slot, int w, int h, const unsigned* px) {
    if (slot < 0 || slot >= kSlots) return;
    const char* name = TexAnim_Name();
    memset(g_tag[slot], 0, 4); g_size[slot][0] = (short)w; g_size[slot][1] = (short)h;
    if (name[0] && name[0] != '?') strncpy(g_tag[slot], name, 4);
    else if (w >= 32 && h >= 2) {               // the made day's backdrop has no name: the lowest blue bits of its first texels say so (tools/day_sky.py)
        uint32_t m = 0; for (int k = 0; k < 32; ++k) m |= (px[k] & 1u) << k;
        uint32_t r = 0; for (int k = 0; k < 32; ++k) r |= ((px[k] >> 16) & 1u) << k;
        if (m == 0x4E485A34u || r == 0x4E485A34u) memcpy(g_tag[slot], "horz", 4);
    }
    Match(slot);
}
void Daylight_OnFree(int slot) { if (slot >= 0 && slot < kSlots) { g_tag[slot][0] = 0; g_of[slot] = 0; } }
void Daylight_OnReset() { memset(g_tag, 0, sizeof g_tag); memset(g_of, 0, sizeof g_of); }
void Daylight_Shutdown() { for (Map& m : g_map) Drop(m); }
