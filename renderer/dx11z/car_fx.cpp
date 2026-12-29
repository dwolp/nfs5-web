#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "car_fx.h"
#include "bloom.h"
#include "ground_fx.h"
#include "headlights.h"
#include "car_paint.h"
#include "car_shading.h"
#include "scene_probe.h"
#include "dx11_device.h"
#include "dx11_draw.h"
#include "dx11_state.h"
#include "dx11_texture.h"
#include "log.h"

extern "C" uint8_t* g_mem;
extern "C" float g_paint_sun[3];
extern "C" int paint_map(uint32_t data, int w, int h, int fmt, uint8_t* rg);
bool g_carFxCapture = false;

namespace {
const int kSize = 256, kMips = 9, kSlots = 4096;
const char kSrc[] = R"HLSL(
cbuffer Car : register(b1) {
    float4 camR;      // w: the cube holds a whole capture
    float4 camU;      // w: its alpha is the sun mask
    float4 camF;      // w: the cockpit camera
    float4 proj; float4 vp;
    float4 sun;       // w: gain of what is brighter than white in the cube
    float4 scr;       // width, height, alpha test, depth bias
    float4 fogC; float4 fogK;      // density, scale, hard cutout
};
Texture2D tx : register(t0);
Texture2D<float2> paintTx : register(t1);
TextureCube cubeTx : register(t2);
SamplerState sm : register(s0);
SamplerState sm2 : register(s1);
struct VI { float4 pos : POSITION; float2 uv : TEXCOORD0; float4 color : COLOR0; float4 spec : COLOR1; float4 rect : TEXCOORD1; };
struct VO {
    float4 pos : SV_POSITION;
    noperspective float3 uvq : TEXCOORD0;
    float4 color : COLOR0;
    noperspective float4 nrm : TEXCOORD1;
    noperspective float3 ray : TEXCOORD2;
    noperspective float3 aux : TEXCOORD3;
};
struct PO { float4 color : SV_Target0; float4 glow : SV_Target1; };
PO Out(float4 c) { PO o; o.color = c; o.glow = float4(0, 0, 0, c.a); return o; }
VO VSCar(VI i) {
    VO o;
    float2 ndc = float2(i.pos.x / scr.x * 2.0 - 1.0, 1.0 - i.pos.y / scr.y * 2.0);
    o.pos = float4(ndc, saturate(i.pos.z + scr.w * (1.0 - i.pos.z)), 1.0);
    float q = isfinite(i.pos.w) && i.pos.w > 0.0 ? i.pos.w : 1.0;
    o.uvq = float3(i.uv * q, q);
    o.color = i.color.bgra;
    o.aux = float3(i.rect.xy * q, q);
    float3 sp = i.spec.xyz * 255.0;       // the car's normal, one byte an axis (runtime/pu_paint.c)
    o.nrm = sp.x >= 1.0 ? float4((((sp - 1.0) / 254.0) * 2.0 - 1.0) * q, 1.0) : float4(0, 0, 0, 0);
    float2 s = (i.pos.xy - vp.xy) / vp.zw;
    o.ray = float3((s.x - proj.z) / proj.x, -(s.y - proj.w) / proj.y, -1.0);
    return o;
}
static const float PI = 3.14159265, MAXMIP = 8.0;
#ifndef COAT_R
#define COAT_R 0.05
#endif
#ifndef COAT_F0
#define COAT_F0 0.13
#endif
#ifndef COAT_GRAZE
#define COAT_GRAZE 0.9
#endif
#ifndef VIEW_LIGHT
#define VIEW_LIGHT 0.15
#endif
#ifndef LIGHT_GAIN
#define LIGHT_GAIN 1.0
#endif
static const float P_METAL = 0.2, P_GRAZING = 0.5, P_FLAKE_SCALE = 1200.0, P_FLAKE = 0.015, P_SILVER = 0.5;
static const float P_PEEL = 0.5, P_PEEL_SCALE = 48.0, P_ROUGH = 0.15;
static const float P_SPEC = 20.0, P_GLOW = 35.8, P_GLOW_ANG = 15.0, P_GLOW_SAT = 0.6;
static const float P_VIEW_LIGHT = VIEW_LIGHT, P_VIEW_DARK = 0.25, P_ENV_DIFFUSE = 0.3, P_DMG_DARK = 0.55, P_SEAM = 0.85;
static const float P_SUN_FOG = 150.0, P_LIGHT_GAIN = LIGHT_GAIN, P_DARK_POWER = 4.0, P_SUN_REFL = 0.1;
static const float3 SUN_COL = float3(1.0, 0.95, 0.85);
float lum(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
float D_GGX(float nh, float r) { float a = r * r, a2 = a * a, d = nh * nh * (a2 - 1.0) + 1.0; return a2 / (PI * d * d + 1e-7); }
float G1(float nx, float k) { return nx / (nx * (1.0 - k) + k + 1e-7); }
float G_Smith(float nv, float nl, float r) { float k = (r + 1.0) * (r + 1.0) / 8.0; return G1(nv, k) * G1(nl, k); }
float3 fresnel(float3 F0, float c) { float t = 1.0 - c, t2 = t * t; return F0 + (1.0 - F0) * (t2 * t2 * t); }
float3 fresnel_rk(float3 F0, float c, float r, float k) { float t = 1.0 - c, t2 = t * t; float3 Fm = max((float3)(1.0 - r), F0); return F0 + (Fm - F0) * (t2 * t2 * t) * k; }
float hash2(int x, int y) { uint h = (uint)x * 374761393u + (uint)y * 668265263u; h = (h ^ (h >> 13u)) * 1274126177u; h = h ^ (h >> 16u); return (float)(h & 16777215u) / 16777215.0; }
float2 hash22(int x, int y) { return float2(hash2(x, y), hash2(x + 7919, y + 104729)); }
float2 flake_offset(float2 uv, float s) { int2 c = (int2)floor(uv * s); return hash22(c.x, c.y) * 2.0 - 1.0; }
float2 peel_offset(float2 uv, float s) {
    float2 p = uv * s, f = frac(p); int2 c = (int2)floor(p); f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(hash22(c.x, c.y), hash22(c.x + 1, c.y), f.x), lerp(hash22(c.x, c.y + 1), hash22(c.x + 1, c.y + 1), f.x), f.y) * 2.0 - 1.0;
}
float3 toWorld(float3 d) { return d.x * camR.xyz + d.y * camU.xyz - d.z * camF.xyz; }
float4 cube(float3 d, float mip) { return cubeTx.SampleLevel(sm2, toWorld(d), mip); }
float3 envGain(float3 c, float g) { return min(c, 1.0) + max(c - 1.0, 0.0) * g; }
float sunShare(float4 e) { float pk = max(e.r, max(e.g, e.b)); return pk > 1e-5 ? saturate(e.a / pk) : 0.0; }
float3 envK(float3 N, float3 V, float mip, float keep) {
    if (camR.w < 0.5) return 0.0;
    float4 e = cube(reflect(-V, N), mip);
    return min(e.rgb * (1.0 - (1.0 - keep) * sunShare(e)), 64.0);
}
float3 envCone(float3 d, float cone, float g) {
    if (camR.w < 0.5) return 0.0;
    float4 e = cube(d, clamp(log2(max(exp2(MAXMIP) * cone / 90.0, 1.0)), 0.0, MAXMIP));
    return envGain(min(e.rgb * (1.0 - sunShare(e)), 64.0), g);
}
float fogOf(float q) { return fogC.w > 0.0 ? saturate((1.0 - exp(-fogK.x / max(q, 1e-6))) * fogK.y) : 0.0; }
float sunVisibility() {
    if (camU.w < 0.5) return 1.0;
    float4 e = cube(sun.xyz, MAXMIP - 5.0);
    float vis = saturate(e.a / 0.5) * saturate(max(e.r, max(e.g, e.b)) - 0.5);
    if (fogC.w > 0.0) vis *= 1.0 - saturate((1.0 - exp(-fogK.x * P_SUN_FOG)) * fogK.y);
    return vis;
}
// the vertex normal, or the flat one where a corner has none; turned to the viewer
float3 normalOf(VO i, float3 P, float3 V, float3 p1, float3 p2) {
    float3 N = normalize(cross(p1, p2));
    if (dot(N, P) > 0.0) N = -N;
    float l2 = dot(i.nrm.xyz, i.nrm.xyz);
    if (i.nrm.w > 0.5 && l2 > 1e-24) {
        float3 ns = i.nrm.xyz * rsqrt(l2);
        if (dot(ns, N) < 0.0) ns = -ns;
        float nv = dot(ns, V);
        if (nv < 0.05) ns = normalize(ns + V * (0.05 - nv));
        N = ns;
    }
    return N;
}
float3 shade_car(float3 Nb, float3 Nc, float3 N, float3 V, float3 L, float3 base, float3 df, float3 sunc, float3 env_base, float3 env_coat,
                 float metallic, float rough, float spec_s, float refl_s, float coat, float coat_r, float3 env_irr, float3 area) {
    float lit = lum(df);
    float3 F0 = lerp((float3)0.04, lerp(base, (float3)0.85, P_SILVER), metallic);
    float3 H = normalize(V + L); float VdotH = max(dot(V, H), 0.0);
    float NdotV = max(dot(Nb, V), 0.001), NdotL = max(dot(Nb, L), 0.0), NdotH = max(dot(Nb, H), 0.0);
    float3 spec = sunc * spec_s * lit * (D_GGX(NdotH, rough) * G_Smith(NdotV, NdotL, rough) * fresnel(F0, VdotH)) / (4.0 * NdotV * NdotL + 0.001) * NdotL;
    float3 Fr = fresnel_rk(F0, NdotV, rough, P_GRAZING);
    float env_w = saturate(2.0 * (1.0 - rough));
    float3 refl = env_base * Fr * refl_s * env_w;
    float sNdotL = max(dot(N, L), 0.0), sNdotV = max(dot(N, V), 0.0);
    float gk = log(0.5) / log(cos(P_GLOW_ANG * 0.017453292));
    float lobe = P_GLOW * pow(max(sNdotL, 1e-6), gk) * lit;
    float base_lum = lum(base);
    float amax = max(area.r, max(area.g, area.b));
    float chroma = saturate((amax - min(area.r, min(area.g, area.b))) / max(amax, 1e-4));
    float sat = P_GLOW_SAT * chroma;
    float3 base_pp = max(base_lum + (base - base_lum) * (1.0 + lobe * sat * lum(sunc)), 0.0);
    float3 wgt = (1.0 - metallic) * (1.0 - Fr * env_w);
    float3 d0 = base_pp * df * wgt;
    float achroma = (1.0 - chroma) * (1.0 - chroma);
    float3 add = base_pp * sunc * (lobe * (1.0 - sat)) * wgt + base_pp * env_irr * P_ENV_DIFFUSE * wgt + d0 * (P_VIEW_LIGHT * sNdotV * sNdotV + (P_LIGHT_GAIN - 1.0) * achroma);
    float3 room = (1.0 - d0) / max(add, 1e-4);
    float s_max = min(min(room.x, min(room.y, room.z)), 1e4);
    float knee = s_max > 0.0 ? s_max * (1.0 - exp(-1.0 / s_max)) : 0.0;
    float3 diffuse = (d0 + add * knee) * (1.0 - P_VIEW_DARK * (1.0 - sNdotV) * (1.0 - sNdotV));
    float cNdotV = max(dot(Nc, V), 0.001), cNdotL = max(dot(Nc, L), 0.0), cNdotH = max(dot(Nc, H), 0.0);
    float3 Fc = fresnel_rk((float3)COAT_F0, cNdotV, coat_r, COAT_GRAZE) * coat;
    coat_r = max(coat_r, 0.2);      // the sun's spot in it: wide enough not to flicker
    float3 spec_coat = sunc * spec_s * lit * (D_GGX(cNdotH, coat_r) * G_Smith(cNdotV, cNdotL, coat_r) * fresnel((float3)0.04, VdotH) * coat) / (4.0 * cNdotV * cNdotL + 0.001) * cNdotL;
    return (diffuse + spec + refl) * (1.0 - Fc) + spec_coat + env_coat * Fc * refl_s;
}
)HLSL"
#include "headlights_hlsl.inc"
R"HLSL(
PO PSCar(VO i) {
    float2 uv = i.uvq.xy / i.uvq.z;
    float4 albedo = tx.Sample(sm, uv);
    float2 pk = paintTx.Sample(sm2, uv);
    float3 area = tx.SampleLevel(sm, uv, 3.0).rgb;
    float3 P = i.ray / max(i.uvq.z, 1e-6);
    float3 p1 = ddx(P), p2 = ddy(P);
    float2 uv1 = ddx(uv), uv2 = ddy(uv);
    float fw = length(abs(uv1) + abs(uv2));
    float a = albedo.a * i.color.a;
    if (scr.z > 0.0 && a < scr.z) discard;
    if (fogK.z > 0.5) a = 1.0;
    // G: 0.5 neutral; above, paint darker than its band (seams: matte); below, damage
    float gv = pk.g * 255.0 - 127.5;
    float dmg = saturate(-gv / 127.5);
    float keep = pow(1.0 - saturate(gv / 127.5), P_DARK_POWER) * (1.0 - dmg);
    float3 base = albedo.rgb * (1.0 - P_DMG_DARK * dmg);
    float3 V = -normalize(P), N = normalOf(i, P, V, p1, p2);
    float rough = lerp(1.0, P_ROUGH, keep);
    const float rough_coat = COAT_R;
    // flakes in the base, a fine ripple in the coat, each only while its cells are larger than the pixels
    float3 ca = cross(p2, N), cb = cross(N, p1);
    float3 T = ca * uv1.x + cb * uv2.x, B = ca * uv1.y + cb * uv2.y;
    float im = rsqrt(max(max(dot(T, T), dot(B, B)), 1e-20)); T *= im; B *= im;
    float fk = P_FLAKE * keep * saturate(2.0 - fw * P_FLAKE_SCALE) * 0.6, pl = P_PEEL * saturate(2.0 - fw * P_PEEL_SCALE * 4.0) * 0.08;
    float2 fo = flake_offset(uv, P_FLAKE_SCALE) * fk, po = peel_offset(uv, P_PEEL_SCALE) * pl;
    float3 Nb = normalize(T * fo.x + B * fo.y + N), Nc = normalize(T * po.x + B * po.y + N);
    float vis = sunVisibility();
    float3 sunc = SUN_COL * P_SUN_REFL * vis;
    float3 env_b = envGain(envK(Nb, V, rough * MAXMIP, P_SUN_REFL * vis), sun.w);
    float3 env_c = envGain(envK(Nc, V, rough_coat * MAXMIP, P_SUN_REFL * vis), sun.w);
    float3 rgb = shade_car(Nb, Nc, N, V, sun.xyz, base, i.color.rgb, sunc, env_b, env_c, P_METAL * keep, rough, P_SPEC * keep, keep,
                           keep, rough_coat, envCone(N, 60.0, sun.w), area);
    rgb *= max(lerp(1.0, saturate(1.0 - gv / 127.5), P_SEAM), 0.0);
    rgb = lerp(albedo.rgb * i.color.rgb, rgb, pk.r);      // what the game does not paint keeps its look
    // HEAD2: the headlights on it, and the lamps' spots in the clear coat
    float gl = keep * pk.r, ks = h4.y * (0.25 + 0.75 * gl) * 20.0;
    float4 hl = headAt(P, N, V, ks, lerp(0.35, 0.08, gl));
    float2 bc = botCar(P, N, V, ks, lerp(0.35, 0.14, gl));
    rgb += albedo.rgb * hl.rgb * h4.x + headCol() * hl.w + g_bt * (albedo.rgb * bc.x * h4.x + bc.y);
#ifdef DBG
    rgb = DBG == 1 ? float3(pk.r, 1.0 - pk.r, pk.r) : DBG == 2 ? N * 0.5 + 0.5 : DBG == 3 ? envK(N, V, 0.0, 1.0) : DBG == 4 ? i.color.rgb : float3(keep, pk.r, vis);
#endif
    return Out(float4(lerp(rgb, fogC.rgb, fogOf(i.uvq.z)), a));
}
// a second pass over an intact window: the reflection adds, what is behind keeps the rest
PO PSGlass(VO i) {
    float2 uv = i.uvq.xy / i.uvq.z;
    float g = paintTx.Sample(sm2, uv).g;
    float3 P = i.ray / max(i.uvq.z, 1e-6);
    float3 p1 = ddx(P), p2 = ddy(P);
    if (g < 0.5 || camR.w < 0.5) discard;
    if (camF.w > 0.5 && dot(P, P) < 9.0) discard;      // from inside, the own windscreen does not shine
    float3 V = -normalize(P), N = normalOf(i, P, V, p1, p2);
    const float R = 0.02;
    float3 L = sun.xyz, H = normalize(V + L);
    float NdotV = max(dot(N, V), 0.001), NdotL = max(dot(N, L), 0.0), NdotH = max(dot(N, H), 0.0), VdotH = max(dot(V, H), 0.0);
    float t = 1.0 - NdotV, t2 = t * t, F = 0.04 + 0.96 * t2 * t2 * t, vis = sunVisibility();
    float3 env = envGain(envK(N, V, R * MAXMIP, P_SUN_REFL * vis), sun.w);
    float3 spec = SUN_COL * P_SUN_REFL * vis * 20.0 * lum(i.color.rgb) * (D_GGX(NdotH, R) * G_Smith(NdotV, NdotL, R) * fresnel((float3)0.04, VdotH)) / (4.0 * NdotV * NdotL + 0.001) * NdotL;
    float gb = botCar(P, N, V, h4.y * 20.0, 0.05).y;
    spec += headCol() * headAt(P, N, V, h4.y * 20.0, 0.05).w + g_bt * gb;
    float clear = 1.0 - fogOf(i.uvq.z);
    return Out(float4((env * F + spec) * clear, F * clear));
}
// the game's own reflection layer: only off the paint and the windows, which have the real one
PO PSMask(VO i) {
    float2 pk = paintTx.Sample(sm2, i.aux.xy / max(i.aux.z, 1e-6));
    float4 r = tx.Sample(sm, i.uvq.xy / i.uvq.z) * i.color;
    if (scr.z > 0.0 && r.a < scr.z) discard;
    if (fogK.z > 0.5) r.a = 1.0;
    float glass = pk.g > 0.9 ? 1.0 : abs(pk.g - 100.0 / 255.0) < 0.03 ? 0.75 : 0.0;
    r.a *= 1.0 - max(pk.r, camR.w > 0.5 ? glass : 0.0);
    return Out(float4(lerp(r.rgb, fogC.rgb, fogOf(i.uvq.z)), r.a));
}
)HLSL";

