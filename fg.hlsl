// Flujo óptico por bloques, de grueso a fino y en los dos sentidos, más mezcla con oclusiones.
// Lecturas del parche: en Vulkan [loop] impide desenrollar y la GPU las espera de una en una (3,6 ms en vez de 1,1).
// En D3D no gana nada y FXC tarda 2 s más en compilarlo al arrancar.
#ifdef VULKAN
#define LOOP64 [unroll]
[[vk::push_constant]] cbuffer C {
#else
#define LOOP64 [loop]
cbuffer C : register(b0) {
#endif
    float2 size;     // tamaño de la salida de esta pasada (celdas o píxeles)
    float2 lumaSize; // tamaño del nivel de luma (o del nivel 0 al generar)
    float  t;        // Render: instante a generar (0 = anterior, 1 = nuevo). Search: signo del flujo previo (±1, 0 = sin él). Hud: 1 = historial previo válido
    float  scale;    // factor del vector que llega (2 = viene del nivel grueso)
    uint   coarsest; // 1 = nivel más grueso, búsqueda exhaustiva
    float  opt;      // Hud: protección (1 = normal, 0 = ninguna). Search y Render: 1 = FG_Performance
};
Texture2D<float4> T0 : register(t0);
Texture2D<float4> T1 : register(t1);
Texture2D<float2> F0 : register(t2);
Texture2D<float2> F1 : register(t3);
Texture2D<float>  M  : register(t4);
Texture2D<float4> L  : register(t5);
Texture2D<float4> K  : register(t6);
SamplerState S : register(s0); // lineal, pegado al borde
RWTexture2D<float>  OutL : register(u0);
RWTexture2D<float2> OutF : register(u0);
#if !defined(VULKAN) && defined(FG_HDR_MODE) && FG_HDR_MODE == 2
RWTexture2D<float4> OutC : register(u0);
RWTexture2D<float4> OutC2 : register(u1);
#else
RWTexture2D<unorm float4> OutC : register(u0);
RWTexture2D<unorm float4> OutC2 : register(u1);
#endif
RWTexture2D<float4> OutV : register(u0);

#ifdef VULKAN
[[vk::constant_id(0)]] const uint HDR = 0; // 0 = SDR, 1 = HDR10 (curva PQ), 2 = scRGB (lineal, 1 = 80 nits, admite negativos)
#elif defined(FG_HDR_MODE)
static const uint HDR = FG_HDR_MODE;
#else
static const uint HDR = 0;
#endif
static const float PQ = 1.72; // con esto el blanco de referencia, 203 nits, queda cerca de 1 como en SDR
// Los umbrales de este archivo están ajustados a SDR: todo se compara y se mezcla en una escala parecida.
float3 enc(float3 c) {
    if (HDR == 1) {
        uint3 u = asuint(c), a = u & 0x7fffffffu;
        float3 s = (a > (uint3)0x7f800000u) ? (float3)0.0 : asfloat(min(a, (uint3)0x40800000u) | (u & 0x80000000u));
        return s * PQ;
    }
    if (HDR == 2) {
        uint3 u = asuint(c), absU = u & 0x7fffffffu;
        bool3 isNan = absU > (uint3)0x7f800000u;
        // 0x42fa0000u == 125.0f (10000 nits): NaN -> 0, ±Inf -> ±125
        float3 a = isNan ? (float3)0.0 : asfloat(min(absU, (uint3)0x42fa0000u));
        float3 y = sqrt(a * (80.0 / 203.0));
        y = (y > (float3)1.0) ? ((float3)1.0 + log2(max(y, (float3)1.0))) : y;
        uint3 signBit = isNan ? (uint3)0u : (u & 0x80000000u);
        return asfloat(asuint(y) | signBit);
    }
    return c;
}
// En scRGB, los colores vivos de BT.2020 traen componentes negativos en BT.709; pasar a BT.2020 evita falsos contrastes al detectar HUD.
float3 encHud(float3 c) {
    if (HDR == 2) {
        uint3 u = asuint(c), absU = u & 0x7fffffffu;
        c = (absU > (uint3)0x7f800000u) ? (float3)0.0 : asfloat(min(absU, (uint3)0x42fa0000u) | (u & 0x80000000u));
        c = float3(dot(c, float3(0.627404, 0.329283, 0.043313)), dot(c, float3(0.069097, 0.919540, 0.011362)), dot(c, float3(0.016391, 0.088013, 0.895595)));
    }
    return enc(c);
}
float3 dec(float3 c) {
    if (HDR == 1) {
        uint3 u = asuint(c), a = u & 0x7fffffffu;
        float3 s = (a > (uint3)0x7f800000u) ? (float3)0.0 : asfloat(min(a, (uint3)0x41000000u) | (u & 0x80000000u));
        return s / PQ;
    }
    if (HDR == 2) {
        uint3 u = asuint(c), absU = u & 0x7fffffffu;
        bool3 isNan = absU > (uint3)0x7f800000u;
        float3 y = isNan ? (float3)0.0 : asfloat(min(absU, (uint3)0x40c00000u)); // tope 6.0 (~200k nits)
        float3 lin = (y > (float3)1.0) ? exp2(max(y - (float3)1.0, (float3)0.0)) : y;
        float3 mag = lin * lin * (203.0 / 80.0);
        return isNan ? (float3)0.0 : ((c < (float3)0.0) ? -mag : mag);
    }
    return c;
}

#if defined(VULKAN) && defined(FG_FP16)
#define H1 half
#define H2 half2
#else
#define H1 float
#define H2 float2
#endif

static const float CELL = 4; // píxeles de luma por celda de flujo

float luma(float3 c) {
    if (HDR == 1) return dot(c, float3(0.2627, 0.6780, 0.0593));
    if (HDR == 2) return dot(c, float3(0.2126, 0.7152, 0.0722));
    return dot(c, float3(0.299, 0.587, 0.114));
}

[numthreads(8, 8, 1)] void Luma(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= uint2(size))) return;
    OutL[id.xy] = luma(enc(T0.SampleLevel(S, (id.xy + 0.5) / size, 0).rgb));
}

[numthreads(8, 8, 1)] void Down(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= uint2(size))) return;
    float2 uv = (id.xy + 0.5) / size, d = 0.5 / size;
    OutL[id.xy] = 0.25 * (T0.SampleLevel(S, uv + d * float2(-1, -1), 0).r + T0.SampleLevel(S, uv + d * float2(1, -1), 0).r
                        + T0.SampleLevel(S, uv + d * float2(-1, 1), 0).r + T0.SampleLevel(S, uv + d * float2(1, 1), 0).r);
}

// ---- búsqueda: T0 = luma origen, T1 = luma destino, F0 = flujo de partida ----
groupshared uint gP[36 * 18]; // parche compartido del grupo 8x8 en half2 (2.6 KB)
groupshared uint  gNeed;
static uint gOff;   // inicio del parche 8x8 de este hilo dentro de gP
static float U;     // coste de caer fuera de pantalla: la mitad del contraste del parche
static float lastS; // último error estructural s/32 (sin término de brillo global)
float Pval(uint x, uint y) { uint pk = gP[gOff + y * 18 + (x >> 1)]; return f16tof32((x & 1) ? (pk >> 16) : (pk & 0xffffu)); }

float cost(float2 c, float2 v) {
    float d[32], s = 0, m = 0; uint i;
    LOOP64 for (i = 0; i < 32; i++) { // en ajedrez: la mitad de lecturas y casi la misma puntería
        uint y = i / 4, x = i % 4 * 2 + (y & 1);
        float2 uv = (c + v + float2(x, y) - 3.5) / lumaSize;
        // fuera de pantalla no hay prueba: coste fijo, y así manda el vector heredado del nivel grueso
        d[i] = all(uv == saturate(uv)) ? Pval(x, y) - T1.SampleLevel(S, uv, 0).r : 9;
        m += d[i] < 9 ? d[i] / 32 : 0;
    }
    LOOP64 for (i = 0; i < 32; i++) s += d[i] < 9 ? abs(d[i] - m) : U;
    lastS = s / 32;
    // El brillo de un fundido puede dominar el contraste local.
    return lastS + min(0.1 * abs(m), 0.5 * U);
}

// Cuánto se distingue el parche de lo que hay a esa distancia en su propio cuadro: casi nada si el dibujo se repite
float self(float2 c, float2 v) {
    float s = 0;
    LOOP64 for (uint i = 0; i < 32; i++) { uint y = i / 4, x = i % 4 * 2 + (y & 1); s += abs(Pval(x, y) - T0.SampleLevel(S, (c + v + float2(x, y) - 3.5) / lumaSize, 0).r); }
    return s / 32;
}

