#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "headlights.h"
#include "bloom.h"
#include "ground_fx.h"
#include "car_fx.h"
#include "dx11_device.h"
#include "dx11_shaders.h"
#include "log.h"

extern "C" uint8_t* g_mem;
extern "C" int pu_head_frame(float* o);
extern "C" int pu_head_boxes(float* o, int max);
extern "C" int pu_bot_lamps(float* o, int max);
extern "C" uint32_t pu_lamp_col_me(void);
extern "C" void pu_dusk_lamps(float dark);
extern "C" double lm_time_of_day(void);
extern "C" float lm_night(void);

namespace {
const char kHead[] =
#include "headlights_hlsl.inc"
;
const char kGround[] =
#include "ground_hlsl.inc"
;
// the track's own shaders (VSMain, PSMain) with the pixel's ray and the light
const char kTrack[] = R"HLSL(
struct PS_HEAD { PS_INPUT i; noperspective float3 ray : TEXCOORD2; };
PS_HEAD VSHead(VS_INPUT v) {
    PS_HEAD o;
    o.i = VSMain(v);
    float2 s = (v.pos.xy - hVp.xy) / hVp.zw;
    o.ray = float3((s.x - hProj.z) / hProj.x, -(s.y - hProj.w) / hProj.y, -1.0);
    return o;
}
PS_OUTPUT PSHead(PS_HEAD h) {
    float4 t, r = TrackColor(h.i, t);
    float q = h.i.uvq.z;
    float3 P = h.ray / max(q, 1e-6), N = cross(ddx(P), ddy(P));
#ifdef WHEEL
    {   // the rim turned round its middle by what it turns in a moment
        float2 uv = h.i.uvq.xy / q, dx = ddx(uv), dy = ddy(uv), d = uv - 0.25;
        float turn = min(wheelTurn(P) * 1.75, 2.6);
        [branch] if (turn > 0.02 && all(uv >= 0.0) && all(uv <= 0.5) && dot(d, d) < 0.0625) {
            float4 acc = 0.0;
            [loop] for (int k = 0; k < 14; ++k) {
                float sn, cs; sincos(turn * (k / 13.0 - 0.5), sn, cs);
                acc += txDiffuse.SampleGrad(samLinear, clamp(0.25 + float2(d.x * cs - d.y * sn, d.x * sn + d.y * cs), 0.002, 0.498), dx, dy);
            }
            t.rgb = acc.rgb / 14.0; r.rgb = t.rgb * h.i.color.rgb;
        }
    }
#endif
    if (q != 1.0 && dot(N, N) > 1e-12 && -P.z < 250.0) {
        N = normalize(N); if (dot(N, P) > 0.0) N = -N;
#ifndef WHEEL               // the wheels stand in their own car's shadow patch: a hard edge across them
        r.rgb *= carShade(P, smoothstep(0.15, 0.6, dot(h.i.color.rgb, float3(0.299, 0.587, 0.114))));
#endif
        r.rgb += t.rgb * headlight(P, N);
#ifdef WET
        r.rgb = wetRoad(saturate(r.rgb), t.rgb, P, N, h.i.pos.xy);
#endif
    }
    r.rgb = LitWindows(r.rgb, h.i);
    r.rgb = ApplyFog(r.rgb, q);
    return Output(r);
}
)HLSL";
struct HeadConstants {
    float proj[4], vp[4], p[4], f[4], r[4], u[4], t[5][4], n[4], box[48][4], lamp[18][4];
};
// strength, vertical spread, range, width | cutoff, side step, softness, hot spot | grazing, fringe, colour, by day |
// height, ahead, spacing, symmetry | on cars, shine, car shadows, (inside view)     (the browser's tune.ts)
float g_tune[20] = {2.1f, 0.103f, 38.0f, 0.71f,  -0.006f, 0.34f, 0.022f, 0.4f,  0.32f, 0.9f, -1.0f, 0.1f,  0.63f, 0.4f, 0.74f, 0.8f,  0.45f, 0.6f, 0.6f, 0.0f};
int g_level = -1;
bool g_failed = false, g_ok = false, g_keyed = false, g_frameNew = true;
ID3D11VertexShader* g_vs = nullptr;
ID3D11PixelShader *g_ps = nullptr, *g_psWet = nullptr, *g_psWheel = nullptr;
ID3D11Buffer* g_cb = nullptr;
HeadConstants g_k;
float g_lampFrame[16]; int g_lampOn = 0;
struct Key { uint8_t view[0x30], vp[0x18]; float proj[4]; } g_key;
double g_lightSum = 0, g_lightN = 0;
float g_dark = 0; bool g_groundNew = false;