template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }
int g_level = -1;               // reflections
bool g_ready = false, g_failed = false, g_armed = false;
int g_faces = 0;
ID3D11VertexShader* g_vs = nullptr;
ID3D11PixelShader* g_ps[4] = {};
ID3D11Buffer* g_cb = nullptr;
ID3D11SamplerState* g_sam = nullptr;
ID3D11BlendState* g_premul = nullptr;
ID3D11Texture2D *g_cube = nullptr, *g_depth = nullptr;
ID3D11ShaderResourceView* g_cubeSrv = nullptr;
ID3D11RenderTargetView* g_face[6] = {};
ID3D11DepthStencilView* g_dsv = nullptr;
ID3D11RenderTargetView* g_keepRtv = nullptr;
ID3D11DepthStencilView* g_keepDsv = nullptr;
struct Map { ID3D11Texture2D* t; ID3D11ShaderResourceView* srv; int w, h, kind; bool wheel; } g_map[kSlots];

float F32(uint32_t a) { float f; memcpy(&f, g_mem + a, 4); return f; }
uint32_t U32(uint32_t a) { uint32_t v; memcpy(&v, g_mem + a, 4); return v; }
bool Menu() { return U32(0x0065B928u) != 0; }

bool Setup() {
    if (g_ready) return true;
    if (g_failed || !g_dx.device) return false;
    ID3D11Device* d = g_dx.device;
    D3D_SHADER_MACRO defs[9] = {};
    int nd = 0;
    static const char* const knobs[] = {"COAT_R", "COAT_F0", "COAT_GRAZE", "VIEW_LIGHT", "LIGHT_GAIN"};      // for trying out
    for (const char* n : knobs) if (const char* e = getenv(n)) defs[nd++] = {n, e};
    if (const char* e = getenv("PAINTDBG")) defs[nd++] = {"DBG", e};
    const char* names[4] = {"VSCar", "PSCar", "PSGlass", "PSMask"};
    bool ok = true;
    for (int i = 0; i < 4 && ok; ++i) {
        ID3DBlob *b = nullptr, *e = nullptr;
        ok = SUCCEEDED(D3DCompile(kSrc, sizeof kSrc - 1, "car_fx", defs, nullptr, names[i], i ? "ps_4_0" : "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &b, &e));
        if (!ok) { Log("REFLECT1: %s: %s", names[i], e ? (const char*)e->GetBufferPointer() : "?"); fprintf(stderr, "[reflect] %s: %s\n", names[i], e ? (const char*)e->GetBufferPointer() : "?"); }
        else ok = SUCCEEDED(i ? d->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_ps[i])
                              : d->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_vs));
        Rel(b); Rel(e);
    }
    D3D11_BUFFER_DESC bd = {sizeof(CarConstants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    ok = ok && SUCCEEDED(d->CreateBuffer(&bd, nullptr, &g_cb));
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.MaxLOD = D3D11_FLOAT32_MAX;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    ok = ok && SUCCEEDED(d->CreateSamplerState(&sd, &g_sam));
    D3D11_BLEND_DESC b = {};
    b.IndependentBlendEnable = TRUE;
    for (int i = 0; i < 2; ++i) {
        auto& r = b.RenderTarget[i];
        r.BlendEnable = TRUE; r.SrcBlend = i ? D3D11_BLEND_ZERO : D3D11_BLEND_ONE; r.DestBlend = D3D11_BLEND_INV_SRC_ALPHA; r.BlendOp = D3D11_BLEND_OP_ADD;
        r.SrcBlendAlpha = D3D11_BLEND_ZERO; r.DestBlendAlpha = D3D11_BLEND_ONE; r.BlendOpAlpha = D3D11_BLEND_OP_ADD; r.RenderTargetWriteMask = 7;
    }
    ok = ok && SUCCEEDED(d->CreateBlendState(&b, &g_premul));
    D3D11_TEXTURE2D_DESC t = {};
    t.Width = t.Height = kSize; t.MipLevels = kMips; t.ArraySize = 6; t.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; t.SampleDesc.Count = 1;
    t.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; t.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE | D3D11_RESOURCE_MISC_GENERATE_MIPS;
    ok = ok && SUCCEEDED(d->CreateTexture2D(&t, nullptr, &g_cube)) && SUCCEEDED(d->CreateShaderResourceView(g_cube, nullptr, &g_cubeSrv));
    for (int f = 0; f < 6 && ok; ++f) {
        D3D11_RENDER_TARGET_VIEW_DESC v = {};
        v.Format = t.Format; v.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY; v.Texture2DArray.FirstArraySlice = (UINT)f; v.Texture2DArray.ArraySize = 1;
        ok = SUCCEEDED(d->CreateRenderTargetView(g_cube, &v, &g_face[f]));
    }
    t.MipLevels = t.ArraySize = 1; t.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; t.BindFlags = D3D11_BIND_DEPTH_STENCIL; t.MiscFlags = 0;
    ok = ok && SUCCEEDED(d->CreateTexture2D(&t, nullptr, &g_depth)) && SUCCEEDED(d->CreateDepthStencilView(g_depth, nullptr, &g_dsv));
    if (!ok) { g_failed = true; Log("REFLECT1: could not be set up, off"); fprintf(stderr, "[reflect] set-up failed, off\n"); return false; }
    // additive lights go above white in the cube; lit lamp panels too where it is dark
    Draw_ConfigureEmissive(5.0f, 0.6f, 2.0f);
    Draw_ConfigureEmissiveOpaque(4.0f, 0.85f, 4.0f);
    g_ready = true;
    Log("REFLECT1: on, level %d", g_level);
    return true;
}
}  // namespace

extern "C" int r_reflections(void) {
    if (g_level < 0) {
        const char* e = getenv("REFLECTIONS");
        g_level = e && *e ? atoi(e) : ReadDisplayIniInt("reflections", 1);
        if (g_level < 0) g_level = 0;
        if (g_level > 6) g_level = 6;
    }
    return g_failed ? 0 : g_level;
}
// One face of the scenery costs the game's thread about 2 ms: every frame while the frame has that to spare before the screen's next
// refresh, else every third frame.
static double g_work = 0, g_faceMs = 2.0, g_faceNow = 0, g_edge = 0;
static int g_every = 1;
static double NowMs() { static LARGE_INTEGER f; LARGE_INTEGER t; if (!f.QuadPart) QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t); return t.QuadPart * 1000.0 / f.QuadPart; }
void CarFx_FrameEdge(bool begin) {              // round the page flip, whose wait for the screen is no work
    const double t = NowMs();
    if (!begin) { g_edge = t; return; }
    const double w = t - g_edge - g_faceNow;
    g_faceNow = 0;
    if (g_edge > 0 && w > 0 && w < 100) g_work = g_work > 0 ? g_work * 0.95 + w * 0.05 : w;
}
extern "C" int r_cube_faces_per_frame(void) {
    static double period = 0; static int log = -1, n = 0;
    if (period == 0) {
        DEVMODEW m = {}; m.dmSize = sizeof m;
        const bool ok = EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &m) && m.dmDisplayFrequency >= 30;
        period = 1000.0 / (ok ? m.dmDisplayFrequency : 60);
        log = getenv("CUBELOG") != nullptr;
    }
    const double need = g_work + g_faceMs;
    if (need > period * 0.95) g_every = 3; else if (need < period * 0.85) g_every = 1;
    static int tick = 0;
    if (log && ++n % 600 == 0) fprintf(stderr, "[cube] work %.2f ms, a face %.2f ms, the screen's %.2f ms: every %d\n", g_work, g_faceMs, period, g_every);
    if (g_every > 1 && g_faces >= 6 && ++tick % g_every) return 0;
    return r_reflections();
}
extern "C" void r_cube_face_cost(double ms) {
    g_faceMs = g_faceMs * 0.95 + ms * 0.05;
    g_faceNow += ms * r_reflections();
}
extern "C" void r_cube_reset(void) { g_faces = 0; }
extern "C" void r_reflection_next(void) { g_armed = true; }
extern "C" void r_capture_target(int face) {
    Draw_FlushGlass();
    if (!Setup()) return;
    ID3D11DeviceContext* c = g_dx.context;
    ID3D11ShaderResourceView* no[2] = {};
    if (face >= 0 && face < 6) {
        if (!g_carFxCapture) { g_keepRtv = g_dx.rtv; g_keepDsv = g_dx.dsv; }
        c->PSSetShaderResources(1, 2, no);
        g_dx.rtv = g_face[face]; g_dx.dsv = g_dsv;
        c->OMSetRenderTargets(1, &g_dx.rtv, g_dx.dsv);
        g_carFxCapture = g_dx.captureAlphaMask = true;
        DX11_SetAuxiliaryTargetSize(g_dx, kSize, kSize);
        DX11_ApplyGpuViewport(g_dx);
        DX11_Clear(g_dx, false);
    } else if (g_carFxCapture) {
        g_dx.rtv = g_keepRtv; g_dx.dsv = g_keepDsv;
        g_carFxCapture = g_dx.captureAlphaMask = false;
        g_dx.captureClearAlpha = g_dx.captureOpaqueGain = g_dx.sunSpriteDraw = false;
        DX11_SetAuxiliaryTargetSize(g_dx, 0, 0);
        Bloom_BindTargets(g_dx);
        DX11_ApplyGpuViewport(g_dx);
    }
    State_ReapplyClip();
    State_ApplyBlend();
    DX11_MarkScreenCBDirty(g_dx);
}
extern "C" void r_capture_phase(int clearAlpha, int opaqueGain) {
    if (!g_carFxCapture) return;
    g_dx.captureClearAlpha = clearAlpha != 0; g_dx.captureOpaqueGain = opaqueGain != 0;
    State_ApplyBlend();
}
extern "C" void r_capture_mips(int face) {
    if (!g_ready) return;
    g_dx.context->GenerateMips(g_cubeSrv);
    ++g_faces;
    static int dump = -1;                    // CUBEDUMP=<n>: the n-th whole cube as pictures (tests)
    if (dump < 0) { const char* e = getenv("CUBEDUMP"); dump = e ? atoi(e) : 0; }
    if (!dump || g_faces != dump * 6) return;
    D3D11_TEXTURE2D_DESC t; g_cube->GetDesc(&t);
    t.Usage = D3D11_USAGE_STAGING; t.BindFlags = 0; t.CPUAccessFlags = D3D11_CPU_ACCESS_READ; t.MiscFlags = 0;
    ID3D11Texture2D* s = nullptr;
    if (FAILED(g_dx.device->CreateTexture2D(&t, nullptr, &s))) return;
    g_dx.context->CopyResource(s, g_cube);
    char dir[MAX_PATH] = ".", path[MAX_PATH + 32]; GetEnvironmentVariableA("DX11Z_OUT", dir, MAX_PATH);
    snprintf(path, sizeof path, "%s\\cube.rgba16f", dir);
    if (FILE* f = fopen(path, "wb")) {
        for (UINT k = 0; k < 6; ++k) {
            D3D11_MAPPED_SUBRESOURCE m;
            if (FAILED(g_dx.context->Map(s, k * kMips, D3D11_MAP_READ, 0, &m))) break;
            for (int y = 0; y < kSize; ++y) fwrite((char*)m.pData + (size_t)y * m.RowPitch, 8, kSize, f);
            g_dx.context->Unmap(s, k * kMips);
        }
        fclose(f);
    }
    s->Release();
}