[numthreads(8, 8, 1)] void Search(uint3 id : SV_DispatchThreadID, uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID, uint gi : SV_GroupIndex) {
    bool active = all(id.xy < uint2(size));
    static const float2 N[9] = { {0,0}, {-1,-1}, {1,-1}, {-1,1}, {1,1}, {0,-1}, {0,1}, {-1,0}, {1,0} };
    uint i; float2 R[16];
    if (gi == 0) gNeed = 0;
    GroupMemoryBarrierWithGroupSync();
    if (active && scale == 1) { // segunda vuelta: si los vecinos ya dicen lo mismo, no hay nada que corregir
        int2 lim; F0.GetDimensions(lim.x, lim.y);
        float2 v0 = F0[id.xy]; float dif = 0;
        [unroll] for (i = 0; i < 9; i++) dif = max(dif, distance(v0, F0[clamp(int2(id.xy) + int2(i % 3, i / 3) - 1, 0, lim - 1)]));
        [unroll] for (i = 0; i < 16; i++) { // y lo que se mueve más lejos, para las barras repetidas
            R[i] = F0[clamp(int2(id.xy) + int2(N[1 + i % 8] * (i < 8 ? 10 : 24)), 0, lim - 1)]; dif = max(dif, distance(v0, R[i]) - 0.5);
        }
        if (dif < 0.5) { OutF[id.xy] = v0; active = false; }
    }
    if (active) InterlockedOr(gNeed, 1);
    GroupMemoryBarrierWithGroupSync();
    if (!gNeed) return;
    int2 llim = int2(lumaSize) - 1;
    int2 baseP = int2(gid.xy) * 32 - 2;
    [loop] for (uint k = gi; k < 36 * 18; k += 64) {
        uint py = k / 18, px = (k % 18) * 2;
        float v0 = T0[clamp(baseP + int2(px, py), 0, llim)].r;
        float v1 = T0[clamp(baseP + int2(px + 1, py), 0, llim)].r;
        gP[k] = f32tof16(v0) | (f32tof16(v1) << 16);
    }
    GroupMemoryBarrierWithGroupSync();
    if (!active) return;
    gOff = tid.y * (4 * 18) + tid.x * 2;
    float2 c = (id.xy + 0.5) * CELL; // centro de la celda en píxeles de luma
    float mean = 0; U = 0;
    [loop] for (uint y = 0; y < 8; y++) [unroll] for (uint x = 0; x < 8; x++) mean += Pval(x, y) / 64;
    [loop] for (uint y = 0; y < 8; y++) [unroll] for (uint x = 0; x < 8; x++) U += abs(Pval(x, y) - mean) / 128;

    float2 best = 0;
    float c0 = cost(c, 0), s0 = lastS;
    float bc = c0 + 0.001, bs = s0 + 0.001; // el vector nulo siempre compite (HUD, fondos quietos) pero pierde los empates en zonas lisas
    if (coarsest) {
        // Búsqueda en 2 etapas: rejilla paso 2 en -4..4 y refinamiento 3x3 alrededor de los 2 mejores (cubre -5..5 en ~33-41 pasos en vez de 121)
        float2 best2 = 0; float bc2 = 1e9;
        [loop] for (int y = -4; y <= 4; y += 2) [loop] for (int x = -4; x <= 4; x += 2) {
            float k = (x == 0 && y == 0) ? c0 : (cost(c, float2(x, y)) + 0.0005 * length(float2(x, y)));
            float ks = (x == 0 && y == 0) ? s0 : lastS;
            if (k < bc) { bc2 = bc; best2 = best; bc = k; bs = ks; best = float2(x, y); }
            else if (k < bc2) { bc2 = k; best2 = float2(x, y); }
        }
        float2 c1 = best, c2 = best2;
        bool tryC2 = bc2 < bc + 0.015 && dot(c2 - c1, c2 - c1) > 1.5;
        [loop] for (int dy = -1; dy <= 1; dy++) [loop] for (int dx = -1; dx <= 1; dx++) {
            if (dx == 0 && dy == 0) continue;
            float2 v = c1 + float2(dx, dy);
            float k = cost(c, v) + 0.0005 * length(v);
            if (k < bc) { bc = k; bs = lastS; best = v; }
            if (tryC2) {
                v = c2 + float2(dx, dy);
                k = cost(c, v) + 0.0005 * length(v);
                if (k < bc) { bc = k; bs = lastS; best = v; }
            }
        }
    } else {
        int2 lim; F0.GetDimensions(lim.x, lim.y);
        float2 prevV = float2(1e9, 1e9);
        [loop] for (i = 0; i < 9; i++) {
            float2 v = F0[clamp(int2((id.xy + 0.5) / scale) + int2(N[i]), 0, lim - 1)] * scale;
            if (dot(v, v) < 1e-4) {
                float k = c0 + (i ? 0.0005 : 0);
                if (k < bc) { bc = k; bs = s0; best = v; }
                continue;
            }
            if (i > 0 && (dot(v - prevV, v - prevV) < 0.01 || dot(v - best, v - best) < 0.01)) continue;
            prevV = v;
            float k = cost(c, v) + (i ? 0.0005 : 0);
            if (k < bc) { bc = k; bs = lastS; best = v; }
        }
        // Barras repetidas: saltar a la de al lado encaja casi igual. Entre empatados gana lo que se mueve alrededor.
        if (scale == 1) {
            float2 o = best; float bv = 1e9; uint j;
            [loop] for (i = 0; i < 17; i++) { // el primero es el que ya está
                float2 v = i ? R[i - 1] : o; float n = 0; bool dup = i && distance(v, o) < 1.5;
                [unroll] for (j = 0; j < 16; j++) { bool q = distance(v, R[j]) < 1.5; n += q; dup = dup || (q && j + 1 < i); }
                if (dup) continue;
                float k = i ? cost(c, v) : bc, ks = i ? lastS : bs, w = k - 0.06 * n / 16;
                if (w < bv && (!i || self(c, v - o) < U)) { bv = w; bc = k; bs = ks; best = v; }
            }
        }
        // Nada encaja (estructuralmente, sin confundir fundidos globales con mal flujo): probar más lejos.
        if (scale > 1 && bs > 0.02) {
            float2 prevFar = best;
            [loop] for (i = 0; i < 24; i++) {
                float2 v = F0[clamp(int2((id.xy + 0.5) / scale + N[1 + i % 8] * float(2u << (i / 8))), 0, lim - 1)] * scale;
                if (dot(v, v) < 1e-4 || dot(v - best, v - best) < 0.01 || dot(v - prevFar, v - prevFar) < 0.01) continue;
                prevFar = v;
                float k = cost(c, v) + 0.002;
                if (k < bc) { bc = k; bs = lastS; best = v; }
            }
        }
        // Con la cámara girando, el personaje y lo que sujeta casi no se mueven en pantalla: probar también cerca de cero
        bool fast = length(best) > 0.012 * lumaSize.x;
        if (scale > 1 && bs > (length(best) > 0.02 * lumaSize.x ? 0.006 : 0.02)) [loop] for (i = 0; i < 25; i++) {
            float2 v = float2(i % 5, i / 5) - 2;
            float cv = (i == 12) ? c0 : cost(c, v);
            float cs = (i == 12) ? s0 : lastS;
            float k = fast ? cv * 0.5 : cv + 0.002;
            if (k < bc) { bc = k; bs = cs; best = v; }
        }
        float2 o = best;
        // Predictor temporal: si nada espacial encajó en un bloque con textura, probar el flujo del cuadro anterior.
        if (t != 0 && bs > 0.02 && U > 0.02 && lumaSize.x >= 320) {
            float2 vp = F1[id.xy] * t;
            if (dot(vp, vp) > 0.25 && all(abs(vp) < 1000)) {
                float k = cost(c, vp) + 0.002;
                if (k < bc) { bc = k; bs = lastS; best = vp; o = vp; }
            }
        }
        // la segunda vuelta (scale = 1) ya viene afinada, y a un vector que ya encaja le basta el subpíxel
        if (scale > 1 && bs > 0.006) [loop] for (i = 1; i < 9; i++) {
            float k = cost(c, o + N[i]) + 0.0005;
            if (k < bc) { bc = k; bs = lastS; best = o + N[i]; }
        }
    }
#ifdef VULKAN
    // En parches lisos y ya alineados el gradiente no permite afinar el vector.
    if (U < 0.0001 && bs < 0.0001 && all(best == 0)) { OutF[id.xy] = best; return; }
    // En panorámicas, recortar la segunda iteración en niveles gruesos propaga el error a los finos.
    uint iterations = (opt || (U < 0.004 && bs < 0.001)) ? 1u : 2u;
#else
    uint iterations = opt ? 1u : 2u;
#endif
    // Lucas-Kanade inverso: precisión de subpíxel
    float3 H = float3(1e-4, 0, 1e-4);
    [loop] for (uint y = 0; y < 8; y++) [unroll] for (uint x = 0; x < 8; x++) {
        float2 g = float2(Pval(min(x + 1, 7), y) - Pval(max(x, 1) - 1, y), Pval(x, min(y + 1, 7)) - Pval(x, max(y, 1) - 1)) * 0.5;
        H += float3(g.x * g.x, g.x * g.y, g.y * g.y);
    }
    float inv = 1 / (H.x * H.z - H.y * H.y);
    [loop] for (uint n = 0; n < iterations; n++) {
        float2 b = 0; float3 e = 0;
        [loop] for (uint y = 0; y < 8; y++) [unroll] for (uint x = 0; x < 8; x++) {
            float2 g = float2(Pval(min(x + 1, 7), y) - Pval(max(x, 1) - 1, y), Pval(x, min(y + 1, 7)) - Pval(x, max(y, 1) - 1)) * 0.5;
            float d = T1.SampleLevel(S, (c + best + float2(x, y) - 3.5) / lumaSize, 0).r - Pval(x, y);
            b += g * d; e += float3(g, d);
        }
        b -= e.xy * e.z / 64; // sin el cambio de brillo del parche
        float2 delta = clamp(float2(H.z * b.x - H.y * b.y, H.x * b.y - H.y * b.x) * inv, -1, 1);
        float2 v = best - delta;
        float k = cost(c, v);
        if (k < bc) {
            bc = k; best = v;
            if (dot(delta, delta) < 0.0004) break;
        } else {
            break; // sin mejora, la siguiente iteración repetiría el mismo cálculo
        }
    }
    // Una línea no dice cuánto resbala a lo largo: probar solo lo que avanza de través
    float dif2 = H.x - H.z, root = sqrt(dif2 * dif2 + 4 * H.y * H.y);
    float2 nn = dif2 >= 0 ? float2(dif2 + root, 2 * H.y) : float2(2 * H.y, root - dif2);
    if (dot(nn, nn) > 1e-9) {
        nn = normalize(nn); float2 v = nn * dot(nn, best); float k = cost(c, v);
        if (k < bc) { bc = k; best = v; }
    }
    OutF[id.xy] = best;
}

// Mediana vectorial 3x3: quita vectores sueltos sin promediar los bordes de los objetos
[numthreads(8, 8, 1)] void Median(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= uint2(size))) return;
    H2 v[9]; uint i, j;
    [unroll] for (i = 0; i < 9; i++) v[i] = H2(F0[clamp(int2(id.xy) + int2(i % 3, i / 3) - 1, 0, int2(size) - 1)]);
    float bd = 1e9; H2 best = v[4];
    [unroll] for (i = 0; i < 9; i++) {
        float d = i == 4 ? -0.25 : 0;
        [unroll] for (j = 0; j < 9; j++) { float2 dv = float2(v[i] - v[j]); d += length(dv); }
        if (d < bd) { bd = d; best = v[i]; }
    }
    OutF[id.xy] = float2(best);
}

