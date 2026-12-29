R"HLSL(
cbuffer Head : register(b2) {
    float4 hProj, hVp;                       // the camera: a pixel's ray
    float4 hP, hF, hR, hU;                   // axle, forward, right, up in camera space; w: left, right lamp, high beams, night
    float4 h0, h1, h2, h3, h4;               // tuning
    float4 hN;                               // boxes, other cars' lamps, their strength, the player's lamp colour
    float4 hB[48];
    float4 hL[18];
};
static float3 g_bt = float3(1.0, 0.97, 0.9);      // the other cars' lamps' colour at the last botLamps / botCar call
float3 headTune() { return h2.z >= 0.0 ? lerp(float3(1.0, 0.97, 0.9), float3(0.82, 0.9, 1.0), h2.z) : lerp(float3(1.0, 0.97, 0.9), float3(1.0, 0.82, 0.55), -h2.z); }
// a car's own lamp colour: the stock warm glow keeps the tuned colour, another moves it by its ratio, the brightness kept
float3 lampTint(float p) {
    float3 base = headTune();
    if (p < 0.5) return base;
    uint ci = (uint)p;
    float3 c = max(float3((ci >> 16) & 255, (ci >> 8) & 255, ci & 255) / 255.0, 0.05);
    float3 t = base * c / float3(1.0, 0.949, 0.659), w = float3(0.299, 0.587, 0.114);
    return t * (dot(base, w) / max(dot(t, w), 0.01));
}
float3 headCol() { return lampTint(hN.w); }
float headGGX(float nh, float nv, float nl, float vh, float r) {
    float a = r * r, a2 = a * a, d = nh * nh * (a2 - 1.0) + 1.0, t = 1.0 - vh, t2 = t * t;
    return a2 / (3.14159265 * d * d + 1e-7) * (0.04 + 0.96 * t2 * t2 * t) / (4.0 * nv * nl + 0.001) * nl;
}
// one lamp: a wide falloff and a hot spot under a sharp cutoff that steps up at the side, a blue fringe on the cutoff line.
// x the light, y the fringe (both x N.L), z the light alone
float3 beam(float3 P, float3 N, float3 L0, float hi) {
    float3 d = P - L0;
    float f = dot(d, hF.xyz);
    if (f < 0.3) return 0.0;
    float h = dot(d, hR.xyz) / f, v = dot(d, hU.xyz) / f;
    float kick = lerp(clamp(h, 0.0, 0.35), clamp(abs(h), 0.0, 0.35), h3.w) * h1.y;
    float cut = h1.x + kick + hi * 0.05;
    float z = (v - cut) / max(h1.z, 0.002);
    if (z > 4.0) return 0.0;
    float mask = 1.0 - smoothstep(cut - h1.z, cut + h1.z, v);
    float w = max(h0.w, 0.01), vb = max(h0.y, 0.005), dv = cut - v;
    float vert = lerp(0.12, 1.0, exp(-dv * dv / (2.0 * vb * vb)));
    float spread = exp(-h * h / (2.0 * w * w)) * vert;
    float hv = v - (cut - 0.03);
    float hot = exp(-(h * h) / (2.0 * 0.09 * 0.09) - hv * hv / (2.0 * 0.02 * 0.02)) * h1.w;
    float fringe = exp(-z * z) * spread * h2.y * 0.35;
    float d2 = dot(d, d), rng = h0.z * (1.0 + hi), att = 1.0 / (1.0 + d2 / max(rng * rng, 1.0));
    float ndl = saturate((dot(N, -d * rsqrt(max(d2, 1e-4))) + h2.x) / (1.0 + h2.x));
    float e = (spread + hot) * mask * att;
    return float3(e * ndl, fringe * att * ndl, e);
}
// the share of a lamp's light that gets past the other cars (boxes in the player's car frame)
float headShadow(float3 Pl, float3 Ll) {
    int n = min((int)hN.x, 16);
    float3 D = Pl - Ll, lo = min(Pl, Ll) - 4.3, hi = max(Pl, Ll) + 4.3;
    float len = length(D), vis = 1.0;
    [loop] for (int k = 0; k < n; ++k) {
        float4 c = hB[3 * k];
        if (any(c.xyz < lo) || any(c.xyz > hi)) continue;
        float4 ax = hB[3 * k + 1], ay = hB[3 * k + 2];
        float3 az = cross(ax.xyz, ay.xyz), e = float3(c.w, ax.w, ay.w), rp = Pl - c.xyz;
        if (all(abs(float3(dot(rp, ax.xyz), dot(rp, ay.xyz), dot(rp, az))) < e + 0.25)) continue;      // the lit car's own
        float3 ro = Ll - c.xyz, o = float3(dot(ro, ax.xyz), dot(ro, ay.xyz), dot(ro, az));
        float3 dd = float3(dot(D, ax.xyz), dot(D, ay.xyz), dot(D, az));
        dd = abs(dd) < 1e-6 ? (float3)1e-6 : dd;
        float3 t1 = (-e - o) / dd, t2 = (e - o) / dd, tn = min(t1, t2), tf = max(t1, t2);
        float a = max(max(max(tn.x, tn.y), tn.z), 0.0), b = min(min(min(tf.x, tf.y), tf.z), 1.0);
        vis *= 1.0 - smoothstep(0.0, 0.3, (b - a) * len);
        if (vis < 0.01) break;
    }
    return vis;
}
// the player's two lamps at P. rgb the light, w the shine (ks its strength; 0 on the track)
float4 headAt(float3 P, float3 N, float3 V, float ks, float rough) {
    if (hP.w + hF.w <= 0.0) return 0.0;
    float3 dP = P - hP.xyz, Pl = float3(dot(dP, hR.xyz), dot(dP, hU.xyz), dot(dP, hF.xyz));
    if (Pl.z < 0.0 || (ks > 0.0 && Pl.z < 1.2 && abs(Pl.x) < 1.1 && Pl.y > -0.2 && Pl.y < 1.6)) return 0.0;     // the own car
    float3 acc = 0.0;
    [loop] for (int l = 0; l < 2; ++l) {
        float on = l == 0 ? hP.w : hF.w;
        if (on <= 0.0) continue;
        float3 Ll = float3((l == 0 ? -0.7 : 0.7) * h3.z, h3.x, h3.y);
        float3 L0 = hP.xyz + hR.xyz * Ll.x + hU.xyz * Ll.y + hF.xyz * Ll.z;
        float3 b = beam(P, N, L0, hR.w);
        if (b.x + b.y + b.z * ks < 1e-4) continue;
        float sh = h4.z > 0.0 ? lerp(1.0, headShadow(Pl, Ll), h4.z) : 1.0, sp = 0.0;
        if (ks > 0.0) {
            float3 L = normalize(L0 - P), H = normalize(V + L);
            sp = b.z * ks * headGGX(max(dot(N, H), 0.0), max(dot(N, V), 0.001), max(dot(N, L), 0.0), max(dot(V, H), 0.0), rough);
        }
        acc += float3(b.x, b.y, sp) * (sh * on);
    }
    float s = lerp(h2.w, 1.0, saturate(hU.w)) * h0.x;
    return float4((headCol() * acc.x + float3(0.35, 0.55, 1.0) * acc.y) * s, acc.z * s);
}
// the other cars' lamps on the track: one pool a car, no hot spot, no shadows
float botLamps(float3 P, float3 N) {
    int n = min((int)hN.y, 6);
    if (n == 0) return 0.0;
    float3 dP = P - hP.xyz, Pl = float3(dot(dP, hR.xyz), dot(dP, hU.xyz), dot(dP, hF.xyz)), Nl = float3(dot(N, hR.xyz), dot(N, hU.xyz), dot(N, hF.xyz));
    float rng = max(h0.z, 1.0), w = max(h0.w, 0.01), vb = max(h0.y, 0.005), acc = 0.0;
    float3 bt = 0.0;
    [loop] for (int k = 0; k < n; ++k) {
        float4 L = hL[3 * k], F = hL[3 * k + 1], U = hL[3 * k + 2];
        float3 d = Pl - L.xyz;
        float f = dot(d, F.xyz), d2 = dot(d, d);
        if (f < 0.5 || d2 > 16.0 * rng * rng) continue;
        float v = dot(d, U.xyz) / f, hh = max(d2 / (f * f) - 1.0 - v * v, 0.0);
        if (hh > 9.0 * w * w || v >= h1.x + h1.z) continue;
        float dv = h1.x - v, a = 1.0 - smoothstep(h1.x - h1.z, h1.x + h1.z, v);
        a *= L.w * F.w * exp(-hh / (2.0 * w * w)) * lerp(0.12, 1.0, exp(-dv * dv / (2.0 * vb * vb))) / (1.0 + d2 / (rng * rng));
        a *= saturate((dot(Nl, -d * rsqrt(max(d2, 1e-4))) + h2.x) / (1.0 + h2.x));
        acc += a; bt += lampTint(U.w) * a;
    }
    g_bt = acc > 1e-6 ? bt / acc : headTune();
    if (h4.w > 0.5 && dot(P, P) < 9.0) acc *= 0.25;         // the own cabin seen from inside
    acc = acc / sqrt(1.0 + acc * acc / 0.49);               // a pack behind no brighter than ~1.5 cars
    return acc * h0.x * hN.z;
}
// the same lamps on paint and glass, the player's own car too. x the light, y the shine
float2 botCar(float3 P, float3 N, float3 V, float ks, float rough) {
    int n = min((int)hN.y, 6);
    if (n == 0) return 0.0;
    float3 dP = P - hP.xyz, Pl = float3(dot(dP, hR.xyz), dot(dP, hU.xyz), dot(dP, hF.xyz));
    float3 Nl = float3(dot(N, hR.xyz), dot(N, hU.xyz), dot(N, hF.xyz)), Vl = float3(dot(V, hR.xyz), dot(V, hU.xyz), dot(V, hF.xyz));
    float rng = max(h0.z, 1.0), w = max(h0.w, 0.01), vb = max(h0.y, 0.005), nv = max(dot(Nl, Vl), 0.001), e = 0.0, sp = 0.0;
    float3 bt = 0.0;
    [loop] for (int k = 0; k < n; ++k) {
        float e0 = e + sp;
        float4 L = hL[3 * k], F = hL[3 * k + 1], U = hL[3 * k + 2];
        float3 d = Pl - L.xyz;
        float f = dot(d, F.xyz), d2 = dot(d, d);
        if (f < 0.3 || d2 > 3600.0) continue;
        float v = dot(d, U.xyz) / f, hh = max(d2 / (f * f) - 1.0 - v * v, 0.0);
        if (hh > 9.0 * w * w) continue;
        float dv = h1.x - v, mask = lerp(1.0, 0.35, smoothstep(h1.x - h1.z, h1.x + h1.z, v));
        float lamp = F.w * exp(-hh / (2.0 * w * w)) * lerp(0.12, 1.0, exp(-dv * dv / (2.0 * vb * vb))) * mask / (1.0 + d2 / (rng * rng));
        e += L.w * lamp * saturate((dot(Nl, -d * rsqrt(max(d2, 1e-4))) + 0.15) / 1.15);
        bool both = L.w > 1.5;
        float3 R = cross(U.xyz, F.xyz) * (both ? 0.6 : 0.0);
        [loop] for (int j = 0; j < (both ? 2 : 1); ++j) {
            float3 l = normalize(L.xyz + R * (1.0 - 2.0 * j) - Pl);
            float nl = dot(Nl, l);
            if (nl <= 0.0) continue;
            float3 H = normalize(Vl + l);
            sp += lamp * ks * headGGX(max(dot(Nl, H), 0.0), nv, nl, max(dot(Vl, H), 0.0), rough);
        }
        bt += lampTint(U.w) * (e + sp - e0);
    }
    g_bt = e + sp > 1e-6 ? bt / (e + sp) : headTune();
    e = e / sqrt(1.0 + e * e / 1.44);
    return float2(e, sp) * h0.x * hN.z;
}
// everything on a pixel of the track: its place from its ray and depth, its normal from its neighbours'
float3 headlight(float3 ray, float q) {
    float3 P = ray / max(q, 1e-6), N = cross(ddx(P), ddy(P));
    if (q == 1.0 || dot(N, N) < 1e-12 || -P.z > 200.0) return 0.0;
    N = normalize(N);
    if (dot(N, P) > 0.0) N = -N;
    float bl = botLamps(P, N);
    return headAt(P, N, -normalize(P), 0.0, 1.0).rgb + g_bt * bl;
}
)HLSL"
