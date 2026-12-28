#include <windows.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include "dx11_device.h"
#include "bloom.h"
#include "log.h"

float ReadDisplayIniFloat(const char* key, float defaultValue);

namespace {
const int kLevels = 7;                     // 1/2 .. 1/128
const char kSrc[] = R"HLSL(
cbuffer B : register(b0) { float4 k; };    // x, y = one source texel, z = strength, w = frame
Texture2D tx : register(t0);
Texture2D tb : register(t1);
SamplerState sm : register(s0);
struct VO { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VO VS(uint id : SV_VertexID) {
    VO o; float2 p = float2((id << 1) & 2, id & 2);
    o.pos = float4(p * float2(2, -2) + float2(-1, 1), 0, 1); o.uv = p; return o;
}
// 13 taps in overlapping boxes: small bright lamps do not flicker as they move over the pixels
float4 PSDown(VO i) : SV_Target {
    float2 d = k.xy;
    #define S(x, y) tx.SampleLevel(sm, i.uv + d * float2(x, y), 0).rgb
    float3 c = S(0, 0) * 0.125;
    c += (S(-1, -1) + S(1, -1) + S(-1, 1) + S(1, 1)) * 0.125;
    c += (S(-2, 0) + S(2, 0) + S(0, -2) + S(0, 2)) * 0.0625;
    c += (S(-2, -2) + S(2, -2) + S(-2, 2) + S(2, 2)) * 0.03125;
    return float4(c, 1);
}
// 3 x 3 tent
float3 Tent(float2 uv, float2 d) {
    #define T(x, y) tx.SampleLevel(sm, uv + d * float2(x, y), 0).rgb
    float3 c = T(0, 0) * 4 + (T(-1, 0) + T(1, 0) + T(0, -1) + T(0, 1)) * 2 + T(-1, -1) + T(1, -1) + T(-1, 1) + T(1, 1);
    return c / 16;
}
float4 PSUp(VO i) : SV_Target { return float4(Tent(i.uv, k.xy) * k.z, 1); }
float4 PSComp(VO i) : SV_Target {
    float3 b = Tent(i.uv, k.xy) * k.z;
    b = 1 - exp(-b);
    float n = frac(52.9829189 * frac(dot(i.pos.xy + k.w * 5.588238, float2(0.06711056, 0.00583715))));
    return float4(b + (n - 0.5) / 255.0 * saturate(b * 255.0), 1);      // a grain below one step: no rings
}
)HLSL";
struct Level { ID3D11Texture2D* t = nullptr; ID3D11RenderTargetView* rtv = nullptr; ID3D11ShaderResourceView* srv = nullptr; int w = 0, h = 0; };
Level g_lv[kLevels];
ID3D11Texture2D *g_glow = nullptr, *g_flat = nullptr;       // the frame's glow (multisampled like the frame), and resolved
ID3D11RenderTargetView* g_glowRtv = nullptr;
ID3D11ShaderResourceView* g_flatSrv = nullptr;
ID3D11VertexShader* g_vs = nullptr;
ID3D11PixelShader *g_down = nullptr, *g_up = nullptr, *g_comp = nullptr;
ID3D11Buffer* g_cb = nullptr;
ID3D11SamplerState* g_sam = nullptr;
ID3D11BlendState *g_none = nullptr, *g_add = nullptr, *g_screen = nullptr;
ID3D11RasterizerState* g_rs = nullptr;
ID3D11DepthStencilState* g_ds = nullptr;
float g_strength = 0.0f;
unsigned g_frame = 0;

template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

ID3DBlob* Compile(const char* entry, const char* target) {
    ID3DBlob *b = nullptr, *e = nullptr;
    if (FAILED(D3DCompile(kSrc, strlen(kSrc), "bloom", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &b, &e)))
        Log("BLOOM1: %s: %s", entry, e ? (const char*)e->GetBufferPointer() : "compile failed");
    Rel(e);
    return b;
}
bool Ps(ID3D11Device* d, const char* entry, ID3D11PixelShader** out) {
    ID3DBlob* b = Compile(entry, "ps_4_0");
    if (!b) return false;
    const bool ok = SUCCEEDED(d->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, out));
    b->Release();
    return ok;
}
void Pass(ID3D11DeviceContext* c, ID3D11RenderTargetView* to, int w, int h, ID3D11ShaderResourceView* from, int fw, int fh,
          ID3D11PixelShader* ps, ID3D11BlendState* blend, float strength, float spread) {
    ID3D11ShaderResourceView* no = nullptr;
    c->PSSetShaderResources(0, 1, &no);
    c->OMSetRenderTargets(1, &to, nullptr);
    c->PSSetShaderResources(0, 1, &from);
    D3D11_VIEWPORT vp = {0, 0, (float)w, (float)h, 0, 1};
    c->RSSetViewports(1, &vp);
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(c->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        float* k = (float*)m.pData;
        k[0] = spread / (float)fw; k[1] = spread / (float)fh; k[2] = strength; k[3] = (float)(g_frame & 63);
        c->Unmap(g_cb, 0);
    }
    c->PSSetShader(ps, nullptr, 0);
    c->OMSetBlendState(blend, nullptr, 0xFFFFFFFF);
    c->Draw(3, 0);
}
}  // namespace