// Cambio de plano, como en LSFG: compara los cuadros en una rejilla de 64x36.
// T0 = luma anterior, T1 = luma nueva, F0 = luma de dos cuadros antes.
// Tienen que cambiar el brillo y su reparto por zonas, y de golpe: una cámara rápida cambia igual en cada cuadro.
// Si hay corte, marca el primer vector del flujo con CUT y Render enseña el cuadro real más cercano.
static const float CUT = 6e4;
groupshared int  gHist[256], gBefore[256]; // 4x4 zonas de 16 niveles: suma un cuadro y resta el siguiente
groupshared uint gLuma, gMoved, gMovedBefore, gStill, gZoneDiff[16];

[numthreads(64, 1, 1)] void Cut(uint x : SV_GroupIndex) {
    uint i, d = 0, still = 0; uint2 m = 0; uint zc[4] = { 0, 0, 0, 0 };
    [unroll] for (i = 0; i < 4; i++) { gHist[x * 4 + i] = 0; gBefore[x * 4 + i] = 0; }
    if (x == 0) { gLuma = 0; gMoved = 0; gMovedBefore = 0; gStill = 0; }
    if (x < 16) gZoneDiff[x] = 0;
    GroupMemoryBarrierWithGroupSync();
    uint zx = x / 16;
    [loop] for (uint y = 0; y < 36; y++) {
        float2 uv = (float2(x, y) + 0.5) / float2(64, 36);
        float3 l = 255 * saturate((HDR ? 0.75 : 1) * float3(T0.SampleLevel(S, uv, 0).r, T1.SampleLevel(S, uv, 0).r, F0.SampleLevel(S, uv, 0).x));
        uint zy = y / 9, zone = (zy * 4 + zx) * 16;
        InterlockedAdd(gHist[zone + uint(l.x) / 16], 1);
        InterlockedAdd(gHist[zone + uint(l.y) / 16], -1);
        InterlockedAdd(gBefore[zone + uint(l.z) / 16], 1);
        InterlockedAdd(gBefore[zone + uint(l.x) / 16], -1);
        float dif = abs(l.x - l.y);
        d += uint(dif * 16);
        float thr = min(0.35, 0.05 + 0.006 * max(l.x, l.y));
        if (dif < thr) still++;
        else zc[zy]++;
    }
    InterlockedAdd(gLuma, d); InterlockedAdd(gStill, still);
    [unroll] for (i = 0; i < 4; i++) if (zc[i]) InterlockedAdd(gZoneDiff[i * 4 + zx], zc[i]);
    GroupMemoryBarrierWithGroupSync();
    [unroll] for (i = 0; i < 4; i++) m += uint2(abs(int2(gHist[x * 4 + i], gBefore[x * 4 + i])));
    InterlockedAdd(gMoved, m.x); InterlockedAdd(gMovedBefore, m.y);
    GroupMemoryBarrierWithGroupSync();
    // Corte: >10/255 de brillo, >35 % del reparto y >2x que el cuadro de antes.
    // Duplicado exacto (cadencia 12->24 / pulldown 3:2): >=2300/2304 quietos, brillo e histograma mínimos -> float2(CUT, 2).
    // Auto-pausa en menús/escenas estáticas con cursor: >=96 % quieto, cambio localizado en <=4 zonas, brillo e histograma bajos -> float2(CUT, 1).
    if (x == 0) {
        if (gLuma > 10 * 16 * 2304 && gMoved > 0.35 * 2 * 2304 && gMoved > 2 * gMovedBefore) OutF[uint2(0, 0)] = float2(CUT, 0);
        else if (gStill >= 2300 && gLuma < 16 * 2304 && gMoved < 0.01 * 2 * 2304) OutF[uint2(0, 0)] = float2(CUT, 2);
        else {
            uint az = 0;
            [unroll] for (i = 0; i < 16; i++) az += gZoneDiff[i] >= 2 ? 1u : 0u;
            if (gStill >= 2212 && az <= 4 && gLuma < 4 * 16 * 2304 && gMoved < 0.08 * 2 * 2304) OutF[uint2(0, 0)] = float2(CUT, 1);
        }
    }
}

// ---- generación: T0/T1 = color anterior/nuevo, F0/F1 = flujo adelante/atrás (celdas del nivel 0) ----
bool inside(float2 p) { return all(p >= 0) && all(p <= size); }
float2 cells() { return lumaSize / size / CELL; } // celdas por píxel de salida
float2 flowNear(Texture2D<float2> F, float2 p) {  // sin mezclar vecinos: respeta los bordes de objeto
    int2 n; F.GetDimensions(n.x, n.y);
    return F[clamp(int2(p * cells()), 0, n - 1)] * size / lumaSize;
}
float2 flowLin(Texture2D<float2> F, float2 p) {   // suave: giros y zoom sin escalones
    float2 n; F.GetDimensions(n.x, n.y);
    return F.SampleLevel(S, p * cells() / n, 0) * size / lumaSize;
}

// Catmull-Rom en 5 lecturas: como la bilineal, pero sin ablandar la imagen al moverla menos de un píxel
float3 sharp(Texture2D T, float2 p) {
    float2 c = floor(p - 0.5) + 0.5, f = p - c;
    float2 w0 = f * (-0.5 + f * (1 - 0.5 * f)), w1 = 1 + f * f * (1.5 * f - 2.5), w2 = f * (0.5 + f * (2 - 1.5 * f)), w3 = f * f * (0.5 * f - 0.5);
    float2 w12 = w1 + w2, m = (c + w2 / w12) / size, a = (c - 1) / size, b = (c + 2) / size;
    float3 mid = T.SampleLevel(S, m, 0).rgb;
    float4 r = float4(mid, 1) * w12.x * w12.y
             + float4(T.SampleLevel(S, float2(m.x, a.y), 0).rgb, 1) * w12.x * w0.y + float4(T.SampleLevel(S, float2(a.x, m.y), 0).rgb, 1) * w0.x * w12.y
             + float4(T.SampleLevel(S, float2(b.x, m.y), 0).rgb, 1) * w3.x * w12.y + float4(T.SampleLevel(S, float2(m.x, b.y), 0).rgb, 1) * w12.x * w3.y;
    return enc(max(r.rgb / r.a, HDR == 2 ? min(mid, 0) : 0)); // en scRGB un negativo es un color más vivo, no un error
}

// HUD: píxeles pegados a la pantalla que el flujo arrastraría con el fondo. Letras y líneas finas pesan menos
// que el fondo en su bloque de búsqueda, así que se miran de uno en uno: 1 = el píxel resalta entre sus vecinos,
// no cambia de un cuadro a otro y el movimiento del flujo no lo explica mejor que estar quieto.
float far(float3 a, float3 b) { float3 d = abs(a - b); return max(d.r, max(d.g, d.b)); }
[numthreads(8, 8, 1)] void Hud(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= uint2(size))) return;
    if (opt <= 0 || F0[uint2(0, 0)].x >= CUT * 0.99) { OutL[id.xy] = 0; return; }
    float2 p = id.xy + 0.5;
    static const float2 R[8] = { {-2,0}, {2,0}, {0,-2}, {0,2}, {-12,-12}, {12,-12}, {-12,12}, {12,12} };
    // Con todo el entorno casi parado no hay nada que proteger. Comprobar flujo antes evita leer T0/T1 en fondos quietos.
    float fast2 = 0; float2 v = 0; // el movimiento más rápido del entorno: el del fondo si esto es HUD
    uint j;
    [unroll] for (j = 0; j < 4; j++) { float2 f = flowLin(F0, p + R[j] * 16); float d2 = dot(f, f); if (d2 > fast2) { fast2 = d2; v = f; } }
    if (fast2 <= 4) [unroll] for (j = 0; j < 8; j++) { // y a 72 y 96 px: con un solo anillo, un hueco sin flujo dejaba letras sin proteger
        float2 f = flowLin(F0, p + R[j] * (j < 4 ? 48 : 6)); float d2 = dot(f, f); if (d2 > fast2) { fast2 = d2; v = f; }
    }
    if (fast2 <= 4) { OutL[id.xy] = 0; return; }
    float fast = sqrt(fast2);
    float3 a = encHud(T0[id.xy].rgb), z = encHud(T1[id.xy].rgb);
    float still = far(a, z);
    if (HDR < 2 && still >= (HDR == 1 ? 0.4 * PQ : 0.4) * opt) { OutL[id.xy] = 0; return; }
    float ida = far(a, encHud(T1.SampleLevel(S, (p + flowLin(F0, p)) / size, 0).rgb)), vuelta = far(z, encHud(T0.SampleLevel(S, (p + flowLin(F1, p)) / size, 0).rgb)), moved = min(ida, vuelta);
    // Guarda anti-fantasma estricta: si el flujo explica mejor el píxel (objeto móvil o HUD que desapareció), resetear a 0.
    if (still > moved + 0.01) { OutL[id.xy] = 0; return; }
    float g = 0; // contraste con el mismo vecino en los dos cuadros: si cambia de lado, es algo fino que pasa por aquí
    [unroll] for (uint i = 0; i < 4; i++) {
        float2 q = (p + R[i]) / size; // con enteros, el compilador de Wine lee otro vecino
        g = max(g, min(far(a, encHud(T0.SampleLevel(S, q, 0).rgb)), far(z, encHud(T1.SampleLevel(S, q, 0).rgb))));
    }
    // A 12 px se ve el interior de barras y letras gruesas, pero solo aporta si ni el flujo local ni el del entorno explican el píxel.
    float hi = max(ida, vuelta);
    if (hi > still + 0.03) {
        float otro = min(hi, far(encHud(T0.SampleLevel(S, (p - v / 2) / size, 0).rgb), encHud(T1.SampleLevel(S, (p + v / 2) / size, 0).rgb)));
        float w12 = saturate((otro - still) / 0.03 - 1);
        if (w12 > 0) [unroll] for (uint i = 4; i < 8; i++) {
            float2 q = (p + R[i]) / size;
            g = max(g, min(far(a, encHud(T0.SampleLevel(S, q, 0).rgb)), far(z, encHud(T1.SampleLevel(S, q, 0).rgb))) * w12);
        }
    }
