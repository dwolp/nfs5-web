#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "ground_fx.h"
#include "bloom.h"
#include "car_fx.h"
#include "dx11_device.h"
#include "log.h"

extern "C" uint8_t* g_mem;
extern "C" int pu_shadow_cars(float* o, uint32_t* id, int max, float* sun);     // runtime/pu_paint.c
extern "C" int pu_player_speed(float* v);       // runtime/pu_paint.c: the player's car's velocity, world, m/s
extern "C" int pu_weather_overcast(void);                                       // runtime/pu_daytime.c
extern "C" float r_scene_dark(void);
extern "C" float pu_rain(void);                                                 // runtime/pu_night.c

namespace {
const int kCars = 8, kTile = 256;
struct GroundConstants { float up[4], x[4], z[4], m[3][4], pp[4], pv[4], ps[4], zb[4], n[4], w[3][4], turn[kCars][4], car[kCars][7][4]; };
const char kSrc[] = R"HLSL(
cbuffer S : register(b0) { float4 a, b, s, c; };     // the tile's axes in the car's frame; s.w half size; c the middle
struct O { float4 pos : SV_POSITION; float h : TEXCOORD0; };
O VS(float3 p : POSITION) { O o; float3 q = p - c.xyz; o.h = dot(s.xyz, q); o.pos = float4(dot(a.xyz, q) / s.w, -dot(b.xyz, q) / s.w, 0.5 - o.h * 0.1, 1.0); return o; }
float2 PS(O i) : SV_Target { return float2(1.0, i.h); }
)HLSL";
// the ground rushing by: every point of the last picture smeared along its way across the screen in a sixtieth of a second, by its depth;
// only the car's travel counts, not the camera's turns; the cars themselves stay sharp
const char kBlur[] = R"HLSL(
cbuffer B : register(b0) { float4 d, proj, vp, ps, zb, e[8], r[24], g; };     // d: the camera's way (its own axes; w: cars); e, r: the cars' boxes and frames
Texture2D tx : register(t0); SamplerState sam : register(s0);
#ifdef MS
Texture2DMS<float> dx : register(t1);
float Z(int2 p) { return dx.Load(p, 0); }
#else
Texture2D<float> dx : register(t1);
float Z(int2 p) { return dx.Load(int3(p, 0)); }
#endif
float4 VS(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0, 1); }
float3 At(float2 px) {
    float w = zb.y / max(zb.x - Z(int2(px)), 1e-7);
    float2 l = float2((px.x / zb.z - ps.x) / ps.y / ps.z, px.y / zb.w / ps.w), s = (l - vp.xy) / vp.zw;
    return float3((s.x - proj.z) / proj.x, -(s.y - proj.w) / proj.y, -1.0) * w;
}
float2 Px(float3 P) {
    float2 s = float2(P.x * proj.x, -P.y * proj.y) / -P.z + proj.zw, l = s * vp.zw + vp.xy;
    return float2((ps.x + l.x * ps.z * ps.y) * zb.z, l.y * ps.w * zb.w);
}
bool Car(float3 P, int n) {
    if (d.w >= 100.0 && P.z > -2.5) return true;          // the driver's view: the car's inside
    [loop] for (int k = 0; k < n; ++k) {
        float3 l = float3(dot(r[3 * k].xyz, P) + r[3 * k].w, dot(r[3 * k + 1].xyz, P) + r[3 * k + 1].w, dot(r[3 * k + 2].xyz, P) + r[3 * k + 2].w);
        // the camera in the car: everything near is the car's, but not the ground
        if (k == 0 && P.z > -2.5 && abs(r[0].w) < e[0].x + 0.4 && r[2].w > e[0].z - 0.5 && r[2].w < e[0].w + 0.5 && r[1].w < e[0].y + 1.9 && l.y > e[0].y + 0.12) return true;
        if (abs(l.x) < e[k].x + 0.3 && l.y > e[k].y + 0.05 && l.y < e[k].y + 1.75 && l.z > e[k].z - 0.35 && l.z < e[k].w + 0.35) return true;
    }
    return false;
}
// a rainy sky over a track made for the sun: g = how much, the haze's share by the distance (0 under a roof), how dark it is
float4 Grey(float4 c, float3 P) {
    if (g.x <= 0.0) return c;
    float w = -P.z, l = dot(c.rgb, float3(0.299, 0.587, 0.114)), far = 1.0 - exp(-w * 0.0035), sky = smoothstep(500.0, 900.0, w);
    float3 mist = lerp(float3(0.57, 0.61, 0.65), float3(0.055, 0.065, 0.085), g.z);
    float3 flat = lerp(c.rgb, l * float3(0.95, 1.0, 1.05), 0.38) * lerp(0.86, 0.95, g.z);
    return float4(lerp(c.rgb, lerp(flat, mist * lerp(1.0, 0.72 + 0.5 * l, sky), lerp(far * 0.80, 0.90, sky) * g.y), g.x), c.a);
}
float4 PS(float4 pos : SV_Position) : SV_Target {
    float4 c = tx.SampleLevel(sam, pos.xy / zb.zw, 0);
    float3 P = At(pos.xy);
    if (P.z < -400.0 || Car(P, (int)d.w % 100) || dot(d.xyz, d.xyz) < 1e-8) { if (g.x <= 0.0) discard; return Grey(c, P); }
    float3 Q = P + d.xyz;
    if (Q.z > 0.35 * P.z) Q = P + d.xyz * (0.65 * -P.z / max(Q.z - P.z, 1e-3));      // not through the camera
    float2 v = Px(Q) - pos.xy;
    float len = length(v), most = 0.045 * zb.z; if (len > most) { v *= most / len; len = most; }
    if (len < 1.0) { if (g.x <= 0.0) discard; return Grey(c, P); }
    float j = frac(52.9829189 * frac(dot(floor(pos.xy), float2(0.06711056, 0.00583715)))) - 0.5, lod = clamp(log2(len / 14.0), 0.0, 3.0);
    float4 acc = float4(c.rgb, 1.0);
    [loop] for (int i = 0; i < 14; ++i) {
        float2 q = pos.xy + v * ((i + 0.5 + 0.7 * j) / 14.0 - 0.5);
        if (q.x < ps.x * zb.z || q.x > (ps.x + ps.y) * zb.z || any(q < 0.0) || q.y >= zb.w) continue;
        if (Car(At(q), min((int)d.w % 100, 4))) continue;
        acc += float4(tx.SampleLevel(sam, q / zb.zw, lod).rgb, 1.0);
    }
    return Grey(float4(acc.rgb / acc.w, c.a), P);
}
)HLSL";
struct BlurConstants { float d[4], proj[4], vp[4], ps[4], zb[4], e[kCars][4], r[kCars][3][4], g[4]; };
float g_over = 0, g_roof = 0, g_roofTo = 0;         // the grey sky's share, the roof over the road ahead
struct Shape { uint32_t id; ID3D11Buffer* vb; int n; float dist; long seen; } g_shape[48];
struct Car { uint32_t id; float turn[4], pos[3], row[9], w, y0, z0, z1, dist; int shape; } g_car[kCars];
int g_nCars = 0, g_shadows = -1, g_wetOn = -1, g_blurOn = -1;
float g_sun[4];
float g_wet = -1;
long g_frame = 0;
bool g_ready = false, g_failed = false, g_sceneDone = false, g_haveScene = false;
GroundConstants g_k;
GroundView g_first, g_kept;
float g_A = 65536.0f / 65535.0f, g_B = 65536.0f / 65535.0f; bool g_abKnown = false;
ID3D11Buffer *g_cb = nullptr, *g_scb = nullptr, *g_box = nullptr; int g_boxN = 0;
ID3D11VertexShader* g_vs = nullptr; ID3D11PixelShader* g_ps = nullptr; ID3D11InputLayout* g_il = nullptr;
ID3D11Texture2D *g_atlas = nullptr, *g_atlasD = nullptr, *g_scene = nullptr, *g_depth = nullptr;
ID3D11RenderTargetView* g_atlasRtv = nullptr; ID3D11DepthStencilView* g_atlasDsv = nullptr;
ID3D11ShaderResourceView *g_atlasSrv = nullptr, *g_sceneSrv = nullptr, *g_depthSrv = nullptr;
ID3D11RasterizerState* g_rs = nullptr; ID3D11DepthStencilState* g_ds = nullptr; ID3D11BlendState* g_none = nullptr; ID3D11SamplerState* g_sam = nullptr;
ID3D11VertexShader* g_bvs = nullptr; ID3D11PixelShader* g_bps = nullptr; ID3D11Buffer* g_bcb = nullptr; bool g_blurFailed = false;
float g_way[3], g_moving = 0; double g_then = 0; float g_thenPos[3];       // the camera's way in a second, how much it goes with the car
UINT g_sceneW = 0, g_sceneH = 0;
// the mesh being picked up
uint32_t g_want = 0; Car g_wantCar; std::vector<float> g_pick;