bool Bloom_Init(DX11Device& dev) {
    g_strength = ReadDisplayIniFloat("bloom", 1.0f);
    if (g_strength > 4.0f) g_strength = 4.0f;
    if (!(g_strength > 0.0f)) { g_strength = 0.0f; Log("BLOOM1: off"); return false; }
    ID3DBlob* b = Compile("VS", "vs_4_0");
    bool ok = b && SUCCEEDED(dev.device->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_vs));
    Rel(b);
    ok = ok && Ps(dev.device, "PSDown", &g_down) && Ps(dev.device, "PSUp", &g_up) && Ps(dev.device, "PSComp", &g_comp);
    D3D11_BUFFER_DESC bd = {16, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    ok = ok && SUCCEEDED(dev.device->CreateBuffer(&bd, nullptr, &g_cb));
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    ok = ok && SUCCEEDED(dev.device->CreateSamplerState(&sd, &g_sam));
    D3D11_BLEND_DESC d = {};
    auto& r = d.RenderTarget[0];
    r.RenderTargetWriteMask = 7;
    ok = ok && SUCCEEDED(dev.device->CreateBlendState(&d, &g_none));
    r.BlendEnable = TRUE;
    r.SrcBlend = D3D11_BLEND_ONE; r.DestBlend = D3D11_BLEND_ONE; r.BlendOp = D3D11_BLEND_OP_ADD;
    r.SrcBlendAlpha = D3D11_BLEND_ZERO; r.DestBlendAlpha = D3D11_BLEND_ONE; r.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    ok = ok && SUCCEEDED(dev.device->CreateBlendState(&d, &g_add));
    r.DestBlend = D3D11_BLEND_INV_SRC_COLOR;
    ok = ok && SUCCEEDED(dev.device->CreateBlendState(&d, &g_screen));
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE;
    ok = ok && SUCCEEDED(dev.device->CreateRasterizerState(&rd, &g_rs));
    D3D11_DEPTH_STENCIL_DESC dd = {};
    ok = ok && SUCCEEDED(dev.device->CreateDepthStencilState(&dd, &g_ds));
    if (!ok) { g_strength = 0.0f; Log("BLOOM1: could not be set up, off"); return false; }
    return Bloom_CreateTargets(dev);
}

bool Bloom_CreateTargets(DX11Device& dev) {
    Bloom_ReleaseTargets(dev);
    if (!(g_strength > 0.0f) || !g_vs) return false;
    D3D11_TEXTURE2D_DESC t = {};
    t.Width = (UINT)dev.width; t.Height = (UINT)dev.height; t.MipLevels = 1; t.ArraySize = 1;
    t.Format = DXGI_FORMAT_R11G11B10_FLOAT; t.SampleDesc.Count = (UINT)dev.msaaSamples;      // the sun is brighter than white t.Usage = D3D11_USAGE_DEFAULT;
    t.BindFlags = D3D11_BIND_RENDER_TARGET | (dev.msaaSamples > 1 ? 0 : D3D11_BIND_SHADER_RESOURCE);
    bool ok = SUCCEEDED(dev.device->CreateTexture2D(&t, nullptr, &g_glow)) &&
              SUCCEEDED(dev.device->CreateRenderTargetView(g_glow, nullptr, &g_glowRtv));
    if (dev.msaaSamples > 1) {
        t.SampleDesc.Count = 1; t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        ok = ok && SUCCEEDED(dev.device->CreateTexture2D(&t, nullptr, &g_flat));
    }
    ok = ok && SUCCEEDED(dev.device->CreateShaderResourceView(g_flat ? g_flat : g_glow, nullptr, &g_flatSrv));
    t.SampleDesc.Count = 1; t.Format = DXGI_FORMAT_R11G11B10_FLOAT; t.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    for (int i = 0; ok && i < kLevels; ++i) {
        Level& l = g_lv[i];
        l.w = std::max(1, dev.width >> (i + 1)); l.h = std::max(1, dev.height >> (i + 1));
        t.Width = (UINT)l.w; t.Height = (UINT)l.h;
        ok = SUCCEEDED(dev.device->CreateTexture2D(&t, nullptr, &l.t)) && SUCCEEDED(dev.device->CreateRenderTargetView(l.t, nullptr, &l.rtv)) &&
             SUCCEEDED(dev.device->CreateShaderResourceView(l.t, nullptr, &l.srv));
    }
    if (!ok) { Log("BLOOM1: no targets, off"); Bloom_ReleaseTargets(dev); return false; }
    Log("BLOOM1: on, strength %.2f, %dx%d", g_strength, dev.width, dev.height);
    return true;
}