#ifdef VULKAN
    // L apunta al tercer color del anillo en este pase. Exigir persistencia y contraste.
    if (t > 0 && g > 0.12 && still < 0.02 && moved > 0.06) {
        float drift = max(still, far(a, encHud(L[id.xy].rgb)));
        g *= 1 + 0.35 * saturate(1 - 25 * drift);
    }
#endif
    float fastW = saturate(fast / 2 - 1);
    float curHud = saturate(2 - still / (0.2 * opt * g + 1e-4)) * saturate((g - still) * opt / 0.06 - 0.5) * fastW;
    float hudVal = curHud;
    // Memoria temporal para HUD semitransparente (minimapas, barras, subtítulos): exige contraste persistente,
    // fuerte desacuerdo del flujo y consistencia de 3 cuadros (L en Vulkan) para evitar falsos positivos en paneos/desoclusiones/fundidos.
    if (t > 0 && g > 0.08 && still < 0.18 * opt && moved > max(still * 1.5, still + 0.05)) {
        float prevHud = M[id.xy];
        bool hasPrev = prevHud > 0.05;
        float maxStill = (hasPrev ? 0.18 : 0.14) * opt;
        bool persistOk = hasPrev || (still < maxStill && moved > max(still * 1.6, still + 0.06));
#ifdef VULKAN
        if (persistOk) {
            float3 cPrev2 = encHud(L[id.xy].rgb);
            float still3 = far(a, cPrev2);
            persistOk = still3 < maxStill && far(z, cPrev2) < maxStill * 1.5 && moved > max(still3 * (hasPrev ? 1.4 : 1.5), still3 + (hasPrev ? 0.03 : 0.04));
        }
#endif
        if (persistOk) {
            float softHud = saturate(2 - still / (0.40 * opt * g + 1e-4)) * saturate((g - 0.5 * still) * opt / 0.06 - 0.5) * fastW;
            hudVal = hasPrev ? max(curHud, lerp(prevHud, max(curHud, softHud), 0.40)) : max(curHud, softHud * 0.35);
        }
    }
    OutL[id.xy] = hudVal;
}

// Dos capas por cada 2x2 celdas: el movimiento de lo que va delante y el del fondo, si alrededor hay dos.
// Algo más estrecho que lo que se desplaza respecto al fondo lo deja ver entero en los dos cuadros: en medio encajan
// los dos movimientos y el color no dice cuál va delante. Va delante el que ocupa menos.
// T0/T1 = luma anterior/nueva, F0/F1 = flujo adelante/atrás. Todo en píxeles de luma.
// Los [unroll] son para que V quede en registros: en bucle va a memoria y cuesta 0,4 ms más (RX 9070 XT, 1440p).
[numthreads(8, 8, 1)] void Layers(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= uint2(size))) return;
    H2 V[98]; float2 bg = 0, alt = 0; float far = 0; int top = 0, area = 0, cnt; uint i, n;
    [unroll] for (i = 0; i < 98; i++) {
        int2 q = clamp(int2(id.xy) * 2 + 1 + (int2(i % 49 % 7, i % 49 / 7) - 3) * 4, 0, int2(lumaSize / CELL + 0.75) - 1);
        float2 fv = i < 49 ? F0[q] : -F1[q];
        V[i] = H2(fv); far = max(far, distance(fv, float2(V[0])));
    }
    if (far < 8) { OutV[id.xy] = 0; return; } // nadie puede estar a 16 de nadie
    [loop] for (i = 0; i < 98; i += 3) {
        cnt = 0;
        [unroll] for (n = 0; n < 98; n += 2) {
            H2 d = V[i] - V[n];
            cnt += (d.x * d.x + d.y * d.y) < H1(4.0);
        }
        if (cnt > top) { top = cnt; bg = float2(V[i]); }
    }
    top = 1;
    [loop] for (i = 0; i < 98; i += 3) if (distance(float2(V[i]), bg) > 4) {
        cnt = 0;
        [unroll] for (n = 0; n < 98; n += 2) {
            H2 d = V[i] - V[n];
            cnt += (d.x * d.x + d.y * d.y) < H1(4.0);
        }
        if (cnt > top) { top = cnt; alt = float2(V[i]); }
    }
    if (top < 2) { OutV[id.xy] = 0; return; }
    [loop] for (i = 0; i < 49; i++) { // quién explica más superficie, punto a punto: en los huecos lisos el flujo copia al objeto
        float2 q = (id.xy * 2 + 1 + (float2(i % 7, i / 7) - 3) * 4.0) * CELL + float2(i % 3, i % 5); float a = T0.SampleLevel(S, q / lumaSize, 0).r;
        float d = abs(a - T1.SampleLevel(S, (q + bg) / lumaSize, 0).r) - abs(a - T1.SampleLevel(S, (q + alt) / lumaSize, 0).r);
        area += d > 0.004 ? -1 : d < -0.004 ? 1 : 0;
    }
    // Con una de las dos quieta casi siempre es HUD, que ya tiene su máscara: como capa le mordía las letras.
    OutV[id.xy] = abs(area) < 8 || distance(bg, alt) < 16 || min(length(bg), length(alt)) < 1.5 ? 0 : area < 0 ? float4(alt, bg) : float4(bg, alt);
}