template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }
float F32(uint32_t a) { float f; memcpy(&f, g_mem + a, 4); return f; }
uint32_t U32(uint32_t a) { uint32_t v; memcpy(&v, g_mem + a, 4); return v; }

bool Compile(const std::string& src, const char* entry, const char* target, ID3DBlob** b, const D3D_SHADER_MACRO* defs = nullptr) {
    ID3DBlob* e = nullptr;
    const bool ok = SUCCEEDED(D3DCompile(src.data(), src.size(), "headlights", defs, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, b, &e));
    if (!ok) { fprintf(stderr, "[head] %s: %s\n", entry, e ? (const char*)e->GetBufferPointer() : "?"); Log("HEAD1: %s: %s", entry, e ? (const char*)e->GetBufferPointer() : "?"); }
    Rel(e);
    return ok;
}
bool Setup() {
    if (g_cb) return true;
    if (g_failed || !g_dx.device) return false;
    const std::string src = std::string(g_shaderSource) + kHead + kGround + kTrack;
    ID3DBlob *v = nullptr, *p = nullptr, *w = nullptr, *wh = nullptr;
    const bool ms = g_dx.msaaSamples > 1;
    const D3D_SHADER_MACRO dry[] = {{ms ? "MS" : "NO_MS", "1"}, {}}, wet[] = {{ms ? "MS" : "NO_MS", "1"}, {"WET", "1"}, {}}, wheel[] = {{"WHEEL", "1"}, {}};
    bool ok = Compile(src, "VSHead", "vs_4_0", &v) && Compile(src, "PSHead", "ps_5_0", &p, dry) && Compile(src, "PSHead", "ps_5_0", &w, wet) && Compile(src, "PSHead", "ps_5_0", &wh, wheel);
    ok = ok && SUCCEEDED(g_dx.device->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &g_vs)) &&
         SUCCEEDED(g_dx.device->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &g_ps)) &&
         SUCCEEDED(g_dx.device->CreatePixelShader(w->GetBufferPointer(), w->GetBufferSize(), nullptr, &g_psWet)) &&
         SUCCEEDED(g_dx.device->CreatePixelShader(wh->GetBufferPointer(), wh->GetBufferSize(), nullptr, &g_psWheel));
    Rel(v); Rel(p); Rel(w); Rel(wh);
    D3D11_BUFFER_DESC bd = {sizeof(HeadConstants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    ok = ok && SUCCEEDED(g_dx.device->CreateBuffer(&bd, nullptr, &g_cb));
    if (!ok) { g_failed = true; Rel(g_vs); Rel(g_ps); Rel(g_psWet); Rel(g_psWheel); Rel(g_cb); Log("HEAD1: could not be set up, off"); return false; }
    if (const char* e = getenv("HEADTUNE")) {              // index=value,... (for trying out)
        int i; float x; while (sscanf(e, "%d=%f", &i, &x) == 2) { if (i >= 0 && i < 20) g_tune[i] = x; e = strchr(e, ','); if (!e) break; ++e; }
    }
    return true;
}
void Upload() {
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(g_dx.context->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    memcpy(m.pData, &g_k, sizeof g_k);
    g_dx.context->Unmap(g_cb, 0);
}
}  // namespace

extern "C" int r_headlights(void) {
    if (g_level < 0) {
        const char* e = getenv("HEADLIGHTS");
        g_level = e && *e ? atoi(e) : ReadDisplayIniInt("headlights", 1);
    }
    return g_level > 0 && !g_failed;
}
extern "C" float r_scene_dark(void) { return g_dark; }

// Dusk tracks have no night flag: the track's own vertex colours tell, slowly, as eyes get used to the dark.
void Head_SeeLight(const unsigned* argb, int stride, int count) {
    double s = 0; int n = 0;
    for (int i = 0; i < count; i += 3, ++n) {
        const unsigned c = *(const unsigned*)((const char*)argb + (size_t)i * stride);
        s += 0.299 * ((c >> 16) & 255) + 0.587 * ((c >> 8) & 255) + 0.114 * (c & 255);
    }
    g_lightSum += s / 255.0; g_lightN += n;
}
void Head_FrameEdge() {
    static float mean = -1;
    if (U32(0x0065B928u)) mean = -1;                        // the menus: the next race starts afresh
    if (g_lightN > 30) {
        static int k = 0; static const bool log = getenv("HEADLOG") != nullptr;
        const float now = (float)(g_lightSum / g_lightN);
        mean = mean < 0 ? now : mean + (now - mean) * 0.004f;
        const float x = (0.60f - mean) / 0.22f;
        g_dark = 0.85f * (x < 0 ? 0 : x > 1 ? 1 : x * x * (3 - 2 * x));
        if (log && ++k % 300 == 0) fprintf(stderr, "[head] the track's light %.3f mean %.3f: dark %.2f\n", now, mean, g_dark);
    }
    if (lm_time_of_day() >= 0.0 && !U32(0x0065B928u)) g_dark = 0.85f * lm_night();      // a race by day or by night: the hour says so
    if (Ground_Overcast() && g_dark < 0.3f) g_dark = 0.3f;      // rain: the lamps on
    pu_dusk_lamps(g_dark);
    g_lightSum = g_lightN = 0;
    g_frameNew = true; g_keyed = false;
}

bool Head_Ready() {
    if ((!r_headlights() && !Ground_On()) || U32(0x0065B928u) || !Setup()) return false;
    const uint32_t eagl = U32(0x0069E0D4u), engine = U32(0x00628130u);
    const uint32_t view = engine ? U32(engine + 0x10) : 0, cam = view ? U32(view + 0x0C) : 0;
    if (!eagl || !cam) return false;
    const bool first = g_frameNew;
    if (first) {
        g_frameNew = false;
        g_lampOn = r_headlights() ? pu_head_frame(g_lampFrame) : 0;
        if (g_lampOn) {
            memset(g_k.box, 0, sizeof g_k.box); memset(g_k.lamp, 0, sizeof g_k.lamp);
            g_k.n[0] = (float)pu_head_boxes(&g_k.box[0][0], 16);
            g_k.n[1] = (float)pu_bot_lamps(&g_k.lamp[0][0], 6);
            g_k.n[2] = 1.2f; g_k.n[3] = (float)pu_lamp_col_me();
            if (g_lampFrame[13] + g_lampFrame[14] <= 0 && g_k.n[1] < 0.5f) g_lampOn = 0;
        }
    }
    if (!g_lampOn && !Ground_On()) return false;
    Key key;
    memcpy(key.view, g_mem + view + 0xE8, sizeof key.view); memcpy(key.vp, g_mem + eagl + 0x2C, sizeof key.vp);
    key.proj[0] = F32(cam + 0x148); key.proj[1] = -F32(cam + 0x15C); key.proj[2] = -F32(cam + 0x168); key.proj[3] = -F32(cam + 0x16C);
    if (g_keyed && !memcmp(&key, &g_key, sizeof key)) return g_ok;
    g_key = key; g_keyed = true;
    HeadConstants& k = g_k;
    const float* h = g_lampFrame;
    float R[3], U[3], F[3], c[3];
    memcpy(R, key.view, 12); memcpy(U, key.view + 12, 12); memcpy(F, key.view + 24, 12); memcpy(c, key.view + 36, 12);
    auto cs = [&](float* o, const float* v) {
        o[0] = R[0] * v[0] + R[1] * v[1] + R[2] * v[2]; o[1] = U[0] * v[0] + U[1] * v[1] + U[2] * v[2]; o[2] = -(F[0] * v[0] + F[1] * v[1] + F[2] * v[2]);
    };
    GroundView gv; memcpy(gv.R, R, 12); memcpy(gv.U, U, 12); memcpy(gv.F, F, 12); memcpy(gv.pos, c, 12); memcpy(gv.proj, key.proj, 16);
    const float d[3] = {h[0] - c[0], h[1] - c[1], h[2] - c[2]};
    cs(k.p, d); cs(k.f, h + 3); cs(k.r, h + 6); cs(k.u, h + 9);
    k.p[3] = h[13]; k.f[3] = h[14]; k.r[3] = h[15]; k.u[3] = h[12];
    memcpy(k.proj, key.proj, 16);
    k.vp[0] = F32(eagl + 0x38); k.vp[1] = F32(eagl + 0x3C); k.vp[2] = F32(eagl + 0x2C); k.vp[3] = F32(eagl + 0x30);
    memcpy(k.t, g_tune, sizeof k.t);
    k.t[4][3] = *(int16_t*)(g_mem + 0x00627F3Cu) == 1 ? 1.0f : 0.0f;
    // farther off: the map's or the dials' camera
    const bool near60 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 3600.0f;
    if (!g_lampOn || !near60) { k.p[3] = k.f[3] = 0; k.n[0] = k.n[1] = 0; }
    g_ok = (near60 || !g_lampOn) && fabsf(k.proj[0]) > 1e-6f && fabsf(k.proj[1]) > 1e-6f && fabsf(k.vp[2]) > 1e-6f && fabsf(k.vp[3]) > 1e-6f;
    static const bool log = getenv("HEADLOG") != nullptr; static int nl = 0;
    if (log && ++nl % 100 == 0) fprintf(stderr, "[head] view ok %d: axle %.2f %.2f %.2f lamps %.0f %.0f night %.2f fwd %.2f %.2f %.2f boxes %.0f others %.0f\n", g_ok, k.p[0], k.p[1], k.p[2], k.p[3], k.f[3], k.u[3], k.f[0], k.f[1], k.f[2], k.n[0], k.n[1]);
    if (g_ok) Upload();
    if (first) g_groundNew = true;
    if (g_ok && Ground_On()) { memcpy(gv.vp, k.vp, 16); if (g_groundNew && !g_carFxCapture) { g_groundNew = false; Ground_NewFrame(gv); } Ground_SetView(gv); }
    return g_ok;
}
bool Head_BeginTrack(bool wheel) {
    if (!Head_Ready()) return false;
    ID3D11DeviceContext* c = g_dx.context;
    c->VSSetShader(g_vs, nullptr, 0); c->PSSetShader(wheel && Ground_On() ? g_psWheel : Ground_Wet() ? g_psWet : g_ps, nullptr, 0);
    if (Ground_On()) Ground_Bind();
    c->VSSetConstantBuffers(2, 1, &g_cb); c->PSSetConstantBuffers(2, 1, &g_cb);
    return true;
}
void Head_EndTrack() {
    g_dx.context->VSSetShader(g_dx.vertexShader, nullptr, 0);
    g_dx.context->PSSetShader(g_dx.boundPS ? g_dx.boundPS : g_dx.pixelShaderTex, nullptr, 0);
}
void Head_BindForCars() {
    ID3D11Buffer* b = Head_Ready() ? g_cb : nullptr;       // none bound reads as zero: no lamps
    g_dx.context->PSSetConstantBuffers(2, 1, &b);
}
void Head_Shutdown() { Rel(g_vs); Rel(g_ps); Rel(g_psWet); Rel(g_psWheel); Rel(g_cb); g_keyed = false; g_frameNew = true; }