void Bloom_ReleaseTargets(DX11Device&) {
    Rel(g_glowRtv); Rel(g_flatSrv); Rel(g_glow); Rel(g_flat);
    for (Level& l : g_lv) { Rel(l.rtv); Rel(l.srv); Rel(l.t); }
}

void Bloom_Shutdown() {
    Rel(g_vs); Rel(g_down); Rel(g_up); Rel(g_comp); Rel(g_cb); Rel(g_sam); Rel(g_none); Rel(g_add); Rel(g_screen); Rel(g_rs); Rel(g_ds);
}

void Bloom_BindTargets(DX11Device& dev) {
    ID3D11RenderTargetView* v[2] = {dev.rtv, g_glowRtv};
    dev.context->OMSetRenderTargets(g_glowRtv ? 2 : 1, v, dev.dsv);
}

void Bloom_Clear(DX11Device& dev) {
    static const float zero[4] = {};
    if (g_glowRtv) dev.context->ClearRenderTargetView(g_glowRtv, zero);
}

void Bloom_Compose(DX11Device& dev, bool race) {
    if (!g_glowRtv || !dev.backbufferRtv) return;
    ID3D11DeviceContext* c = dev.context;
    if (race) {
        ++g_frame;
        // what the frame's drawing left bound, to put back
        ID3D11VertexShader* vs = nullptr; ID3D11InputLayout* il = nullptr; ID3D11RasterizerState* rs = nullptr;
        ID3D11DepthStencilState* ds = nullptr; UINT ref = 0; D3D11_PRIMITIVE_TOPOLOGY topo;
        ID3D11ShaderResourceView* srv = nullptr; ID3D11PixelShader* ps = nullptr;
        D3D11_VIEWPORT vps[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]; UINT nvp = ARRAYSIZE(vps);
        c->VSGetShader(&vs, nullptr, nullptr); c->PSGetShader(&ps, nullptr, nullptr); c->IAGetInputLayout(&il); c->IAGetPrimitiveTopology(&topo);
        c->RSGetState(&rs); c->OMGetDepthStencilState(&ds, &ref); c->RSGetViewports(&nvp, vps); c->PSGetShaderResources(0, 1, &srv);

        c->OMSetRenderTargets(0, nullptr, nullptr);
        if (g_flat) c->ResolveSubresource(g_flat, 0, g_glow, 0, DXGI_FORMAT_R11G11B10_FLOAT);
        c->IASetInputLayout(nullptr); c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->VSSetShader(g_vs, nullptr, 0); c->RSSetState(g_rs); c->OMSetDepthStencilState(g_ds, 0);
        c->PSSetConstantBuffers(0, 1, &g_cb); c->PSSetSamplers(0, 1, &g_sam);
        ID3D11ShaderResourceView* from = g_flatSrv; int fw = dev.width, fh = dev.height;
        for (int i = 0; i < kLevels; ++i) {
            Pass(c, g_lv[i].rtv, g_lv[i].w, g_lv[i].h, from, fw, fh, g_down, g_none, 1.0f, 1.0f);
            from = g_lv[i].srv; fw = g_lv[i].w; fh = g_lv[i].h;
        }
        // up again: each wider level is added at a little less than its own strength
        for (int i = kLevels - 1; i > 0; --i)
            Pass(c, g_lv[i - 1].rtv, g_lv[i - 1].w, g_lv[i - 1].h, g_lv[i].srv, g_lv[i].w, g_lv[i].h, g_up, g_add, 0.9f, 1.0f);
        Pass(c, dev.backbufferRtv, dev.width, dev.height, g_lv[0].srv, g_lv[0].w, g_lv[0].h, g_comp, g_screen, 0.32f * g_strength, 1.0f);

        static const char* dbg = getenv("BLOOMDBG");       // 1: the glow target itself, 2: the blurred glow alone
        if (dbg && *dbg == '1') Pass(c, dev.backbufferRtv, dev.width, dev.height, g_flatSrv, dev.width, dev.height, g_up, g_none, 1.0f, 0.0f);
        else if (dbg) Pass(c, dev.backbufferRtv, dev.width, dev.height, g_lv[0].srv, g_lv[0].w, g_lv[0].h, g_comp, g_none, 0.32f * g_strength, 1.0f);
        c->PSSetShaderResources(0, 1, &srv); c->VSSetShader(vs, nullptr, 0); c->PSSetShader(ps, nullptr, 0); c->IASetInputLayout(il);
        c->IASetPrimitiveTopology(topo); c->RSSetState(rs); c->OMSetDepthStencilState(ds, ref); c->RSSetViewports(nvp, vps);
        c->PSSetConstantBuffers(0, 1, &dev.cbScreen);
        ID3D11SamplerState* s = dev.boundSampler0; c->PSSetSamplers(0, 1, &s);
        c->OMSetBlendState(dev.boundBlend, nullptr, 0xFFFFFFFF);
        Rel(vs); Rel(ps); Rel(il); Rel(rs); Rel(ds); Rel(srv);
    }
    Bloom_Clear(dev);
    Bloom_BindTargets(dev);
}