// Mapa de confianza, desoclusión y contenido efímero (partículas/lluvia/fuego) a media resolución de luma.
// T0/T1 = luma anterior/nueva, F0/F1 = flujo adelante/atrás, M = máscara HUD, L = capas.
// OutV: .x = occA (favorecer T0), .y = occZ (favorecer T1), .z = ephemeral, .w = conf (0..1).
[numthreads(8, 8, 1)] void Conf(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= uint2(size))) return;
    if (F0[uint2(0, 0)].x >= CUT * 0.99) { OutV[id.xy] = float4(0, 0, 0, 1); return; }

    float2 uv = (id.xy + 0.5) / size;
    float2 pl = uv * lumaSize;
    float2 hStep = 3.0 / size;
    float hud = max(M.SampleLevel(S, uv, 0), max(
        max(M.SampleLevel(S, saturate(uv + float2(-hStep.x, 0)), 0), M.SampleLevel(S, saturate(uv + float2(hStep.x, 0)), 0)),
        max(M.SampleLevel(S, saturate(uv + float2(0, -hStep.y)), 0), M.SampleLevel(S, saturate(uv + float2(0, hStep.y)), 0))));
    if (hud > 0.15) { OutV[id.xy] = float4(0, 0, 0, 1); return; }

    int2 fDim; F0.GetDimensions(fDim.x, fDim.y);
    int2 fc = clamp(int2(uv * float2(fDim)), 0, fDim - 1);
    float2 f0 = F0[fc]; // nearest: respeta saltos nítidos en bordes de desoclusión
    float2 f1 = F1[fc];
    float2 f0Lin = F0.SampleLevel(S, uv, 0);
    float2 f1Lin = F1.SampleLevel(S, uv, 0);

    // 1. Coherencia bidireccional en píxeles de luma
    float2 uvFwd = (pl + f0) / lumaSize;
    float2 uvBwd = (pl + f1) / lumaSize;
    bool inFwd = all(uvFwd == saturate(uvFwd));
    bool inBwd = all(uvBwd == saturate(uvBwd));
    float2 f1AtFwd = F1.SampleLevel(S, saturate(uvFwd), 0);
    float2 f0AtBwd = F0.SampleLevel(S, saturate(uvBwd), 0);
    float errFwd = inFwd ? length(f0 + f1AtFwd) : 16.0;
    float errBwd = inBwd ? length(f1 + f0AtBwd) : 16.0;
    float tolFwd = 1.0 + 0.08 * length(f0);
    float tolBwd = 1.0 + 0.08 * length(f1);

    float okFwd  = saturate(1.5 - errFwd / tolFwd);
    float okBwd  = saturate(1.5 - errBwd / tolBwd);
    float badFwd = saturate((errFwd - 2.0 * tolFwd) / max(1.8, 1.5 * tolFwd));
    float badBwd = saturate((errBwd - 2.0 * tolBwd) / max(1.8, 1.5 * tolBwd));

    // 2. Coherencia espacial 3x3 en F0 y F1
    float spDiff = 0;
    [unroll] for (int dy = -1; dy <= 1; dy++) {
        [unroll] for (int dx = -1; dx <= 1; dx++) {
            if (dx == 0 && dy == 0) continue;
            int2 q = clamp(fc + int2(dx, dy), 0, fDim - 1);
            spDiff = max(spDiff, max(length(F0[q] - f0), length(F1[q] - f1)));
        }
    }
    float spTol = 2.0 + 0.12 * max(length(f0), length(f1));
    float spConf = saturate(1.4 - spDiff / (2.5 * spTol));

    // 3. Análisis centrado en el punto medio (aM = pl - 0.5*vMid, zM = pl + 0.5*vMid):
    //    Compara centro vs anillo diagonal (+/-4, +/-2.5 luma) para detectar partículas/chispas/lluvia
    //    presentes en un solo cuadro sobre fondo coherente, descontando fundidos aditivos y multiplicativos.
    float2 vMid = 0.5 * (f0Lin - f1Lin);
    float2 aM = pl - 0.5 * vMid;
    float2 zM = pl + 0.5 * vMid;
    bool inMid = all(aM >= 0 && aM <= lumaSize && zM >= 0 && zM <= lumaSize);
    float cA0 = T0.SampleLevel(S, saturate(aM / lumaSize), 0).r;
    float cZ0 = T1.SampleLevel(S, saturate(zM / lumaSize), 0).r;

    static const float2 R4[4] = { {-4.0, -2.5}, {4.0, -2.5}, {-4.0, 2.5}, {4.0, 2.5} };
    float rA = 0, rZ = 0, rDiff = 0, rDiff2 = 0, rA2 = 0, rZ2 = 0;
    [unroll] for (uint j = 0; j < 4; j++) {
        float va = T0.SampleLevel(S, saturate((aM + R4[j]) / lumaSize), 0).r;
        float vz = T1.SampleLevel(S, saturate((zM + R4[j]) / lumaSize), 0).r;
        float dr = va - vz;
        rA += va * 0.25; rZ += vz * 0.25;
        rA2 += va * va * 0.25; rZ2 += vz * vz * 0.25;
        rDiff += dr * 0.25; rDiff2 += dr * dr * 0.25;
    }
    float stdRingA = sqrt(max(0.0, rA2 - rA * rA));
    float stdRingZ = sqrt(max(0.0, rZ2 - rZ * rZ));
    // Error estructural del anillo (descontando fundido aditivo y multiplicativo)
    float ringStdD = sqrt(max(0.0, rDiff2 - rDiff * rDiff));
    float relScale = clamp(abs(rDiff) / (max(rA, rZ) + 0.05), 0.0, 0.35);
    float ringFade = max(0.0, abs(rDiff) - 0.22 * max(rA, rZ) - 0.02);
    float ringErr = max(max(0.0, ringStdD - max(0.35, relScale) * max(stdRingA, stdRingZ)), ringFade);

    // Desviación del centro respecto a su propio anillo y desacuerdo central descontando fundido multiplicativo
    float devA = abs(cA0 - rA);
    float devZ = abs(cZ0 - rZ);
    float centerDiff = max(0.0, abs((cA0 - cZ0) - rDiff) - relScale * max(devA, devZ));
    float biConf = min(okFwd, okBwd);
    float hudMid = max(hud, max(M.SampleLevel(S, saturate(aM / lumaSize), 0), M.SampleLevel(S, saturate(zM / lumaSize), 0)));
    float nonHud = saturate(1.0 - hudMid * 10.0);

    // 4. Desoclusión geométrica: un sentido roto + el otro consistente + salto de flujo/borde (o borde de pantalla)
    float flowJump = max(length(f0 + f1), spDiff);
    float edgeW = saturate((flowJump - 2.0) / 4.0);
    if (any(L.SampleLevel(S, uv, 0) != 0)) edgeW = max(edgeW, 0.7);
    float occA = badFwd * okBwd * max(edgeW, inFwd ? 0.0 : 1.0) * nonHud;
    float occZ = badBwd * okFwd * max(edgeW, inBwd ? 0.0 : 1.0) * nonHud;

    // 5. Partículas / efímeros:
    //    (a) Transitorio puntual sobre fondo coherente: centro discrepa, anillo coincide, un solo lado tiene estructura
    //        y el pico NO es estático en pantalla (stillA/stillZ alto descarta HUD/texto semitransparente fijo).
    float stillA = abs(cA0 - T1.SampleLevel(S, saturate(aM / lumaSize), 0).r);
    float stillZ = abs(cZ0 - T0.SampleLevel(S, saturate(zM / lumaSize), 0).r);
    float bgStable = (inMid ? 1.0 : 0.0) * smoothstep(0.40, 0.85, biConf) * (1.0 - smoothstep(0.04, 0.15, ringErr));
    float spikeA = bgStable * smoothstep(0.04, 0.14, centerDiff) * smoothstep(0.025, 0.09, devA - 1.8 * devZ) * smoothstep(0.03, 0.10, stillA); // pico en T0 -> T1 limpio
    float spikeZ = bgStable * smoothstep(0.04, 0.14, centerDiff) * smoothstep(0.025, 0.09, devZ - 1.8 * devA) * smoothstep(0.03, 0.10, stillZ); // pico en T1 -> T0 limpio
    //    (b) Efímero turbulento/roto (humo denso, cruce de partículas): flujo roto en ambos sentidos + desacuerdo fotométrico.
    float biBroken = saturate((min(errFwd, errBwd) - 1.5) / 4.0);
    float turbEph = biBroken * smoothstep(0.05, 0.16, max(centerDiff, ringErr)) * (1.0 - max(occA, occZ));
    float ephemeral = saturate(max(max(spikeA, spikeZ), turbEph) * nonHud);

    // Si hay partícula puntual en un lado, codificar el lado limpio en occA/occZ (occA = T0 limpio, occZ = T1 limpio)
    occA = max(occA, spikeZ * nonHud);
    occZ = max(occZ, spikeA * nonHud);

    // 6. Confianza global del flujo (0..1)
    float photoNorm = max(centerDiff, ringErr) / (max(stdRingA, stdRingZ) + 0.06);
    float photoConf = saturate(1.3 - photoNorm * 1.1);
    float conf = saturate(biConf * (0.65 + 0.35 * spConf) * (0.5 + 0.5 * photoConf) * (1.0 - 0.90 * ephemeral));

    OutV[id.xy] = float4(saturate(occA), saturate(occZ), ephemeral, conf);
}

