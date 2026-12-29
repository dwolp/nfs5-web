R"HLSL(
cbuffer Ground : register(b3) {
    float4 gUp;                 // the world's up in camera space; w: how wet
    float4 gX, gZ;              // the world's x and z of a camera space point
    float4 gM[3];               // camera space -> the last picture's
    float4 gPP, gPV, gPS;       // its projection, viewport; picture x, w in the target, 1 / logical size
    float4 gZB;                 // depth = A - B q; the target's size
    float4 gN;                  // cars, last picture there, cube there, the sun's share
    float4 gW[3];               // camera axes in the world
    float4 gT[8];               // a car's wheels' turns: front left, right, rear left, right
    float4 gC[56];              // a car: 3 rows camera -> its own frame; 3 sun axes (w: tile u, v, half size); half width, ground, rear, front
};
#ifdef MS
Texture2DMS<float> gDepthTx : register(t2);
#else
Texture2D<float> gDepthTx : register(t2);
#endif
Texture2D gSceneTx : register(t1);
TextureCube gCubeTx : register(t3);
Texture2D<float2> gShadeTx : register(t4);
SamplerState gSam : register(s1);
#ifdef WHEEL
float wheelTurn(float3 P) {
    float turn = 0.0;
    [loop] for (int k = 0; k < 8; ++k) {
        float4 r0 = gC[7 * k], r1 = gC[7 * k + 1], r2 = gC[7 * k + 2], e = gC[7 * k + 6];
        float3 l = float3(dot(r0.xyz, P) + r0.w, dot(r1.xyz, P) + r1.w, dot(r2.xyz, P) + r2.w);
        if (e.w <= e.z || abs(l.x) > 1.4 || abs(l.x) < 0.5 || abs(l.y) > 1.4 || l.z < e.z || l.z > e.w) continue;
        turn = gT[k][(l.z > 0.5 * (e.z + e.w) ? 0 : 2) + (l.x < 0.0 ? 0 : 1)];
        break;
    }
    return turn;
}
#endif
// what is left of the light beside and under the cars
float carShade(float3 P, float sunlit) {
    float ao = 1.0, sun = 1.0;
    int n = (int)gN.x;
    [loop] for (int k = 0; k < n; ++k) {
        float4 r0 = gC[7 * k], r1 = gC[7 * k + 1], r2 = gC[7 * k + 2], e = gC[7 * k + 6];
        float3 l = float3(dot(r0.xyz, P) + r0.w, dot(r1.xyz, P) + r1.w, dot(r2.xyz, P) + r2.w);
        if (dot(l, l) > 90.0) continue;
        float h = l.y - e.y;
        if (h > 0.3 && h < 1.7 && abs(l.x) < e.x + 0.12 && l.z > e.z - 0.1 && l.z < e.w + 0.1) continue;       // the car itself
        float gap = max(-h, 0.0);
        float2 d2 = abs(float2(l.x, l.z - 0.5 * (e.z + e.w))) - float2(e.x, 0.5 * (e.w - e.z)) + 0.5;
        float d = length(max(d2, 0.0)) + min(max(d2.x, d2.y), 0.0) - 0.5;
        float o = smoothstep(0.0, 1.0, saturate(1.0 - (d + 0.2) / (0.62 + gap)));
        ao *= 1.0 - 0.75 * o * saturate(1.0 - 2.0 * h) / (1.0 + 1.5 * gap);
        if (gN.w * sunlit <= 0.01) continue;
        float4 a = gC[7 * k + 3], b = gC[7 * k + 4], s = gC[7 * k + 5];
        float3 q = l - float3(0.0, e.y + 0.6, 0.5 * (e.z + e.w));
        float2 uv = float2(dot(a.xyz, q), dot(b.xyz, q)) / s.w * 0.5 + 0.5;
        if (any(uv < 0.02) || any(uv > 0.98)) continue;
        float hs = dot(s.xyz, q);
        float2 tile = float2(0.25, 0.5);
        uv = (uv + float2(a.w, b.w)) * tile;
        float2 t = gShadeTx.SampleLevel(gSam, uv, 3.0);
        if (t.r < 0.01) continue;
        float ho = t.g / t.r, lod = clamp(log2((0.03 + 0.07 * max(ho - hs, 0.0)) * 128.0 / s.w), 0.0, 4.0);
        float c = gShadeTx.SampleLevel(gSam, uv, lod).r;
        sun = min(sun, 1.0 - saturate(c * 1.1) * saturate((ho - hs) * 6.0));
    }
    return ao * lerp(1.0, sun, gN.w * sunlit);
}
#ifdef WET
float gHash(float2 p) { p = frac(frac(p / 256.0) * 256.0 * float2(0.1031, 0.1030)); p += dot(p, p.yx + 33.33); return frac((p.x + p.y) * p.x); }
float gNoise(float2 p) {
    float2 i = floor(p), f = p - i; f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(gHash(i), gHash(i + float2(1, 0)), f.x), lerp(gHash(i + float2(0, 1)), gHash(i + float2(1, 1)), f.x), f.y);
}
float3 gPrev(float3 P) { return float3(dot(gM[0].xyz, P) + gM[0].w, dot(gM[1].xyz, P) + gM[1].w, dot(gM[2].xyz, P) + gM[2].w); }
float2 gUv(float3 S) {
    float2 s = float2(S.x * gPP.x, -S.y * gPP.y) / -S.z + gPP.zw;
    s = (s * gPV.zw + gPV.xy) * gPS.zw;
    return float2(gPS.x + s.x * gPS.y, s.y);
}
float gSceneW(float2 uv) {      // how far the last picture is there
#ifdef MS
    float z = gDepthTx.Load(int2(uv * gZB.zw), 0);
#else
    float z = gDepthTx.Load(int3(uv * gZB.zw, 0));
#endif
    return gZB.y / max(gZB.x - z, 1e-7);
}
float3 mirrored(float3 P, float3 R, float rough, float2 px) {
    float3 wd = R.x * gW[0].xyz + R.y * gW[1].xyz - R.z * gW[2].xyz;
    float3 back = gN.z > 0.5 ? min(gCubeTx.SampleLevel(gSam, wd, 2.0 + 20.0 * rough).rgb, 1.0) : fogColor.rgb * 0.8;
    if (gN.y < 0.5) return back;
    float3 A = gPrev(P), D = gPrev(P + R) - A;
    float t = 0.15 + 0.015 * length(P), t0 = 0.0, j = frac(52.9829189 * frac(dot(px, float2(0.06711056, 0.00583715))));
    float2 uv = 0.5; float hit = 0.0, w = 0.0;
    [loop] for (int i = 0; i < 30; ++i) {
        float3 S = A + D * (t * (0.96 + 0.08 * j));
        if (S.z > -0.6) break;
        uv = gUv(S);
        if (any(uv < 0.0) || any(uv > 1.0)) break;
        w = gSceneW(uv);
        float over = -S.z - w;
        if (over > 0.004 * w && over < 0.4 + (t - t0) * 1.3) { hit = 1.0; break; }
        t0 = t; t *= 1.24;
    }
    if (hit > 0.5) {
        float a = t0, b = t;
        [loop] for (int i = 0; i < 6; ++i) {
            float m = 0.5 * (a + b); float3 S = A + D * m;
            uv = gUv(S);
            if (-S.z > gSceneW(uv)) b = m; else a = m;
        }
        t = b;
    } else {
        // nothing met: the last picture's sky where the ray ends, if it is sky there
        float3 S = A + D * 400.0;
        if (S.z > -1.0) return back;
        uv = gUv(S); w = gSceneW(saturate(uv)); hit = w > 300.0 ? 1.0 : 0.0; t = 60.0;
    }
    float2 e = min(uv, 1.0 - uv);
    float k = hit * saturate(e.x * 12.0) * saturate(e.y * 12.0);
    float lod = clamp(log2(max(rough * t * gPP.y * gPV.w * gPS.w * gZB.w / max(-A.z + t, 1.0), 1.0)), 0.0, 5.0);
    return lerp(back, gSceneTx.SampleLevel(gSam, uv, lod).rgb, k);
}
float3 wetRoad(float3 rgb, float3 tex, float3 P, float3 N, float2 px) {
    float level = smoothstep(0.88, 0.97, dot(N, gUp.xyz));
    if (level <= 0.0 || gUp.w <= 0.0) return rgb;
    float hi = max(tex.r, max(tex.g, tex.b)), lo = min(tex.r, min(tex.g, tex.b));
    float grey = 1.0 - smoothstep(0.22, 0.5, (hi - lo) / max(hi, 0.05));             // asphalt and stone, not grass
    float2 W = float2(dot(gX.xyz, P) + gX.w, dot(gZ.xyz, P) + gZ.w);
    float pud = smoothstep(0.5, 0.72, gNoise(W * 0.17) * 0.65 + gNoise(W * 0.61 + 17.0) * 0.35);
    float wet = gUp.w * level * lerp(0.2, 1.0, grey);
    float dist = length(P), calm = saturate(1.0 - dist / 40.0);
    float2 rip = (float2(gNoise(W * 7.0), gNoise(W * 7.0 + 53.0)) - 0.5) * 0.05 * (1.0 - 0.7 * pud) * calm;
    float3 n = normalize(gUp.xyz + gX.xyz * rip.x + gZ.xyz * rip.y), V = P / dist;
    float c = saturate(-dot(n, V)), f = 1.0 - c; f = f * f * f * f * f;
    float F = (0.03 + 0.97 * f) * lerp(0.62, 0.95, pud);
    float3 R = reflect(V, n);
    float3 r = mirrored(P + gUp.xyz * (0.02 + 0.0015 * dist), R, lerp(0.05, 0.012, pud), px);
    rgb *= 1.0 - wet * lerp(0.14, 0.3, pud);
    return lerp(rgb, r, wet * F);
}
#endif
)HLSL"