ID3D11ShaderResourceView* CarFx_Cube() { return g_ready && g_faces >= 6 ? g_cubeSrv : nullptr; }
bool CarFx_On() { return r_reflections() > 0; }
bool CarFx_Drawing() { return g_level != 0 && !g_carFxCapture && CarFx_On() && (State_RaceVideoMode() || Menu()); }
bool CarFx_IsWheel(int slot) { return slot >= 0 && slot < kSlots && g_map[slot].wheel; }
int  CarFx_Kind(int slot) { return slot >= 0 && slot < kSlots ? g_map[slot].kind : 0; }
bool CarFx_TakeArmed() { const bool a = g_armed; g_armed = false; return a; }

void CarFx_Constants(CarConstants& k) {
    memset(&k, 0, sizeof k);
    const uint32_t eagl = U32(0x0069E0D4u), engine = U32(0x00628130u);
    const uint32_t view = engine ? U32(engine + 0x10) : 0, cam = view ? U32(view + 0x0C) : 0;
    const bool menu = Menu();
    if (eagl && cam) {
        memcpy(k.camR, g_mem + view + 0xE8, 12); memcpy(k.camU, g_mem + view + 0xF4, 12); memcpy(k.camF, g_mem + view + 0x100, 12);
        k.camR[3] = g_faces >= 6 ? 1.0f : 0.0f;
        k.camU[3] = menu ? 0.0f : k.camR[3];
        k.camF[3] = !menu && *(int16_t*)(g_mem + 0x00627F3Cu) == 1 ? 1.0f : 0.0f;
        k.proj[0] = F32(cam + 0x148); k.proj[1] = -F32(cam + 0x15C); k.proj[2] = -F32(cam + 0x168); k.proj[3] = -F32(cam + 0x16C);
        k.vp[0] = F32(eagl + 0x38); k.vp[1] = F32(eagl + 0x3C); k.vp[2] = F32(eagl + 0x2C); k.vp[3] = F32(eagl + 0x30);
        static const float up[3] = {0.0f, 1.0f, 0.0f};
        const float* s = menu ? up : g_paint_sun;
        const float v[3] = {k.camR[0] * s[0] + k.camR[1] * s[1] + k.camR[2] * s[2], k.camU[0] * s[0] + k.camU[1] * s[1] + k.camU[2] * s[2],
                            -(k.camF[0] * s[0] + k.camF[1] * s[1] + k.camF[2] * s[2])};
        const float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        for (int i = 0; i < 3; ++i) k.sun[i] = l > 1e-6f ? v[i] / l : up[i];
    }
    for (int i = 0; i < 2; ++i) { if (fabsf(k.proj[i]) < 1e-6f) k.proj[i] = 1.0f; if (fabsf(k.vp[i + 2]) < 1e-6f) k.vp[i + 2] = 1.0f; }
    k.sun[3] = menu ? 0.5f : 9.0f;
    k.screen[0] = (float)g_dx.logicalW; k.screen[1] = (float)g_dx.logicalH; k.screen[2] = g_dx.alphaRef; k.screen[3] = g_dx.depthBias;
    if (g_dx.hardCutoutActive && k.screen[2] < 128.0f / 255.0f) k.screen[2] = 128.0f / 255.0f;
    const uint32_t f = g_dx.fogColorArgb;
    k.fog[0] = (float)((f >> 16) & 255) / 255.0f; k.fog[1] = (float)((f >> 8) & 255) / 255.0f; k.fog[2] = (float)(f & 255) / 255.0f;
    k.fog[3] = g_dx.fogEnabled && g_dx.fogDensity > 0.0f ? 1.0f : 0.0f;
    k.fogK[0] = g_dx.fogDensity; k.fogK[1] = g_dx.fogScale; k.fogK[2] = g_dx.hardCutoutActive ? 1.0f : 0.0f;
}