[numthreads(8, 8, 1)] void Render(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= uint2(size))) return;
    float2 p = id.xy + 0.5;
    if (t > 1.0001) {
        if (F0[uint2(0, 0)].x >= CUT * 0.99) { OutC[id.xy] = float4(T1[id.xy].rgb, 1); return; }
        float e = clamp(t - 1.0, 0.0, 1.0);
        float hud = M.SampleLevel(S, p / size, 0);
        if (hud > 0.99) { OutC[id.xy] = float4(T1[id.xy].rgb, 1); return; }
        float3 curC = enc(T1[id.xy].rgb);
        static const float2 D[5] = { {-1.5,-1.5}, {1.5,-1.5}, {-1.5,1.5}, {1.5,1.5}, {0,0} };
        float4 lay = L[uint2(p * cells()) / 2] * (size / lumaSize).xyxy;
        bool hasLay = any(lay != 0);
        float4 acc = 0, sum[3]; float2 done[3]; uint i, j;
        [unroll] for (i = 0; i < 3; i++) { done[i] = 1e9; sum[i] = 0; }
        float2 baseV = -flowLin(F1, p);
#ifdef VULKAN
        // Un paneo rápido coherente conserva todo el recorrido. En giros con
        // desacuerdo ida/vuelta, acortar la predicción antes de buscar el origen.
        if (dot(baseV, baseV) > 400) {
            float speed = length(baseV);
            float mismatch = length(flowLin(F0, p - baseV) - baseV);
            e *= 1 - 0.65 * smoothstep(20, 64, speed) * smoothstep(0.15, 0.65, mismatch / speed);
        }
#endif
        float2 vIter = baseV;
        [unroll] for (j = 0; j < 2; j++) vIter = -flowLin(F1, clamp(p - e * vIter, 0.5, size - 0.5));
        float neighDiff = 0;
        [unroll] for (j = 0; j < 4; j++) neighDiff = max(neighDiff, length(-flowNear(F1, p + 3 * D[j]) - vIter));
        bool uniformFlow = !hasLay && neighDiff < 1.0;
        // Estela recién destapada en extrapolación: el objeto (baseV) ocupaba zTrail en T0 (F0(zTrail)≈baseV) y ya salió de allí en T1 (-F1(zTrail)≈vBehind≠baseV).
        if (!uniformFlow) {
            float baseLen = length(baseV);
            if (baseLen > 5.0 || hasLay) {
                float2 zTrail = p - e * baseV;
                if (inside(zTrail)) {
                    float2 vBehind = -flowNear(F1, zTrail);
                    float gap = length(vBehind - baseV);
                    if (gap > 5.0) {
                        float2 f0Trail = flowLin(F0, zTrail);
                        bool wasFgInT0 = length(f0Trail - baseV) < min(0.45 * gap, length(f0Trail - vBehind));
                        bool layOk = !hasLay || (distance(baseV, lay.zw) < distance(baseV, lay.xy) && distance(vBehind, lay.xy) < 0.45 * length(lay.zw - lay.xy));
                        if (wasFgInT0 && layOk) {
                            float2 vBg = hasLay ? lay.xy : vBehind;
                            float2 aBg = p - (1.0 + e) * vBg;
                            float2 zBg = p - e * vBg;
                            bool hasT0Bg = inside(aBg) && length(flowLin(F0, aBg) - vBg) < 3.0 && M.SampleLevel(S, aBg / size, 0) < 0.5;
                            bool hasT1Bg = !hasT0Bg && inside(zBg) && length(flowLin(F1, zBg) + vBg) < 3.0 && M.SampleLevel(S, zBg / size, 0) < 0.5;
                            if (hasT0Bg || hasT1Bg || (length(vBg) < 4.0 && M.SampleLevel(S, zTrail / size, 0) < 0.5)) {
                                float3 bgCol = hasT0Bg ? sharp(T0, aBg) : hasT1Bg ? sharp(T1, zBg) : sharp(T1, zTrail);
                                OutC[id.xy] = float4(dec(hud > 0 ? lerp(bgCol, curC, hud) : bgCol), 1);
                                return;
                            }
                        }
                    }
                }
            }
        }
        bool good = false;
        [loop] for (i = 0; i < 11; i++) {
            if (good) break;
            if (opt && i > 1 && i < 10) continue;
            float2 v = 0;
            if (i == 0) v = vIter;
            else if (i == 1) {
                float2 vf = flowLin(F0, clamp(p - (1.0 + e) * baseV, 0.5, size - 0.5));
                v = flowLin(F0, clamp(p - (1.0 + e) * vf, 0.5, size - 0.5));
            }
            else if (i < 6) {
                v = -flowNear(F1, p + 3 * D[i - 2]);
                v = -flowLin(F1, clamp(p - e * v, 0.5, size - 0.5));
            }
            else if (i == 6) { if (!hasLay) continue; v = lay.zw; }
            else if (i == 7) { if (!hasLay) continue; v = lay.xy; }
            else if (i < 10) v = flowNear(F0, p + 3 * D[i - 8]);
            bool dup = false;
            [unroll] for (j = 0; j < 3; j++) if (!dup && distance(v, done[j]) < (i == 10 ? 0.1 : 0.75)) { acc += sum[j]; dup = true; }
            if (dup) continue;
            float2 z = p - e * v, a = z - v;
            bool inZ = inside(z), inA = inside(a);
            float2 zc = clamp(z, 0.5, size - 0.5), ac = clamp(a, 0.5, size - 0.5);
            float2 df = float2(length(flowLin(F0, ac) - v), length(flowLin(F1, zc) + v));
            float vLen = length(v);
            float tol = 8 + 0.05 * vLen;
            float2 inB = float2(inA, inZ);
            float2 c = saturate(2 - df / tol) * inB;
            float2 seen = i < 10 ? 1 - float2(M.SampleLevel(S, ac / size, 0), M.SampleLevel(S, zc / size, 0)) : 1;
            c *= seen;
            float err = 0;
            if (c.x * c.y > 0) [unroll] for (j = 0; j < 5; j++)
                err += dot(abs(enc(T0.SampleLevel(S, clamp(a + D[j], 0.5, size - 0.5) / size, 0).rgb) - enc(T1.SampleLevel(S, clamp(z + D[j], 0.5, size - 0.5) / size, 0).rgb)), 1.0 / 15);
            float2 cGood = saturate(1.5 - df / (2.2 + 0.03 * vLen)) * inB * seen;
            float2 cBad  = saturate(1.5 - df / (6.5 + 0.08 * vLen)) * inB * seen;
            float onlyT0 = cGood.x * (1 - cBad.y);
            float bias = (i == 10) ? 0.012 : (dot(v, v) > 0.25 && c.x * c.y > 0.85 ? 0.0 : 0.004);
            float bestC = max(c.y, onlyT0 * 0.95);
            float k = 0.01 / (lerp(0.3 + 0.5 * (1 - bestC), err, c.x * c.y * (1 - onlyT0)) + bias + 0.01);
            k *= k;
            j = min(i, 2); done[j] = v; sum[j] = 0;
            if (k < 0.02 * acc.a) continue;
            if (i == 0 && uniformFlow) good = err < 0.012 && c.x * c.y > 0.99;
            bool useT0 = ((onlyT0 > 0.35 && (c.x * c.y <= 0 || err > 0.06)) || (c.y < 0.25 && c.x > c.y + 0.3)) && inA;
            float3 col = useT0 ? sharp(T0, ac) : sharp(T1, zc);
            acc += sum[j] = float4(col, 1) * k;
        }
        float3 res = acc.a > 1e-6 ? acc.rgb / acc.a : curC;
        OutC[id.xy] = float4(dec(hud > 0 ? lerp(res, curC, hud) : res), 1);
        return;
    }
    if (t >= 1) { OutC[id.xy] = float4(T1[id.xy].rgb, 1); return; }
    float2 cutSig = F0[uint2(0, 0)];
    if (cutSig.x >= CUT * 0.99) { OutC[id.xy] = float4((cutSig.y > 0.5 || t >= 0.5) ? T1[id.xy].rgb : T0[id.xy].rgb, 1); return; }

    static const float2 D[5] = { {-1.5,-1.5}, {1.5,-1.5}, {-1.5,1.5}, {1.5,1.5}, {0,0} };
    float hud = M[id.xy]; float3 fijo = hud > 0 ? lerp(enc(T0[id.xy].rgb), enc(T1[id.xy].rgb), t) : 0;
    if (hud > 0.99) { OutC[id.xy] = float4(dec(fijo), 1); return; }
    bool good = false; float4 acc = 0, sum[3]; float2 done[3]; uint i, j; // lo ya calculado: los 2 primeros y el último distinto
    [unroll] for (i = 0; i < 3; i++) { done[i] = 1e9; sum[i] = 0; }
    float4 lay = L[uint2(p * cells()) / 2] * (size / lumaSize).xyxy;
    if (any(lay != 0)) {
        float2 bg = lay.xy, v = lay.zw, a = p - t * v, z = p + (1 - t) * v; float3 e = 0;
        [unroll] for (j = 0; j < 5; j++) {
            float3 A = enc(T0.SampleLevel(S, (a + D[j]) / size, 0).rgb), Z = enc(T1.SampleLevel(S, (z + D[j]) / size, 0).rgb);
            e += float3(dot(abs(A - Z), 1.0 / 15), dot(abs(A - enc(T1.SampleLevel(S, (a + bg + D[j]) / size, 0).rgb)), 1.0 / 15), dot(abs(Z - enc(T0.SampleLevel(S, (z - bg + D[j]) / size, 0).rgb)), 1.0 / 15));
        }
        if (e.x < 1 && min(e.y, e.z) - 2 * e.x > 0.015) { OutC[id.xy] = float4(dec(lerp(lerp(sharp(T0, a), sharp(T1, z), t), fijo, hud)), 1); return; }
        // Si no, es fondo; y si los dos cuadros no coinciden, uno lo tiene tapado: vale el que se parece a su alrededor
        a = p - t * bg; z = p + (1 - t) * bg;
        if (all(a > 0 && a < size && z > 0 && z < size)) {
            float3 A = enc(T0.SampleLevel(S, a / size, 0).rgb), Z = enc(T1.SampleLevel(S, z / size, 0).rgb); float2 r = v - bg, d = 0;
            [unroll] for (j = 0; j < 6; j++) {
                float2 o = r * float(int(j) < 3 ? int(j) - 3 : int(j) - 2) / 4;
                d += float2(dot(abs(A - enc(T0.SampleLevel(S, (a + o) / size, 0).rgb)), 1.0 / 18), dot(abs(Z - enc(T1.SampleLevel(S, (z + o) / size, 0).rgb)), 1.0 / 18));
            }
            float m = dot(abs(A - Z), 1.0 / 3);
            if (m > 0.06) {
                float2 dfBg = float2(length(flowLin(F0, a) - bg), length(flowLin(F1, z) + bg));
                bool flowClear = min(dfBg.x, dfBg.y) < 2.0 && max(dfBg.x, dfBg.y) > max(8.0, 0.5 * length(r));
                if (flowClear && (dfBg.x < dfBg.y ? d.y - d.x : d.x - d.y) > 0.15 * m) {
                    OutC[id.xy] = float4(dec(lerp(dfBg.x < dfBg.y ? sharp(T0, a) : sharp(T1, z), fijo, hud)), 1); return;
                }
                if (abs(d.x - d.y) > 0.5 * m) { OutC[id.xy] = float4(dec(lerp(d.x < d.y ? sharp(T0, a) : sharp(T1, z), fijo, hud)), 1); return; }
            }
        }
    }
    // Cada píxel prueba 11 movimientos y los promedia según su coste; elegir solo uno mete ruido. Con FG_Performance, solo 3.
    // Lejos de los bordes casi todos son el mismo: se calcula una vez y cuenta las veces que salga.
    float4 kc = hud < 0.02 ? K.SampleLevel(S, p / size, 0) : float4(0, 0, 0, 1);
    bool useConf = kc.w <= 0.85 && (max(kc.x, kc.y) > 0.25 || kc.z > 0.25);
    [loop] for (i = 0; i < 11; i++) {
        if (good) break; // el primero encaja en color y en los dos flujos: probar más cuesta el doble y no se ve
        if (opt && i > 1 && i < 10) continue;
        float2 v = 0; // el último: quieto (HUD)
        if (i == 0) v = flowLin(F0, p - t * flowLin(F0, p));
        else if (i == 1) v = -flowLin(F1, p - (1 - t) * flowLin(F1, p));
        else if (i < 6) v = flowNear(F0, p + 2 * D[i - 2]);
        else if (i < 10) v = -flowNear(F1, p + 2 * D[i - 6]);
        bool dup = false;
        [unroll] for (j = 0; j < 3; j++) if (!dup && distance(v, done[j]) < (i == 10 ? 0.1 : 0.75)) { acc += sum[j]; dup = true; }
        if (dup) continue;
        float2 a = p - t * v, z = p + (1 - t) * v;
        // ¿el flujo de cada cuadro confirma este vector? Si solo uno lo hace, el punto está tapado en el otro
        float2 df = float2(length(flowLin(F0, a) - v), length(flowLin(F1, z) + v));
        float vLen = length(v);
        float tol = 8 + 0.05 * vLen; // holgada: ser estricto aquí estropea destellos y cosas pequeñas
        float2 inB = float2(inside(a), inside(z));
        float2 c = saturate(2 - df / tol) * inB;
        float2 seen = i < 10 ? 1 - float2(M.SampleLevel(S, a / size, 0), M.SampleLevel(S, z / size, 0)) : 1;
        c *= seen; // el HUD tapa el fondo y no viaja con él
        float3 cA = 0, cZ = 0;
        if (i == 0) { // zona fácil: los dos flujos y el color coinciden, no hace falta mirar alrededor
            cA = sharp(T0, a); cZ = sharp(T1, z);
            if (c.x * c.y > 0.99 && far(cA, cZ) < 0.012) { acc = float4(lerp(cA, cZ, t), 1); break; }
        }
        float e = 0, eStruct = 0, blendT = t;
        if (c.x * c.y > 0) {
            float3 dm = 0, d2 = 0, mA = 0, a2 = 0;
            [unroll] for (j = 0; j < 5; j++) {
                float3 A = enc(T0.SampleLevel(S, (a + D[j]) / size, 0).rgb);
                float3 d = A - enc(T1.SampleLevel(S, (z + D[j]) / size, 0).rgb);
                float diff = dot(abs(d), 1.0 / 15);
                // Conf tiene prioridad. D[4] es el centro y e aún solo suma las cuatro
                // esquinas. Un destello aislado acorta su estela sin desplazar el punto medio.
                if (j == 4 && !useConf && hud == 0 && i < 10 && c.x * c.y > 0.99) {
                    float spark = smoothstep(0.12, 0.36, 5 * diff) * (1 - smoothstep(0.01, 0.04, 1.25 * e));
                    blendT = lerp(t, smoothstep(0.0, 1.0, t), spark);
                }
                e += diff;
                dm += d * 0.2; d2 += d * d * 0.2;
                mA += A * 0.2; a2 += A * A * 0.2;
            }
            // Varianza estructural sin arrays (0 presión VGPR): descuenta fundido aditivo (dm) y parte multiplicativa (ratio * stdA).
            float stdD = sqrt(max(0.0, dot(d2 - dm * dm, 1.0 / 3)));
            float stdA = sqrt(max(0.0, dot(a2 - mA * mA, 1.0 / 3)));
            float relShift = min(0.5, abs(dot(dm, 1.0 / 3)) / (dot(mA, 1.0 / 3) + 0.05));
            eStruct = max(0.0, stdD - relShift * stdA);
        }
        // En fundidos/cambios de exposición con flujo bidireccional firme, evaluar el ajuste estructural sin penalizar el cambio global de brillo.
        float fadeTrust = smoothstep(0.55, 0.85, c.x * c.y) * smoothstep(0.05, 0.015, eStruct);
        float eRank = lerp(e, eStruct + 0.02 * e, fadeTrust);
        // peso con cola larga: si nada encaja, se promedian todos en vez de elegir uno por píxel y dejar motas
        float occPen = 0, eForK = eRank;
        if (useConf) {
            if (max(kc.x, kc.y) > 0.35 && kc.z < 0.4 && c.x * c.y < 0.15 && i == 10 && min(seen.x, seen.y) > 0.95) {
                float visDf = kc.x > kc.y ? df.x : df.y;
                occPen = 0.08 * smoothstep(0.35, 0.75, max(kc.x, kc.y)) * saturate((visDf - 1.0) / 5.0);
            }
            if (kc.w < 0.60 && kc.z > 0.25 && i < 2 && c.x * c.y > 0.75 && max(kc.x, kc.y) > 0.25 && min(seen.x, seen.y) > 0.95) {
                float ephBg = smoothstep(0.25, 0.65, kc.z) * (1.0 - smoothstep(0.20, 0.60, kc.w));
                eForK = lerp(eRank, min(eRank, 0.025), ephBg);
            }
        }
        float k = 0.01 / (lerp(0.3 + 0.5 * (1 - max(c.x, c.y)), eForK, c.x * c.y) + (i < 10 ? 0.002 : 0) + occPen + 0.01);
        k *= k;
        if (useConf && min(seen.x, seen.y) > 0.95) {
            if (max(kc.x, kc.y) > 0.35 && kc.z < 0.4 && max(c.x, c.y) < 0.25)
                k *= lerp(1.0, 0.15, smoothstep(0.35, 0.75, max(kc.x, kc.y)));
            if (kc.w < 0.60 && kc.z > 0.25 && i >= 2) {
                float ephW = smoothstep(0.25, 0.65, kc.z) * (1.0 - smoothstep(0.20, 0.60, kc.w));
                if (i < 10) k *= lerp(1.0, 0.15, ephW * smoothstep(0.04, 0.14, eRank));
                else if (max(kc.x, kc.y) < 0.25) k *= lerp(1.0, 1.4, ephW * (1.0 - smoothstep(0.08, 0.22, eRank)));
            }
        }
        j = min(i, 2); done[j] = v; sum[j] = 0;
        if (k < 0.02 * acc.a) continue; // no se notaría
        float2 wBase = c + 0.1;
        // En desoclusiones claras (un cuadro confirma v con precisión y el otro está tapado con salto de flujo y color fuerte), evita mezclar el lado ocluido.
        if (eRank > 0.14 && inB.x * inB.y > 0) {
            float2 cGood = saturate(1.5 - df / (1.8 + 0.03 * vLen)) * seen;
            float2 cBad  = saturate(1.5 - df / (7.5 + 0.08 * vLen)) * seen;
            float disocc = max(cGood.x * (1 - cBad.y), cGood.y * (1 - cBad.x));
            wBase = lerp(wBase, cGood + 0.005, disocc * saturate((eRank - 0.14) / 0.12));
        }
        if (useConf && max(kc.x, kc.y) > 0.25) {
            if (kc.z < 0.4) {
                float occStr = smoothstep(0.35, 0.75, max(kc.x, kc.y));
                if (kc.x > kc.y && c.x > c.y + 0.35 && (c.x * c.y < 0.15 || eRank > 0.04))
                    wBase.y = lerp(wBase.y, 0.002, occStr * (c.x * c.y < 0.15 ? 1.0 : smoothstep(0.04, 0.14, eRank)));
                else if (kc.y > kc.x && c.y > c.x + 0.35 && (c.x * c.y < 0.15 || eRank > 0.04))
                    wBase.x = lerp(wBase.x, 0.002, occStr * (c.x * c.y < 0.15 ? 1.0 : smoothstep(0.04, 0.14, eRank)));
            } else if (eRank > 0.025 && c.x * c.y > 0.5 && min(seen.x, seen.y) > 0.95) {
                // Partícula efímera en un solo cuadro: favorecer el lado limpio confirmado por desacuerdo fotométrico real en este píxel.
                float ephSide = smoothstep(0.25, 0.60, max(kc.x, kc.y)) * smoothstep(0.025, 0.09, eRank);
                if (kc.x > kc.y) wBase.y = lerp(wBase.y, 0.005, ephSide);
                else wBase.x = lerp(wBase.x, 0.005, ephSide);
            }
        }
        // Si un flujo contradice por completo al otro, eRank no se calculó.
        // Sin señal de Conf, reducir solo el aporte del lado oculto.
        if (!useConf && i < 10 && hud == 0 && min(seen.x, seen.y) > 0.99 && inB.x * inB.y > 0 &&
            min(df.x, df.y) < 1.5 && max(df.x, df.y) > 2 * tol) {
            if (df.x > df.y) wBase.x = 0.005;
            else wBase.y = 0.005;
        }
        float2 w = float2(1 - blendT, blendT) * wBase * (seen + 1e-3);
#ifdef VULKAN
        // Detalles finos que solo se ven en un cuadro: favorecer el lado
        // confirmado por el flujo, sin endurecer las superficies en movimiento.
        if (eRank > 0.035 && abs(c.x - c.y) > 0.25) {
            float trust = smoothstep(0.035, 0.15, eRank) * saturate(abs(c.x - c.y));
            w *= lerp(float2(1, 1), max(c, 0.08), trust);
        }
#endif
        if (i < 2) good = eRank < 0.012 && c.x * c.y > 0.99;
        acc += sum[j] = float4((w.x * (i ? sharp(T0, a) : cA) + w.y * (i ? sharp(T1, z) : cZ)) / (w.x + w.y), 1) * k;
    }
    OutC[id.xy] = float4(dec(hud > 0 ? lerp(acc.rgb / acc.a, fijo, hud) : acc.rgb / acc.a), 1);
}