template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }
float Dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
uint32_t U32(uint32_t a) { uint32_t v; memcpy(&v, g_mem + a, 4); return v; }
bool Shadows() { if (g_shadows < 0) { const char* e = getenv("CAR_SHADOWS"); g_shadows = e && *e ? atoi(e) : ReadDisplayIniInt("car_shadows", 1); } return g_shadows > 0 && !g_failed; }
bool WetOn() { if (g_wetOn < 0) { const char* e = getenv("WET_ROADS"); g_wetOn = e && *e ? atoi(e) : ReadDisplayIniInt("wet_roads", 1); } return g_wetOn > 0 && !g_failed; }

int BlurOn() { if (g_blurOn < 0) { const char* e = getenv("SPEED_BLUR"); g_blurOn = e && *e ? atoi(e) : ReadDisplayIniInt("speed_blur", 1); } return g_failed ? 0 : g_blurOn; }

void Box(std::vector<float>& v, float x, float y0, float y1, float z0, float z1) {
    static const int f[36] = {0,1,2,2,1,3, 4,6,5,5,6,7, 0,4,1,1,4,5, 2,3,6,6,3,7, 0,2,4,4,2,6, 1,5,3,3,5,7};
    for (int i : f) { v.push_back(i & 1 ? x : -x); v.push_back(i & 2 ? y1 : y0); v.push_back(i & 4 ? z1 : z0); }
}
ID3D11Buffer* MakeVb(const std::vector<float>& v) {
    D3D11_BUFFER_DESC bd = {(UINT)(v.size() * 4), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0};
    D3D11_SUBRESOURCE_DATA sd = {v.data(), 0, 0};
    ID3D11Buffer* b = nullptr; g_dx.device->CreateBuffer(&bd, &sd, &b); return b;
}
bool Setup() {
    if (g_ready) return true;
    if (g_failed || !g_dx.device) return false;
    ID3D11Device* d = g_dx.device;
    ID3DBlob *v = nullptr, *p = nullptr, *e = nullptr;
    bool ok = SUCCEEDED(D3DCompile(kSrc, sizeof kSrc - 1, "ground", nullptr, nullptr, "VS", "vs_4_0", 0, 0, &v, &e)) &&
              SUCCEEDED(D3DCompile(kSrc, sizeof kSrc - 1, "ground", nullptr, nullptr, "PS", "ps_4_0", 0, 0, &p, &e));
    if (!ok && e) fprintf(stderr, "[ground] %s\n", (const char*)e->GetBufferPointer());
    const D3D11_INPUT_ELEMENT_DESC il = {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
    ok = ok && SUCCEEDED(d->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &g_vs)) &&
         SUCCEEDED(d->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &g_ps)) &&
         SUCCEEDED(d->CreateInputLayout(&il, 1, v->GetBufferPointer(), v->GetBufferSize(), &g_il));
    Rel(v); Rel(p); Rel(e);
    D3D11_BUFFER_DESC bd = {sizeof(GroundConstants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    ok = ok && SUCCEEDED(d->CreateBuffer(&bd, nullptr, &g_cb));
    bd.ByteWidth = 64; ok = ok && SUCCEEDED(d->CreateBuffer(&bd, nullptr, &g_scb));
    D3D11_TEXTURE2D_DESC t = {};
    t.Width = 4 * kTile; t.Height = 2 * kTile; t.MipLevels = 5; t.ArraySize = 1; t.Format = DXGI_FORMAT_R16G16_FLOAT; t.SampleDesc.Count = 1;
    t.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; t.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    ok = ok && SUCCEEDED(d->CreateTexture2D(&t, nullptr, &g_atlas)) && SUCCEEDED(d->CreateRenderTargetView(g_atlas, nullptr, &g_atlasRtv)) &&
         SUCCEEDED(d->CreateShaderResourceView(g_atlas, nullptr, &g_atlasSrv));
    t.MipLevels = 1; t.Format = DXGI_FORMAT_D32_FLOAT; t.BindFlags = D3D11_BIND_DEPTH_STENCIL; t.MiscFlags = 0;
    ok = ok && SUCCEEDED(d->CreateTexture2D(&t, nullptr, &g_atlasD)) && SUCCEEDED(d->CreateDepthStencilView(g_atlasD, nullptr, &g_atlasDsv));
    D3D11_RASTERIZER_DESC rd = {}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = FALSE;
    ok = ok && SUCCEEDED(d->CreateRasterizerState(&rd, &g_rs));
    D3D11_DEPTH_STENCIL_DESC dd = {}; dd.DepthEnable = TRUE; dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; dd.DepthFunc = D3D11_COMPARISON_LESS;
    ok = ok && SUCCEEDED(d->CreateDepthStencilState(&dd, &g_ds));
    D3D11_BLEND_DESC b = {}; b.RenderTarget[0].RenderTargetWriteMask = 15;
    ok = ok && SUCCEEDED(d->CreateBlendState(&b, &g_none));
    D3D11_SAMPLER_DESC sd = {}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.MaxLOD = D3D11_FLOAT32_MAX;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    ok = ok && SUCCEEDED(d->CreateSamplerState(&sd, &g_sam));
    if (ok) {       // a car not seen whole yet
        std::vector<float> v3; Box(v3, 0.86f, -0.5f, 0.1f, -2.1f, 2.1f); Box(v3, 0.62f, 0.1f, 0.6f, -1.2f, 0.7f);
        g_box = MakeVb(v3); g_boxN = (int)v3.size() / 3; ok = g_box != nullptr;
    }
    if (!ok) { g_failed = true; Log("GROUND1: could not be set up, off"); fprintf(stderr, "[ground] set-up failed, off\n"); return false; }
    return g_ready = true;
}
int ShapeOf(uint32_t id) { for (int i = 0; i < 48; ++i) if (g_shape[i].id == id) { g_shape[i].seen = g_frame; return i; } return -1; }

// the cars as the sun sees them
void DrawTiles() {
    ID3D11DeviceContext* c = g_dx.context;
    ID3D11VertexShader* vs = nullptr; ID3D11PixelShader* ps = nullptr; ID3D11InputLayout* il = nullptr; ID3D11RasterizerState* rs = nullptr;
    ID3D11DepthStencilState* ds = nullptr; UINT ref = 0; D3D11_PRIMITIVE_TOPOLOGY topo; ID3D11Buffer* cb0 = nullptr;
    D3D11_VIEWPORT vps[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]; UINT nvp = ARRAYSIZE(vps);
    c->VSGetShader(&vs, nullptr, nullptr); c->PSGetShader(&ps, nullptr, nullptr); c->IAGetInputLayout(&il); c->IAGetPrimitiveTopology(&topo);
    c->RSGetState(&rs); c->OMGetDepthStencilState(&ds, &ref); c->RSGetViewports(&nvp, vps); c->VSGetConstantBuffers(0, 1, &cb0);
    ID3D11ShaderResourceView* no = nullptr; c->PSSetShaderResources(4, 1, &no);
    static const float zero[4] = {};
    c->ClearRenderTargetView(g_atlasRtv, zero); c->ClearDepthStencilView(g_atlasDsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
    c->OMSetRenderTargets(1, &g_atlasRtv, g_atlasDsv);
    c->OMSetBlendState(g_none, nullptr, 0xFFFFFFFF); c->OMSetDepthStencilState(g_ds, 0); c->RSSetState(g_rs);
    c->IASetInputLayout(g_il); c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(g_vs, nullptr, 0); c->PSSetShader(g_ps, nullptr, 0); c->VSSetConstantBuffers(0, 1, &g_scb);
    for (int i = 0; i < g_nCars; ++i) {
        const Car& a = g_car[i];
        float k[16];
        memcpy(k, g_k.car[i][3], 48); k[12] = 0; k[13] = a.y0 + 0.6f; k[14] = 0.5f * (a.z0 + a.z1); k[15] = 0;
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(c->Map(g_scb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) continue;
        memcpy(m.pData, k, 64); c->Unmap(g_scb, 0);
        const D3D11_VIEWPORT vp = {(float)(i % 4 * kTile), (float)(i / 4 * kTile), (float)kTile, (float)kTile, 0, 1};
        c->RSSetViewports(1, &vp);
        ID3D11Buffer* vb = a.shape >= 0 ? g_shape[a.shape].vb : g_box; UINT stride = 12, off = 0;
        c->IASetVertexBuffers(0, 1, &vb, &stride, &off);
        c->Draw((UINT)(a.shape >= 0 ? g_shape[a.shape].n : g_boxN), 0);
    }
    Bloom_BindTargets(g_dx);
    c->GenerateMips(g_atlasSrv);
    c->VSSetShader(vs, nullptr, 0); c->PSSetShader(ps, nullptr, 0); c->IASetInputLayout(il); c->IASetPrimitiveTopology(topo);
    c->RSSetState(rs); c->OMSetDepthStencilState(ds, ref); c->RSSetViewports(nvp, vps); c->VSSetConstantBuffers(0, 1, &cb0);
    c->OMSetBlendState(g_dx.boundBlend, nullptr, 0xFFFFFFFF);
    Rel(vs); Rel(ps); Rel(il); Rel(rs); Rel(ds); Rel(cb0);
}
// camera space -> a car's own frame
void Frame(const GroundView& v, const Car& a, float (*o)[4]) {
    const float d[3] = {v.pos[0] - a.pos[0], v.pos[1] - a.pos[1], v.pos[2] - a.pos[2]};
    for (int r = 0; r < 3; ++r) { const float* q = a.row + 3 * r; o[r][0] = Dot(q, v.R); o[r][1] = Dot(q, v.U); o[r][2] = -Dot(q, v.F); o[r][3] = Dot(q, d); }
}
void Travel(const GroundView& v) {
    float vel[3]; const bool have = pu_player_speed(vel) != 0;
    LARGE_INTEGER f, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t);
    const double now = (double)t.QuadPart / f.QuadPart, dt = now - g_then;
    float d[3]; for (int i = 0; i < 3; ++i) { d[i] = v.pos[i] - g_thenPos[i]; g_thenPos[i] = v.pos[i]; }
    g_then = now;
    const float vv = have ? Dot(vel, vel) : 0;
    // the camera goes with the car (not the replay's fixed ones, not in the pause menu)
    float to = vv > 25.0f && dt > 0.001 && dt < 0.2 ? Dot(d, vel) / ((float)dt * vv) : 0.0f;
    to = to > 0.6f ? 1.0f : to < 0.0f ? 0.0f : to / 0.6f;
    if (Dot(d, d) > 400.0f) { to = 0; g_moving = 0; }
    g_moving += (to - g_moving) * (float)fmin(1.0, dt * 6.0);
    for (int i = 0; i < 3; ++i) g_way[i] = have ? vel[i] : 0;
}
// the game's drawing state, put back after our own draws
struct Keep {
    ID3D11DeviceContext* c; ID3D11VertexShader* vs = nullptr; ID3D11PixelShader* ps = nullptr; ID3D11InputLayout* il = nullptr; ID3D11RasterizerState* rs = nullptr;
    ID3D11DepthStencilState* ds = nullptr; UINT ref = 0; D3D11_PRIMITIVE_TOPOLOGY topo; ID3D11Buffer* cb = nullptr; ID3D11ShaderResourceView* t[2] = {}; ID3D11SamplerState* sm = nullptr;
    ID3D11BlendState* bs = nullptr; FLOAT bf[4]; UINT mask = 0;
    D3D11_VIEWPORT vps[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]; UINT nvp = ARRAYSIZE(vps);
    explicit Keep(ID3D11DeviceContext* k) : c(k) {
        c->VSGetShader(&vs, nullptr, nullptr); c->PSGetShader(&ps, nullptr, nullptr); c->IAGetInputLayout(&il); c->IAGetPrimitiveTopology(&topo); c->OMGetBlendState(&bs, bf, &mask);
        c->RSGetState(&rs); c->OMGetDepthStencilState(&ds, &ref); c->RSGetViewports(&nvp, vps); c->PSGetConstantBuffers(0, 1, &cb); c->PSGetShaderResources(0, 2, t); c->PSGetSamplers(0, 1, &sm);
    }
    ~Keep() {
        Bloom_BindTargets(g_dx);
        c->VSSetShader(vs, nullptr, 0); c->PSSetShader(ps, nullptr, 0); c->IASetInputLayout(il); c->IASetPrimitiveTopology(topo); c->RSSetState(rs); c->OMSetDepthStencilState(ds, ref);
        c->RSSetViewports(nvp, vps); c->PSSetConstantBuffers(0, 1, &cb); c->PSSetShaderResources(0, 2, t); c->PSSetSamplers(0, 1, &sm); c->OMSetBlendState(bs, bf, mask);
        Rel(vs); Rel(ps); Rel(il); Rel(rs); Rel(ds); Rel(cb); Rel(t[0]); Rel(t[1]); Rel(sm); Rel(bs);
    }
};
float Dusk() { return *(int16_t*)(g_mem + 0x00628A28u) ? 1.0f : 0.8f * fminf(1.0f, r_scene_dark() * 1.1f); }
void DrawBlur() {
    const float speed = sqrtf(Dot(g_way, g_way));
    float s = (speed - 14.0f) / 36.0f; s = s < 0 ? 0 : s > 1 ? 1 : s; s = s * s * (3 - 2 * s) * g_moving * (BlurOn() > 1 ? 2.0f : 1.0f) / 70.0f;
    if (s * speed < 0.05f) s = 0;
    if (s <= 0 && g_over <= 0) return;
    ID3D11DeviceContext* c = g_dx.context;
    if (!g_bps) {
        if (g_blurFailed) return;
        ID3DBlob *v = nullptr, *p = nullptr, *e = nullptr;
        const D3D_SHADER_MACRO defs[] = {{g_dx.msaaSamples > 1 ? "MS" : "NO_MS", "1"}, {}};
        const D3D11_BUFFER_DESC bd = {sizeof(BlurConstants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
        const bool ok = SUCCEEDED(D3DCompile(kBlur, sizeof kBlur - 1, "blur", defs, nullptr, "VS", "vs_4_0", 0, 0, &v, &e)) &&
                        SUCCEEDED(D3DCompile(kBlur, sizeof kBlur - 1, "blur", defs, nullptr, "PS", "ps_5_0", 0, 0, &p, &e)) &&
                        SUCCEEDED(g_dx.device->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &g_bvs)) &&
                        SUCCEEDED(g_dx.device->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &g_bps)) &&
                        SUCCEEDED(g_dx.device->CreateBuffer(&bd, nullptr, &g_bcb));
        if (!ok) { fprintf(stderr, "[ground] speed blur off: %s\n", e ? (const char*)e->GetBufferPointer() : "?"); g_blurFailed = true; Rel(g_bps); }
        Rel(v); Rel(p); Rel(e);
        if (!ok) return;
    }
    const GroundView& v = g_first; BlurConstants k; memset(&k, 0, sizeof k);
    // the ground comes towards the camera: a point's place against it a moment later
    k.d[0] = -Dot(g_way, v.R) * s; k.d[1] = -Dot(g_way, v.U) * s; k.d[2] = Dot(g_way, v.F) * s; k.d[3] = (float)g_nCars + (*(int16_t*)(g_mem + 0x00627F3Cu) == 1 ? 100.0f : 0.0f);
    memcpy(k.proj, v.proj, 16); memcpy(k.vp, v.vp, 16); memcpy(k.ps, g_k.ps, 16); memcpy(k.zb, g_k.zb, 16); k.zb[0] = g_A; k.zb[1] = g_B;
    for (int i = 0; i < g_nCars; ++i) { memcpy(k.e[i], g_k.car[i][6], 16); Frame(v, g_car[i], k.r[i]); }
    { k.g[0] = g_over; k.g[1] = 1.0f - g_roof; k.g[2] = Dusk(); }
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(c->Map(g_bcb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    memcpy(m.pData, &k, sizeof k); c->Unmap(g_bcb, 0);
    const Keep keep(c);
    ID3D11ShaderResourceView* in[2] = {g_sceneSrv, g_depthSrv};
    c->OMSetRenderTargets(1, &g_dx.rtv, nullptr); c->OMSetBlendState(g_none, nullptr, 0xFFFFFFFF); c->OMSetDepthStencilState(nullptr, 0); c->RSSetState(g_rs);
    const D3D11_VIEWPORT vp = {(float)DX11_PictureX(g_dx), 0, (float)DX11_PictureW(g_dx), (float)g_dx.height, 0, 1}; c->RSSetViewports(1, &vp);
    c->IASetInputLayout(nullptr); c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(g_bvs, nullptr, 0); c->PSSetShader(g_bps, nullptr, 0); c->PSSetConstantBuffers(0, 1, &g_bcb); c->PSSetShaderResources(0, 2, in); c->PSSetSamplers(0, 1, &g_sam);
    c->Draw(3, 0);
    ID3D11ShaderResourceView* no[2] = {}; c->PSSetShaderResources(0, 2, no);
}
// the mirror comes after the big picture: greyed by itself, all of it a little, its sky (behind 500 m) nearly all
bool g_mirrorNew = false; GroundView g_mirror;
const char kFlat[] = "cbuffer B : register(b0) { float4 k; }; float4 VS(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0, 1); } float4 PS() : SV_Target { return k; }";
ID3D11VertexShader* g_fvs = nullptr; ID3D11PixelShader* g_fps = nullptr; ID3D11Buffer* g_fcb = nullptr; ID3D11BlendState* g_over1 = nullptr; ID3D11DepthStencilState* g_behind = nullptr; bool g_flatFailed = false;
void DrawMirror() {
    g_mirrorNew = false;
    if (g_flatFailed || !g_abKnown || !g_dx.rtv || !g_dx.dsv) return;
    ID3D11DeviceContext* c = g_dx.context;
    if (!g_fps) {
        ID3DBlob *v = nullptr, *p = nullptr;
        const D3D11_BUFFER_DESC bd = {16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
        D3D11_BLEND_DESC b = {}; b.RenderTarget[0] = {TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ZERO, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, 15};
        D3D11_DEPTH_STENCIL_DESC z = {}; z.DepthEnable = TRUE; z.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; z.DepthFunc = D3D11_COMPARISON_LESS;
        const bool ok = SUCCEEDED(D3DCompile(kFlat, sizeof kFlat - 1, "flat", nullptr, nullptr, "VS", "vs_4_0", 0, 0, &v, nullptr)) && SUCCEEDED(D3DCompile(kFlat, sizeof kFlat - 1, "flat", nullptr, nullptr, "PS", "ps_4_0", 0, 0, &p, nullptr)) &&
                        SUCCEEDED(g_dx.device->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &g_fvs)) && SUCCEEDED(g_dx.device->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &g_fps)) &&
                        SUCCEEDED(g_dx.device->CreateBuffer(&bd, nullptr, &g_fcb)) && SUCCEEDED(g_dx.device->CreateBlendState(&b, &g_over1)) && SUCCEEDED(g_dx.device->CreateDepthStencilState(&z, &g_behind));
        Rel(v); Rel(p);
        if (!ok) { g_flatFailed = true; fprintf(stderr, "[ground] the mirror stays as it is\n"); return; }
    }
    const float *m = g_mirror.vp, *q = g_k.ps, W = (float)g_dx.width, H = (float)g_dx.height;
    const float x0 = (q[0] + (m[0] - fabsf(m[2])) * q[2] * q[1]) * W, x1 = (q[0] + (m[0] + fabsf(m[2])) * q[2] * q[1]) * W, y0 = (m[1] - fabsf(m[3])) * q[3] * H, y1 = (m[1] + fabsf(m[3])) * q[3] * H;
    if (!(x1 - x0 > 8) || !(y1 - y0 > 4) || x0 < -1 || y0 < -1 || x1 > W + 1 || y1 > H + 1 || x1 - x0 > 0.6f * W) return;
    const Keep keep(c);
    const float dk = Dusk(), far0 = g_A - g_B / 500.0f;
    c->OMSetRenderTargets(1, &g_dx.rtv, g_dx.dsv); c->OMSetBlendState(g_over1, nullptr, 0xFFFFFFFF); c->RSSetState(g_rs);
    c->IASetInputLayout(nullptr); c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(g_fvs, nullptr, 0); c->PSSetShader(g_fps, nullptr, 0); c->PSSetConstantBuffers(0, 1, &g_fcb);
    for (int i = 0; i < 2; ++i) {
        const float k[4] = {0.57f + (0.055f - 0.57f) * dk, 0.61f + (0.065f - 0.61f) * dk, 0.65f + (0.085f - 0.65f) * dk, (i ? 0.88f : 0.30f) * (1.0f - g_roof)};
        const float s = i ? 0.92f : 0.75f, o[4] = {k[0] * s, k[1] * s, k[2] * s, k[3]};
        const D3D11_VIEWPORT vp = {x0, y0, x1 - x0, y1 - y0, i ? far0 : 0.0f, 1}; c->RSSetViewports(1, &vp);
        c->UpdateSubresource(g_fcb, 0, nullptr, o, 0, 0); c->OMSetDepthStencilState(i ? g_behind : nullptr, 0);
        if (!i) { c->OMSetRenderTargets(1, &g_dx.rtv, nullptr); c->Draw(3, 0); c->OMSetRenderTargets(1, &g_dx.rtv, g_dx.dsv); } else c->Draw(3, 0);
    }
}
bool OnScreen(const GroundView& v, const Car& a) {
    for (int i = 0; i < 8; ++i) {
        const float l[3] = {i & 1 ? 1.1f : -1.1f, i & 2 ? a.y0 + 1.6f : a.y0, i & 4 ? a.z1 : a.z0};
        float w[3], p[3];
        for (int k = 0; k < 3; ++k) w[k] = a.pos[k] + a.row[k] * l[0] + a.row[3 + k] * l[1] + a.row[6 + k] * l[2] - v.pos[k];
        p[0] = Dot(v.R, w); p[1] = Dot(v.U, w); p[2] = Dot(v.F, w);
        if (p[2] < 1.5f) return false;
        const float x = p[0] / p[2] * v.proj[0] + v.proj[2], y = -p[1] / p[2] * v.proj[1] + v.proj[3];
        if (fabsf(x) > 0.97f || fabsf(y) > 0.97f) return false;
    }
    return true;
}
}  // namespace

bool Ground_On() { return Shadows() || WetOn() || BlurOn() || pu_weather_overcast(); }
bool Ground_Overcast() { return pu_weather_overcast() != 0; }
extern "C" float r_roof(void) { return g_roof; }
bool Ground_Blur() { return BlurOn() > 0; }
bool Ground_Wet() { return g_wet > 0.01f; }
extern "C" int r_car_shadow_ours(uint32_t id) {
    if (!Shadows()) return 0;
    for (int i = 0; i < g_nCars; ++i) if (g_car[i].id == id) return 1;
    return 0;
}
void Ground_NewFrame(const GroundView& v) {
    if (!Setup()) return;
    ++g_frame;
    g_first = v;
    g_nCars = 0; g_want = 0;
    memset(&g_k, 0, sizeof g_k);
    if (WetOn()) {
        static const char* e = getenv("WETTEST");
        const float rain = e ? (float)atof(e) : pu_rain(), to = rain > 0.05f ? fminf(1.0f, 0.4f + rain) : 0.0f;
        g_wet = g_wet < 0 ? to : g_wet + (to > g_wet ? 0.004f : 0.0006f) * (to - g_wet);      // it dries slowly
        if (g_wet < 0.01f && to <= 0) g_wet = 0;
    }
    g_over = Ground_Overcast() ? 1.0f : 0.0f;
    g_roof += (g_roofTo - g_roof) * 0.06f; if (g_roof < 0.01f) g_roof = 0; g_roofTo = 0;
    if (BlurOn()) Travel(v);
    if (!Shadows() && !BlurOn()) return;
    static float o[64][20]; static uint32_t id[64];
    const int n = pu_shadow_cars(&o[0][0], id, 64, g_sun);
    for (int i = 0; i < n; ++i) {               // the nearest, in order
        Car a; a.id = id[i]; memcpy(a.turn, o[i] + 16, 16);
        memcpy(a.pos, o[i], 12); memcpy(a.row, o[i] + 3, 36); a.w = 0.82f; a.y0 = o[i][12]; a.z0 = o[i][13]; a.z1 = o[i][14];
        const float d[3] = {a.pos[0] - v.pos[0], a.pos[1] - v.pos[1], a.pos[2] - v.pos[2]};
        a.dist = sqrtf(Dot(d, d));
        if (!(a.dist < 150.0f)) continue;
        int at = g_nCars < kCars ? g_nCars++ : kCars;
        while (at > 0 && g_car[at - 1].dist > a.dist) { if (at < kCars) g_car[at] = g_car[at - 1]; --at; }
        if (at < kCars) g_car[at] = a;
    }
    for (int i = 0; i < g_nCars; ++i) {
        Car& a = g_car[i];
        a.shape = ShapeOf(a.id);
        // seen whole, for the first time or much nearer than then
        if (Shadows() && !g_want && a.dist < 45.0f && (a.shape < 0 || a.dist < g_shape[a.shape].dist * 0.5f) && OnScreen(v, a)) { g_want = a.id; g_wantCar = a; g_pick.clear(); }
        float s[3] = {Dot(g_sun, a.row), Dot(g_sun, a.row + 3), Dot(g_sun, a.row + 6)};
        const float len = sqrtf(Dot(s, s)); for (float& x : s) x /= len > 1e-6f ? len : 1.0f;
        if (s[1] < 0.42f) { const float h = sqrtf(s[0] * s[0] + s[2] * s[2]), k = h > 1e-4f ? 0.9075f / h : 0; s[0] *= k; s[2] *= k; s[1] = 0.42f; }      // no endless shadows
        float b[3] = {-s[2] * s[0], -s[2] * s[1], 1 - s[2] * s[2]};             // the car's length, across the sun's ray
        float l = sqrtf(Dot(b, b)); if (l < 1e-3f) { b[0] = 1 - s[0] * s[0]; b[1] = -s[0] * s[1]; b[2] = -s[0] * s[2]; l = sqrtf(Dot(b, b)); }
        for (float& x : b) x /= l;
        float (*k)[4] = g_k.car[i];
        if (BlurOn()) memcpy(g_k.turn[i], a.turn, 16);
        k[3][0] = b[1] * s[2] - b[2] * s[1]; k[3][1] = b[2] * s[0] - b[0] * s[2]; k[3][2] = b[0] * s[1] - b[1] * s[0]; k[3][3] = (float)(i % 4);
        memcpy(k[4], b, 12); k[4][3] = (float)(i / 4);
        memcpy(k[5], s, 12); k[5][3] = 3.0f;
        k[6][0] = a.w; k[6][1] = a.y0; k[6][2] = a.z0; k[6][3] = a.z1;
    }
    if (Shadows() && g_nCars && g_sun[3] > 0.01f) DrawTiles();
}
void Ground_SetView(const GroundView& v) {
    if (!g_ready) return;
    if (g_sceneDone && g_over > 0) { g_mirror = v; g_mirrorNew = true; }
    GroundConstants& k = g_k;
    k.up[0] = v.R[1]; k.up[1] = v.U[1]; k.up[2] = -v.F[1]; k.up[3] = g_wet > 0 ? g_wet : 0;
    k.x[0] = v.R[0]; k.x[1] = v.U[0]; k.x[2] = -v.F[0]; k.x[3] = v.pos[0];
    k.z[0] = v.R[2]; k.z[1] = v.U[2]; k.z[2] = -v.F[2]; k.z[3] = v.pos[2];
    memcpy(k.w[0], v.R, 12); memcpy(k.w[1], v.U, 12); memcpy(k.w[2], v.F, 12);
    for (int i = 0; i < g_nCars; ++i) Frame(v, g_car[i], k.car[i]);
    const bool same = g_haveScene && Dot(v.F, g_kept.F) > 0.7f;       // the mirror looks the other way
    if (same) {
        const float* ax[3] = {g_kept.R, g_kept.U, g_kept.F}; const float d[3] = {v.pos[0] - g_kept.pos[0], v.pos[1] - g_kept.pos[1], v.pos[2] - g_kept.pos[2]};
        for (int r = 0; r < 3; ++r) { const float s = r == 2 ? -1.0f : 1.0f; float* o = k.m[r];
            o[0] = s * Dot(ax[r], v.R); o[1] = s * Dot(ax[r], v.U); o[2] = -s * Dot(ax[r], v.F); o[3] = s * Dot(ax[r], d); }
        memcpy(k.pp, g_kept.proj, 16); memcpy(k.pv, g_kept.vp, 16);
    }
    k.ps[0] = (float)DX11_PictureX(g_dx) / g_dx.width; k.ps[1] = (float)DX11_PictureW(g_dx) / g_dx.width; k.ps[2] = 1.0f / g_dx.logicalW; k.ps[3] = 1.0f / g_dx.logicalH;
    k.zb[0] = g_A; k.zb[1] = g_B; k.zb[2] = (float)g_dx.width; k.zb[3] = (float)g_dx.height;
    k.n[0] = Shadows() ? (float)g_nCars : 0.0f; k.n[1] = same ? 1.0f : 0.0f; k.n[2] = CarFx_Cube() ? 1.0f : 0.0f; k.n[3] = g_sun[3];
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(g_dx.context->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    memcpy(m.pData, &k, sizeof k); g_dx.context->Unmap(g_cb, 0);
}
void Ground_Bind() {
    ID3D11ShaderResourceView* t[4] = {g_sceneSrv, g_depthSrv, CarFx_Cube(), g_atlasSrv};
    g_dx.context->PSSetConstantBuffers(3, 1, &g_cb); g_dx.context->PSSetShaderResources(1, 4, t); g_dx.context->PSSetSamplers(1, 1, &g_sam);
}
void Ground_SeeDraw(const float* v, int stride, int count) {
    auto V = [&](int i) { return (const float*)((const char*)v + (size_t)i * stride); };
    if ((Ground_Wet() || BlurOn() || g_over > 0) && !g_abKnown && g_dx.depthBias == 0.0f && count > 60) {     // depth = A - B q, from two corners
        int a = 0, b = 0;
        for (int i = 1; i < count; ++i) { if (V(i)[3] < V(a)[3]) a = i; if (V(i)[3] > V(b)[3]) b = i; }
        const float dq = V(b)[3] - V(a)[3];
        if (dq > 0.1f && V(b)[3] < 1.0f) {
            g_B = (V(a)[2] - V(b)[2]) / dq; g_A = V(a)[2] + g_B * V(a)[3]; g_abKnown = true;
            fprintf(stderr, "[ground] depth = %.6f - %.6f q\n", g_A, g_B);
        }
    }
    if (!g_want || g_sceneDone) return;
    const GroundView& c = g_first; const Car& a = g_wantCar;
    auto local = [&](int i, float* l) {
        const float* p = V(i); const float w = 1.0f / fmaxf(p[3], 1e-6f);
        const float x = ((p[0] - c.vp[0]) / c.vp[2] - c.proj[2]) / c.proj[0] * w, y = -((p[1] - c.vp[1]) / c.vp[3] - c.proj[3]) / c.proj[1] * w;
        float d[3]; for (int k = 0; k < 3; ++k) d[k] = c.pos[k] + c.R[k] * x + c.U[k] * y + c.F[k] * w - a.pos[k];
        l[0] = Dot(a.row, d); l[1] = Dot(a.row + 3, d); l[2] = Dot(a.row + 6, d);
    };
    auto in = [&](const float* l) { return fabsf(l[0]) < 1.35f && l[1] > a.y0 - 0.2f && l[1] < a.y0 + 2.0f && l[2] > a.z0 - 0.7f && l[2] < a.z1 + 0.7f; };
    float l[9];
    local(0, l); if (!in(l)) return;
    if (g_pick.size() > 200000) return;
    for (int i = 0; i + 2 < count; i += 3) {
        for (int k = 0; k < 3; ++k) local(i + k, l + 3 * k);
        if (in(l) && in(l + 3) && in(l + 6)) g_pick.insert(g_pick.end(), l, l + 9);
    }
}
// a roof: solid track over the point 16 m ahead, 2 to 25 m above the camera (that column is a line in the picture)
void Ground_SeeTrack(const float* v, int stride, int count) {
    if (pu_rain() <= 0 && !Ground_Overcast() && g_roof <= 0) return;
    if (g_roofTo > 0 || g_sceneDone) return;
    const GroundView& c = g_first; float f[3] = {c.F[0], 0, c.F[2]}; const float l = sqrtf(Dot(f, f)); if (l < 0.3f) return;
    const float at[2] = {c.pos[0] + f[0] / l * 16.0f, c.pos[2] + f[2] / l * 16.0f}, d[3] = {f[0] / l * 16.0f, 2.0f, f[2] / l * 16.0f};
    const float z = Dot(d, c.F); if (z < 4.0f) return;
    const float sx = (Dot(d, c.R) / z * c.proj[0] + c.proj[2]) * c.vp[2] + c.vp[0];
    auto V = [&](int i) { return (const float*)((const char*)v + (size_t)i * stride); };
    for (int i = 0; i + 2 < count; i += 3) {
        const float *t[3] = {V(i), V(i + 1), V(i + 2)};
        const float tol = 60.0f;                       // the camera may roll
        if ((t[0][0] < sx - tol && t[1][0] < sx - tol && t[2][0] < sx - tol) || (t[0][0] > sx + tol && t[1][0] > sx + tol && t[2][0] > sx + tol)) continue;
        float w[3][3];
        for (int k = 0; k < 3; ++k) {
            const float q = 1.0f / fmaxf(t[k][3], 1e-6f), x = ((t[k][0] - c.vp[0]) / c.vp[2] - c.proj[2]) / c.proj[0] * q, y = -((t[k][1] - c.vp[1]) / c.vp[3] - c.proj[3]) / c.proj[1] * q;
            for (int j = 0; j < 3; ++j) w[k][j] = c.pos[j] + c.R[j] * x + c.U[j] * y + c.F[j] * q;
        }
        float e[3], s = 0;
        for (int k = 0; k < 3; ++k) { const float *a = w[(k + 1) % 3], *b = w[(k + 2) % 3]; e[k] = (b[0] - a[0]) * (at[1] - a[2]) - (b[2] - a[2]) * (at[0] - a[0]); s += e[k]; }
        if (fabsf(s) < 1e-4f || e[0] * s < 0 || e[1] * s < 0 || e[2] * s < 0) continue;
        const float up = (e[0] * w[0][1] + e[1] * w[1][1] + e[2] * w[2][1]) / s - c.pos[1];
        if (up > 2.0f && up < 25.0f) { g_roofTo = 1.0f; return; }
    }
}
void Ground_SceneDone() {
    if (g_mirrorNew && g_sceneDone) DrawMirror();
    if (g_sceneDone || !g_ready) return;
    g_sceneDone = true;
    if (g_want) {
        if (g_pick.size() > 150 * 9) {
            int at = ShapeOf(g_want);
            if (at < 0) { at = 0; for (int i = 1; i < 48; ++i) if (g_shape[i].seen < g_shape[at].seen) at = i; }
            Rel(g_shape[at].vb);
            g_shape[at] = {g_want, MakeVb(g_pick), (int)g_pick.size() / 3, g_wantCar.dist, g_frame};
            if (!g_shape[at].vb) g_shape[at].id = 0;
            static const bool log = getenv("GROUNDLOG") != nullptr;
            if (log) {
                float lo[3] = {9, 9, 9}, hi[3] = {-9, -9, -9};
                for (size_t i = 0; i < g_pick.size(); ++i) { lo[i % 3] = fminf(lo[i % 3], g_pick[i]); hi[i % 3] = fmaxf(hi[i % 3], g_pick[i]); }
                fprintf(stderr, "[ground] car %08x at %.1f m: %d triangles, x %.2f..%.2f y %.2f..%.2f z %.2f..%.2f (ground %.2f, %.2f..%.2f)\n", g_want, g_wantCar.dist, g_shape[at].n / 3,
                        lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], g_wantCar.y0, g_wantCar.z0, g_wantCar.z1);
            }
        }
        g_want = 0;
    }
    g_haveScene = false;
    if ((!Ground_Wet() && !BlurOn() && g_over <= 0) || !g_dx.rtv || !g_dx.depthBuffer) return;
    ID3D11DeviceContext* c = g_dx.context;
    if (!g_scene || g_sceneW != (UINT)g_dx.width || g_sceneH != (UINT)g_dx.height) {
        Rel(g_scene); Rel(g_sceneSrv); Rel(g_depth); Rel(g_depthSrv);
        g_sceneW = (UINT)g_dx.width; g_sceneH = (UINT)g_dx.height;
        D3D11_TEXTURE2D_DESC t = {};
        t.Width = g_sceneW; t.Height = g_sceneH; t.MipLevels = 7; t.ArraySize = 1; t.Format = DXGI_FORMAT_R8G8B8A8_UNORM; t.SampleDesc.Count = 1;
        t.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; t.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        D3D11_TEXTURE2D_DESC z; g_dx.depthBuffer->GetDesc(&z);
        D3D11_SHADER_RESOURCE_VIEW_DESC s = {};
        s.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; s.ViewDimension = z.SampleDesc.Count > 1 ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D; s.Texture2D.MipLevels = 1;
        if (FAILED(g_dx.device->CreateTexture2D(&t, nullptr, &g_scene)) || FAILED(g_dx.device->CreateShaderResourceView(g_scene, nullptr, &g_sceneSrv)) ||
            FAILED(g_dx.device->CreateTexture2D(&z, nullptr, &g_depth)) || FAILED(g_dx.device->CreateShaderResourceView(g_depth, &s, &g_depthSrv))) {
            fprintf(stderr, "[ground] no room for the last picture, wet roads and speed blur off\n"); g_wetOn = g_blurOn = 0; g_wet = 0; Rel(g_scene); return; }
    }
    ID3D11ShaderResourceView* no[2] = {}; c->PSSetShaderResources(1, 2, no);
    ID3D11Resource* from = nullptr; g_dx.rtv->GetResource(&from);
    if (g_dx.msaaSamples > 1) c->ResolveSubresource(g_scene, 0, from, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    else c->CopySubresourceRegion(g_scene, 0, 0, 0, 0, from, 0, nullptr);
    Rel(from);
    c->GenerateMips(g_sceneSrv);
    c->CopyResource(g_depth, g_dx.depthBuffer);
    g_kept = g_first; g_haveScene = true;
    if ((BlurOn() || g_over > 0) && g_abKnown) DrawBlur();
}
void Ground_FrameEdge() {
    if (g_mirrorNew && g_ready) DrawMirror();
    g_mirrorNew = false;
    g_sceneDone = false;
    if (U32(0x0065B928u)) {              // the menus: the next race has other cars and weather
        g_nCars = 0; g_wet = -1; g_haveScene = false; g_want = 0; g_roof = g_roofTo = 0;
        for (Shape& s : g_shape) { Rel(s.vb); s = {}; }
    }
}
void Ground_Shutdown() {
    for (Shape& s : g_shape) { Rel(s.vb); s = {}; }
    Rel(g_cb); Rel(g_scb); Rel(g_box); Rel(g_vs); Rel(g_ps); Rel(g_il); Rel(g_atlasRtv); Rel(g_atlasSrv); Rel(g_atlas); Rel(g_atlasDsv); Rel(g_atlasD);
    Rel(g_fvs); Rel(g_fps); Rel(g_fcb); Rel(g_over1); Rel(g_behind); Rel(g_bvs); Rel(g_bps); Rel(g_bcb); Rel(g_sceneSrv); Rel(g_scene); Rel(g_depthSrv); Rel(g_depth); Rel(g_rs); Rel(g_ds); Rel(g_none); Rel(g_sam);
    g_ready = false; g_haveScene = false;
}