bool CarFx_Begin(int kind, const CarConstants& k, int paintSlot) {
    if (kind < 1 || kind > 3 || paintSlot < 0 || paintSlot >= kSlots || !g_map[paintSlot].srv || !Setup()) return false;
    ID3D11DeviceContext* c = g_dx.context;
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(c->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return false;
    memcpy(m.pData, &k, sizeof k);
    c->Unmap(g_cb, 0);
    ID3D11ShaderResourceView* t[2] = {g_map[paintSlot].srv, g_cubeSrv};
    c->VSSetShader(g_vs, nullptr, 0); c->PSSetShader(g_ps[kind], nullptr, 0);
    c->VSSetConstantBuffers(1, 1, &g_cb); c->PSSetConstantBuffers(1, 1, &g_cb);
    c->PSSetShaderResources(1, 2, t); c->PSSetSamplers(1, 1, &g_sam);
    Head_BindForCars();
    if (kind == CARFX_GLASS) DX11_SetBlend(g_dx, g_premul);
    return true;
}
void CarFx_End() {
    g_dx.context->VSSetShader(g_dx.vertexShader, nullptr, 0);
    g_dx.context->PSSetShader(g_dx.boundPS ? g_dx.boundPS : g_dx.pixelShaderTex, nullptr, 0);
}
void CarFx_Shutdown() {
    CarPaint_OnResetAll();
    Rel(g_vs); for (auto*& p : g_ps) Rel(p);
    Rel(g_cb); Rel(g_sam); Rel(g_premul); Rel(g_cubeSrv); for (auto*& p : g_face) Rel(p);
    Rel(g_cube); Rel(g_dsv); Rel(g_depth);
    g_ready = false; g_faces = 0;
}

// ---- the pages' maps, made as a texture goes up ----
void CarPaint_OnFree(int s) { if (s >= 0 && s < kSlots) { Rel(g_map[s].srv); Rel(g_map[s].t); g_map[s] = {}; } }
void CarPaint_OnResetAll() { for (int i = 0; i < kSlots; ++i) CarPaint_OnFree(i); }
void CarPaint_OnUpload(int slot, const void* data, int w, int h, int fmt, const char*) {
    if (slot < 0 || slot >= kSlots || !data || (!CarFx_On() && !Ground_On())) return;
    Map& m = g_map[slot];
    uint8_t* rg = w > 0 && h > 0 ? (uint8_t*)malloc((size_t)w * h * 2) : nullptr;
    const int kind = rg ? paint_map((uint32_t)((const uint8_t*)data - g_mem), w, h, fmt, rg) : 0;
    m.kind = 0; m.wheel = kind == 4;
    if (CarFx_On() && (kind == 1 || kind == 2)) {
        if (!m.t || m.w != w || m.h != h) {
            CarPaint_OnFree(slot);
            D3D11_TEXTURE2D_DESC t = {};
            t.Width = (UINT)w; t.Height = (UINT)h; t.MipLevels = t.ArraySize = 1; t.Format = DXGI_FORMAT_R8G8_UNORM; t.SampleDesc.Count = 1;
            t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (SUCCEEDED(g_dx.device->CreateTexture2D(&t, nullptr, &m.t))) g_dx.device->CreateShaderResourceView(m.t, nullptr, &m.srv);
            m.w = w; m.h = h;
        }
        if (m.srv) { g_dx.context->UpdateSubresource(m.t, 0, nullptr, rg, (UINT)w * 2, 0); m.kind = kind == 1 ? CARFX_PAINT : CARFX_GLASS; }
    }
    free(rg);
}

// ---- the capture's lamps (dx11_draw.cpp UpdateEmissive) ----
bool SceneProbe_Active() { return g_carFxCapture; }
bool SceneProbe_CubemapHdr() { return g_carFxCapture; }
float CarShading_SectionAmbient() {
    const uint32_t sky = U32(0x006115CCu);
    return sky ? 0.299f * F32(sky + 0x1C) + 0.587f * F32(sky + 0x20) + 0.114f * F32(sky + 0x24) : -1.0f;
}