// Helper compartido para Render2: equivalente a la rama de interpolación (sub en (0, 1)) de Render.
float3 renderSub(float sub, float2 p, float hud, float3 c0, float3 c1, float4 lay, float4 kc, bool useConf, float2 f0p) {
    static const float2 D[5] = { {-1.5,-1.5}, {1.5,-1.5}, {-1.5,1.5}, {1.5,1.5}, {0,0} };
    float3 fijo = hud > 0 ? lerp(c0, c1, sub) : 0;
    bool good = false; float4 acc = 0, sum[3]; float2 done[3]; uint i, j;
    [unroll] for (i = 0; i < 3; i++) { done[i] = 1e9; sum[i] = 0; }
    if (any(lay != 0)) {
        float2 bg = lay.xy, v = lay.zw, a = p - sub * v, z = p + (1 - sub) * v; float3 e = 0;
        [unroll] for (j = 0; j < 5; j++) {
            float3 A = enc(T0.SampleLevel(S, (a + D[j]) / size, 0).rgb), Z = enc(T1.SampleLevel(S, (z + D[j]) / size, 0).rgb);
            e += float3(dot(abs(A - Z), 1.0 / 15), dot(abs(A - enc(T1.SampleLevel(S, (a + bg + D[j]) / size, 0).rgb)), 1.0 / 15), dot(abs(Z - enc(T0.SampleLevel(S, (z - bg + D[j]) / size, 0).rgb)), 1.0 / 15));
        }
        if (e.x < 1 && min(e.y, e.z) - 2 * e.x > 0.015) return dec(lerp(lerp(sharp(T0, a), sharp(T1, z), sub), fijo, hud));
        a = p - sub * bg; z = p + (1 - sub) * bg;
        if (all(a > 0 && a < size && z > 0 && z < size)) {
            float3 A = enc(T0.SampleLevel(S, a / size, 0).rgb), Z = enc(T1.SampleLevel(S, z / size, 0).rgb); float2 r = v - bg, d = 0;
            [unroll] for (j = 0; j < 6; j++) {
                float2 o = r * float(int(j) < 3 ? int(j) - 3 : int(j) - 2) / 4;
                d += float2(dot(abs(A - enc(T0.SampleLevel(S, (a + o) / size, 0).rgb)), 1.0 / 18), dot(abs(Z - enc(T1.SampleLevel(S, (z + o) / size, 0).rgb)), 1.0 / 18));
            }
            float m = dot(abs(A - Z), 1.0 / 3);
            if (m > 0.06) {
                float2 dfBg = float2(length(flowLin(F0, a) - bg), length(flowLin(F1, z) + bg));
                bool flowClear = min(dfBg.x, dfBg.y) < 2.0 && max(dfBg.x, dfBg.y) > max(8.0, 0.5 * length(r));
                if (flowClear && (dfBg.x < dfBg.y ? d.y - d.x : d.x - d.y) > 0.15 * m)
                    return dec(lerp(dfBg.x < dfBg.y ? sharp(T0, a) : sharp(T1, z), fijo, hud));
                if (abs(d.x - d.y) > 0.5 * m) return dec(lerp(d.x < d.y ? sharp(T0, a) : sharp(T1, z), fijo, hud));
            }
        }
    }
    [loop] for (i = 0; i < 11; i++) {
        if (good) break;
        if (opt && i > 1 && i < 10) continue;
        float2 v = 0;
        if (i == 0) v = flowLin(F0, p - sub * f0p);
        else if (i == 1) v = -flowLin(F1, p - (1 - sub) * flowLin(F1, p));
        else if (i < 6) v = flowNear(F0, p + 2 * D[i - 2]);
        else if (i < 10) v = -flowNear(F1, p + 2 * D[i - 6]);
        bool dup = false;
        [unroll] for (j = 0; j < 3; j++) if (!dup && distance(v, done[j]) < (i == 10 ? 0.1 : 0.75)) { acc += sum[j]; dup = true; }
        if (dup) continue;
        float2 a = p - sub * v, z = p + (1 - sub) * v;
        float2 df = float2(length(flowLin(F0, a) - v), length(flowLin(F1, z) + v));
        float vLen = length(v);
        float tol = 8 + 0.05 * vLen;
        float2 inB = float2(inside(a), inside(z));
        float2 c = saturate(2 - df / tol) * inB;
        float2 seen = i < 10 ? 1 - float2(M.SampleLevel(S, a / size, 0), M.SampleLevel(S, z / size, 0)) : 1;
        c *= seen;
        float3 cA = 0, cZ = 0;
        if (i == 0) {
            cA = sharp(T0, a); cZ = sharp(T1, z);
            if (c.x * c.y > 0.99 && far(cA, cZ) < 0.012) { acc = float4(lerp(cA, cZ, sub), 1); break; }
        }
        float e = 0, eStruct = 0, blendT = sub;
        if (c.x * c.y > 0) {
            float3 dm = 0, d2 = 0, mA = 0, a2 = 0;
            [unroll] for (j = 0; j < 5; j++) {
                float3 A = enc(T0.SampleLevel(S, (a + D[j]) / size, 0).rgb);
                float3 d = A - enc(T1.SampleLevel(S, (z + D[j]) / size, 0).rgb);
                float diff = dot(abs(d), 1.0 / 15);
                if (j == 4 && !useConf && hud == 0 && i < 10 && c.x * c.y > 0.99) {
                    float spark = smoothstep(0.12, 0.36, 5 * diff) * (1 - smoothstep(0.01, 0.04, 1.25 * e));
                    blendT = lerp(sub, smoothstep(0.0, 1.0, sub), spark);
                }
                e += diff;
                dm += d * 0.2; d2 += d * d * 0.2;
                mA += A * 0.2; a2 += A * A * 0.2;
            }
            float stdD = sqrt(max(0.0, dot(d2 - dm * dm, 1.0 / 3)));
            float stdA = sqrt(max(0.0, dot(a2 - mA * mA, 1.0 / 3)));
            float relShift = min(0.5, abs(dot(dm, 1.0 / 3)) / (dot(mA, 1.0 / 3) + 0.05));
            eStruct = max(0.0, stdD - relShift * stdA);
        }
        float fadeTrust = smoothstep(0.55, 0.85, c.x * c.y) * smoothstep(0.05, 0.015, eStruct);
        float eRank = lerp(e, eStruct + 0.02 * e, fadeTrust);
        float occPen = 0, eForK = eRank;
        if (useConf) {
            if (max(kc.x, kc.y) > 0.35 && kc.z < 0.4 && c.x * c.y < 0.15 && i == 10 && min(seen.x, seen.y) > 0.95) {
                float visDf = kc.x > kc.y ? df.x : df.y;
                occPen = 0.08 * smoothstep(0.35, 0.75, max(kc.x, kc.y)) * saturate((visDf - 1.0) / 5.0);
            }
            if (kc.w < 0.60 && kc.z > 0.25 && i < 2 && c.x * c.y > 0.75 && max(kc.x, kc.y) > 0.25 && min(seen.x, seen.y) > 0.95) {
                float ephBg = smoothstep(0.25, 0.65, kc.z) * (1.0 - smoothstep(0.20, 0.60, kc.w));
                eForK = lerp(eRank, min(eRank, 0.025), ephBg);
            }
        }
        float k = 0.01 / (lerp(0.3 + 0.5 * (1 - max(c.x, c.y)), eForK, c.x * c.y) + (i < 10 ? 0.002 : 0) + occPen + 0.01);
        k *= k;
        if (useConf && min(seen.x, seen.y) > 0.95) {
            if (max(kc.x, kc.y) > 0.35 && kc.z < 0.4 && max(c.x, c.y) < 0.25)
                k *= lerp(1.0, 0.15, smoothstep(0.35, 0.75, max(kc.x, kc.y)));
            if (kc.w < 0.60 && kc.z > 0.25 && i >= 2) {
                float ephW = smoothstep(0.25, 0.65, kc.z) * (1.0 - smoothstep(0.20, 0.60, kc.w));
                if (i < 10) k *= lerp(1.0, 0.15, ephW * smoothstep(0.04, 0.14, eRank));
                else if (max(kc.x, kc.y) < 0.25) k *= lerp(1.0, 1.4, ephW * (1.0 - smoothstep(0.08, 0.22, eRank)));
            }
        }
        j = min(i, 2); done[j] = v; sum[j] = 0;
        if (k < 0.02 * acc.a) continue;
        float2 wBase = c + 0.1;
        if (eRank > 0.14 && inB.x * inB.y > 0) {
            float2 cGood = saturate(1.5 - df / (1.8 + 0.03 * vLen)) * seen;
            float2 cBad  = saturate(1.5 - df / (7.5 + 0.08 * vLen)) * seen;
            float disocc = max(cGood.x * (1 - cBad.y), cGood.y * (1 - cBad.x));
            wBase = lerp(wBase, cGood + 0.005, disocc * saturate((eRank - 0.14) / 0.12));
        }
        if (useConf && max(kc.x, kc.y) > 0.25) {
            if (kc.z < 0.4) {
                float occStr = smoothstep(0.35, 0.75, max(kc.x, kc.y));
                if (kc.x > kc.y && c.x > c.y + 0.35 && (c.x * c.y < 0.15 || eRank > 0.04))
                    wBase.y = lerp(wBase.y, 0.002, occStr * (c.x * c.y < 0.15 ? 1.0 : smoothstep(0.04, 0.14, eRank)));
                else if (kc.y > kc.x && c.y > c.x + 0.35 && (c.x * c.y < 0.15 || eRank > 0.04))
                    wBase.x = lerp(wBase.x, 0.002, occStr * (c.x * c.y < 0.15 ? 1.0 : smoothstep(0.04, 0.14, eRank)));
            } else if (eRank > 0.025 && c.x * c.y > 0.5 && min(seen.x, seen.y) > 0.95) {
                float ephSide = smoothstep(0.25, 0.60, max(kc.x, kc.y)) * smoothstep(0.025, 0.09, eRank);
                if (kc.x > kc.y) wBase.y = lerp(wBase.y, 0.005, ephSide);
                else wBase.x = lerp(wBase.x, 0.005, ephSide);
            }
        }
        if (!useConf && i < 10 && hud == 0 && min(seen.x, seen.y) > 0.99 && inB.x * inB.y > 0 &&
            min(df.x, df.y) < 1.5 && max(df.x, df.y) > 2 * tol) {
            if (df.x > df.y) wBase.x = 0.005;
            else wBase.y = 0.005;
        }
        float2 w = float2(1 - blendT, blendT) * wBase * (seen + 1e-3);
#ifdef VULKAN
        if (eRank > 0.035 && abs(c.x - c.y) > 0.25) {
            float trust = smoothstep(0.035, 0.15, eRank) * saturate(abs(c.x - c.y));
            w *= lerp(float2(1, 1), max(c, 0.08), trust);
        }
#endif
        if (i < 2) good = eRank < 0.012 && c.x * c.y > 0.99;
        acc += sum[j] = float4((w.x * (i ? sharp(T0, a) : cA) + w.y * (i ? sharp(T1, z) : cZ)) / (w.x + w.y), 1) * k;
    }
    return dec(hud > 0 ? lerp(acc.rgb / acc.a, fijo, hud) : acc.rgb / acc.a);
}

// Dos sub-cuadros interpolados en una sola pasada: t0 = t (OutC), t1 = scale (OutC2), ambos en (0, 1).
[numthreads(8, 8, 1)] void Render2(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= uint2(size))) return;
    float t0 = t, t1 = scale;
    float2 cutSig = F0[uint2(0, 0)];
    if (cutSig.x >= CUT * 0.99) {
        bool p0 = cutSig.y > 0.5 || t0 >= 0.5, p1 = cutSig.y > 0.5 || t1 >= 0.5;
        float3 r0 = (!p0 || !p1) ? T0[id.xy].rgb : 0;
        float3 r1 = ( p0 ||  p1) ? T1[id.xy].rgb : 0;
        OutC[id.xy]  = float4(p0 ? r1 : r0, 1);
        OutC2[id.xy] = float4(p1 ? r1 : r0, 1);
        return;
    }
    float hud = M[id.xy];
    float3 c0 = hud > 0 ? enc(T0[id.xy].rgb) : 0;
    float3 c1 = hud > 0 ? enc(T1[id.xy].rgb) : 0;
    if (hud > 0.99) {
        OutC[id.xy]  = float4(dec(lerp(c0, c1, t0)), 1);
        OutC2[id.xy] = float4(dec(lerp(c0, c1, t1)), 1);
        return;
    }
    float2 p = id.xy + 0.5;
    float4 lay = L[uint2(p * cells()) / 2] * (size / lumaSize).xyxy;
    float4 kc = hud < 0.02 ? K.SampleLevel(S, p / size, 0) : float4(0, 0, 0, 1);
    bool useConf = kc.w <= 0.85 && (max(kc.x, kc.y) > 0.25 || kc.z > 0.25);
    float2 f0p = flowLin(F0, p);
    OutC[id.xy]  = float4(renderSub(t0, p, hud, c0, c1, lay, kc, useConf, f0p), 1);
    OutC2[id.xy] = float4(renderSub(t1, p, hud, c0, c1, lay, kc, useConf, f0p), 1);
}
