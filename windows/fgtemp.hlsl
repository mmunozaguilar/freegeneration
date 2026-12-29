// MIT License - FGTemp HLSL cs_5_0 Equivalent (100% parity with GLSL v6 shaders)
// Entry points: SpatialBase, TemporalAccum, RcasMit.
// Flow sign convention (verified against freegeneration/fg.hlsl):
//   F0 (flowFwd): prev -> cur  in lumaSize pixels
//   F1 (flowBwd): cur  -> prev in lumaSize pixels (pPrev = pCur + F1 * outSize / lumaSize)
//   Cut sentinel at F0[0,0]: x >= 59400 && y < 0.5 => scene cut; y >= 0.5 => static auto-pause.

#ifdef VULKAN
[[vk::push_constant]] cbuffer FGTempCB {
#else
cbuffer FGTempCB : register(b0) {
#endif
    float2 inSize;
    float2 outSize;
    float2 lumaSize;
    float2 flowUvScale;
    uint   flags;    // TemporalAccum: bit0=reset/cut, bit1=hasFlow, bit2=hasHud
    float  param0;   // TemporalAccum: alphaMin; RcasMit: sharp
    float  param1;   // TemporalAccum: alphaMax
    float  pad0;
};

Texture2D<float4> T0 : register(t0); // SpatialBase: srcLow; Temporal: srcLow; Rcas: in
Texture2D<float4> T1 : register(t1); // Temporal: spatialHi
Texture2D<float4> T2 : register(t2); // Temporal: histPrev
Texture2D<float2> F0 : register(t3); // Temporal: flowFwd (prev->cur)
Texture2D<float2> F1 : register(t4); // Temporal: flowBwd (cur->prev)
Texture2D<float>  M  : register(t5); // Temporal: hudMask
SamplerState S : register(s0);       // Linear, ClampToEdge
#if !defined(VULKAN) && defined(FG_HDR_MODE) && FG_HDR_MODE == 2
RWTexture2D<float4> OutC : register(u0);
#else
RWTexture2D<unorm float4> OutC : register(u0);
#endif

#ifdef VULKAN
[[vk::constant_id(0)]] const uint HDR = 0;
#elif defined(FG_HDR_MODE)
static const uint HDR = FG_HDR_MODE;
#else
static const uint HDR = 0;
#endif

static const float PQ_SCALE = 1.72;
static const float CUT_THRESHOLD = 59400.0;

float3 enc(float3 c) {
    if (HDR == 1) return c * PQ_SCALE;
    if (HDR == 2) return asfloat(asuint(sqrt(min(abs(c), 125.0) * (80.0 / 203.0))) | (asuint(c) & 0x80000000u));
    return c;
}

float3 dec(float3 c) {
    if (HDR == 1) return c / PQ_SCALE;
    if (HDR == 2) return c * abs(c) * (203.0 / 80.0);
    return saturate(c);
}

float luma(float3 c) {
    return dot(c, HDR == 1 ? float3(0.2627, 0.6780, 0.0593) : float3(0.299, 0.587, 0.114));
}

float3 rgbToYCoCg(float3 c) {
    float co = c.r - c.b;
    float tmp = c.b + 0.5 * co;
    float cg = c.g - tmp;
    float y = tmp + 0.5 * cg;
    return float3(y, co, cg);
}

float3 yCoCgToRgb(float3 ycc) {
    float tmp = ycc.x - 0.5 * ycc.z;
    float g = ycc.z + tmp;
    float b = tmp - 0.5 * ycc.y;
    float r = b + ycc.y;
    return float3(r, g, b);
}

float cubic1D(float x, float a) {
    float ax = abs(x);
    if (ax >= 2.0) return 0.0;
    if (ax < 1.0) return ((a + 2.0) * ax - (a + 3.0)) * ax * ax + 1.0;
    float t = 2.0 - ax;
    return a * (ax - 1.0) * t * t;
}

float3 fetchT0(int2 p, int2 lim) {
    return enc(T0[clamp(p, int2(0, 0), lim)].rgb);
}

[numthreads(8, 8, 1)]
void SpatialBase(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= uint2(outSize))) return;
    int2 inLim = int2(inSize) - 1;
    float2 p = (float2(id.xy) + 0.5) * (inSize / outSize) - 0.5;
    int2 p0 = int2(floor(p));
    float2 f = p - float2(p0);

    float3 t[16];
    float yv[16];
    [unroll] for (int j = 0; j < 4; j++) {
        [unroll] for (int i = 0; i < 4; i++) {
            int idx = j * 4 + i;
            t[idx] = fetchT0(p0 + int2(i - 1, j - 1), inLim);
            yv[idx] = luma(t[idx]);
        }
    }

    float2 g00 = float2((yv[6]  - yv[4])  * 0.5, (yv[9]  - yv[1])  * 0.5);
    float2 g10 = float2((yv[7]  - yv[5])  * 0.5, (yv[10] - yv[2])  * 0.5);
    float2 g01 = float2((yv[10] - yv[8])  * 0.5, (yv[13] - yv[5])  * 0.5);
    float2 g11 = float2((yv[11] - yv[9])  * 0.5, (yv[14] - yv[6])  * 0.5);

    float w00 = (1.0 - f.x) * (1.0 - f.y);
    float w10 = f.x * (1.0 - f.y);
    float w01 = (1.0 - f.x) * f.y;
    float w11 = f.x * f.y;

    float jxx = w00 * g00.x * g00.x + w10 * g10.x * g10.x + w01 * g01.x * g01.x + w11 * g11.x * g11.x;
    float jyy = w00 * g00.y * g00.y + w10 * g10.y * g10.y + w01 * g01.y * g01.y + w11 * g11.y * g11.y;
    float jxy = w00 * g00.x * g00.y + w10 * g10.x * g10.y + w01 * g01.x * g01.y + w11 * g11.x * g11.y;

    float trace = jxx + jyy;
    float diff = jxx - jyy;
    float disc = sqrt(diff * diff + 4.0 * jxy * jxy);
    float coherence = disc / (trace + 1e-6);
    float diagRatio = abs(2.0 * jxy) / (disc + 1e-6);
    float dirBlend = smoothstep(0.50, 0.90, coherence)
                   * smoothstep(0.30, 0.78, diagRatio)
                   * smoothstep(0.025, 0.12, sqrt(trace));

    float3 res;
    if (dirBlend <= 0.05) {
        static const float aIso = -0.60;
        float wx0 = cubic1D(-1.0 - f.x, aIso);
        float wx1 = cubic1D( 0.0 - f.x, aIso);
        float wx2 = cubic1D( 1.0 - f.x, aIso);
        float wx3 = cubic1D( 2.0 - f.x, aIso);
        res  = (t[ 0] * wx0 + t[ 1] * wx1 + t[ 2] * wx2 + t[ 3] * wx3) * cubic1D(-1.0 - f.y, aIso);
        res += (t[ 4] * wx0 + t[ 5] * wx1 + t[ 6] * wx2 + t[ 7] * wx3) * cubic1D( 0.0 - f.y, aIso);
        res += (t[ 8] * wx0 + t[ 9] * wx1 + t[10] * wx2 + t[11] * wx3) * cubic1D( 1.0 - f.y, aIso);
        res += (t[12] * wx0 + t[13] * wx1 + t[14] * wx2 + t[15] * wx3) * cubic1D( 2.0 - f.y, aIso);
    } else {
        float2 raw = (diff >= 0.0) ? float2(diff + disc, 2.0 * jxy) : float2(2.0 * jxy, disc - diff);
        float2 normal = raw * rsqrt(max(dot(raw, raw), 1e-12));
        float2 tangent = float2(-normal.y, normal.x);
        float invStretch = 1.0 / lerp(1.0, 1.35, dirBlend);
        float invNarrow  = 1.0 / lerp(1.0, 0.80, dirBlend);

        float3 acc = 0.0;
        float wSum = 0.0;
        [unroll] for (int j = 0; j < 4; j++) {
            float dy = float(j - 1) - f.y;
            [unroll] for (int i = 0; i < 4; i++) {
                float2 d = float2(float(i - 1) - f.x, dy);
                float u = dot(d, tangent) * invStretch;
                float v = dot(d, normal)  * invNarrow;
                float w = cubic1D(u, -0.52) * cubic1D(v, -0.60);
                acc += t[j * 4 + i] * w;
                wSum += w;
            }
        }
        res = (abs(wSum) > 1e-5) ? (acc / wSum) : (t[5] * w00 + t[6] * w10 + t[9] * w01 + t[10] * w11);
    }

    float3 cMin = min(min(t[5], t[6]), min(t[9], t[10]));
    float3 cMax = max(max(t[5], t[6]), max(t[9], t[10]));
    float3 margin = (cMax - cMin) * 0.14;
    res = clamp(res, cMin - margin, cMax + margin);
    OutC[id.xy] = float4(dec(res), 1.0);
}

float3 sampleCatmullRom5(Texture2D<float4> tex, float2 p, float2 texSize) {
    float2 tc = floor(p - 0.5) + 0.5;
    float2 f = p - tc;
    float2 f2 = f * f;

    float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    float2 w1 = 1.0 + f2 * (1.5 * f - 2.5);
    float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    float2 w3 = f2 * (0.5 * f - 0.5);

    float2 w12 = w1 + w2;
    float2 invSize = 1.0 / texSize;
    float2 m = (tc + w2 / max(w12, 1e-5)) * invSize;
    float2 a = (tc - 1.0) * invSize;
    float2 b = (tc + 2.0) * invSize;

    float3 mid = tex.SampleLevel(S, m, 0).rgb;
    float wx12y12 = w12.x * w12.y;
    float wx12y0  = w12.x * w0.y;
    float wx0y12  = w0.x  * w12.y;
    float wx3y12  = w3.x  * w12.y;
    float wx12y3  = w12.x * w3.y;

    float3 sum = mid * wx12y12
               + tex.SampleLevel(S, float2(m.x, a.y), 0).rgb * wx12y0
               + tex.SampleLevel(S, float2(a.x, m.y), 0).rgb * wx0y12
               + tex.SampleLevel(S, float2(b.x, m.y), 0).rgb * wx3y12
               + tex.SampleLevel(S, float2(m.x, b.y), 0).rgb * wx12y3;
    float wTot = wx12y12 + wx12y0 + wx0y12 + wx3y12 + wx12y3;
    float3 res = sum / max(wTot, 1e-5);
    return enc(max(res, HDR == 2 ? min(mid, 0.0) : 0.0));
}

float3 clipAABB(float3 boxMin, float3 boxMax, float3 target) {
    float3 center = 0.5 * (boxMax + boxMin);
    float3 extents = 0.5 * (boxMax - boxMin) + 1e-4;
    float3 d = target - center;
    float3 rel = abs(d / extents);
    float maxComp = max(rel.x, max(rel.y, rel.z));
    return maxComp > 1.0 ? (center + d / maxComp) : target;
}

[numthreads(8, 8, 1)]
void TemporalAccum(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= uint2(outSize))) return;

    float3 curSpatial = enc(T1[id.xy].rgb);
    bool resetCut = (flags & 1u) != 0u;
    bool hasFlow  = (flags & 2u) != 0u;
    bool hasHud   = (flags & 4u) != 0u;

    if (resetCut || !hasFlow) {
        OutC[id.xy] = float4(dec(curSpatial), 1.0);
        return;
    }

    float2 cutSig = F0[uint2(0, 0)];
    bool isSceneCut = (cutSig.x >= CUT_THRESHOLD && cutSig.y < 0.5);
    bool isStaticPause = (cutSig.x >= CUT_THRESHOLD && cutSig.y >= 0.5);
    if (isSceneCut) {
        OutC[id.xy] = float4(dec(curSpatial), 1.0);
        return;
    }

    float2 pOut = float2(id.xy) + 0.5;
    float2 invOut = 1.0 / outSize;
    float2 uvOut = pOut * invOut;

    float hud = 0.0;
    if (hasHud) {
        float2 hudTexel = 0.75 / inSize;
        hud = M.SampleLevel(S, uvOut, 0);
        hud = max(hud, M.SampleLevel(S, uvOut + float2( hudTexel.x, 0), 0));
        hud = max(hud, M.SampleLevel(S, uvOut + float2(-hudTexel.x, 0), 0));
        hud = max(hud, M.SampleLevel(S, uvOut + float2(0,  hudTexel.y), 0));
        hud = max(hud, M.SampleLevel(S, uvOut + float2(0, -hudTexel.y), 0));
        if (hud > 0.25) {
            OutC[id.xy] = float4(dec(curSpatial), 1.0);
            return;
        }
    }

    float2 flowScaleOut = outSize / lumaSize;
    float2 flowTexSize;
    F1.GetDimensions(flowTexSize.x, flowTexSize.y);
    float2 uvFlowCur = uvOut * flowUvScale;
    float2 fBwdLuma = F1.SampleLevel(S, uvFlowCur, 0);
    float2 vBwdOut = fBwdLuma * flowScaleOut;

    float2 pPrev = pOut + vBwdOut;
    if (pPrev.x < 0.5 || pPrev.x > outSize.x - 0.5 || pPrev.y < 0.5 || pPrev.y > outSize.y - 0.5) {
        OutC[id.xy] = float4(dec(curSpatial), 1.0);
        return;
    }

    float2 cellStep = 1.0 / flowTexSize;
    float2 fbL = F1.SampleLevel(S, uvFlowCur + float2(-cellStep.x, 0), 0);
    float2 fbR = F1.SampleLevel(S, uvFlowCur + float2( cellStep.x, 0), 0);
    float2 fbU = F1.SampleLevel(S, uvFlowCur + float2(0, -cellStep.y), 0);
    float2 fbD = F1.SampleLevel(S, uvFlowCur + float2(0,  cellStep.y), 0);
    float flowGradOut = max(
        max(length((fbL - fBwdLuma) * flowScaleOut), length((fbR - fBwdLuma) * flowScaleOut)),
        max(length((fbU - fBwdLuma) * flowScaleOut), length((fbD - fBwdLuma) * flowScaleOut))
    );

    float2 uvFlowPrev = (pPrev * invOut) * flowUvScale;
    float2 fFwdLuma;
    if (isStaticPause && uvFlowPrev.x * flowTexSize.x < 1.5 && uvFlowPrev.y * flowTexSize.y < 1.5) {
        fFwdLuma = -fBwdLuma;
    } else {
        fFwdLuma = F0.SampleLevel(S, uvFlowPrev, 0);
    }

    float vLenOut = length(vBwdOut);
    float fbErrOut = length((fBwdLuma + fFwdLuma) * flowScaleOut);
    float fbTol = 0.85 + 0.045 * vLenOut;
    float fbConf = 1.0 - smoothstep(fbTol * 0.45, fbTol * 1.85, fbErrOut);

    float edgeTol = 1.5 + 0.08 * vLenOut;
    float edgeDiscont = smoothstep(edgeTol * 0.6, edgeTol * 2.0, flowGradOut);

    float3 histRGB = sampleCatmullRom5(T2, pPrev, outSize);

    int2 outMax = int2(outSize) - 1;
    int2 gid = int2(id.xy);
    float3 m1 = 0.0, m2 = 0.0, minHi = 1e9, maxHi = -1e9;
    [unroll] for (int dy = -1; dy <= 1; dy++) {
        [unroll] for (int dx = -1; dx <= 1; dx++) {
            float3 c = (dx == 0 && dy == 0) ? curSpatial : enc(T1[clamp(gid + int2(dx, dy), int2(0, 0), outMax)].rgb);
            float3 ycc = rgbToYCoCg(c);
            m1 += ycc;
            m2 += ycc * ycc;
            minHi = min(minHi, ycc);
            maxHi = max(maxHi, ycc);
        }
    }

    float3 lowYCC = rgbToYCoCg(enc(T0.SampleLevel(S, uvOut, 0).rgb));
    float3 curYCC = rgbToYCoCg(curSpatial);
    float3 mean = m1 * (1.0 / 9.0);
    float3 sigma = sqrt(max(m2 * (1.0 / 9.0) - mean * mean, 0.0));

    float trust = fbConf * (1.0 - 0.70 * edgeDiscont);
    float gamma = lerp(0.75, 1.25, trust);

    float3 varMin = mean - gamma * sigma;
    float3 varMax = mean + gamma * sigma;
    float3 boxMin = min(max(minHi, varMin), min(curYCC, lowYCC));
    float3 boxMax = max(min(maxHi, varMax), max(curYCC, lowYCC));

    float3 histYCC = rgbToYCoCg(histRGB);
    float3 clippedYCC = clipAABB(boxMin, boxMax, histYCC);

    float clipDist = length(histYCC - clippedYCC) / (length(sigma) + 0.020);
    float disoccBoost = smoothstep(0.25, 1.05, clipDist);

    float lumaMismatch = abs(histYCC.x - curYCC.x);
    float alignGuard = smoothstep(0.018, 0.085, lumaMismatch) * smoothstep(0.018, 0.075, sigma.x);

    float aMin = param0 > 0.0 ? param0 : 0.14;
    float aMax = param1 > 0.0 ? param1 : 0.28;
    float alpha = lerp(aMin, aMax, smoothstep(0.5, 10.0, vLenOut));
    float staticFactor = 1.0 - smoothstep(0.02, 0.12, vLenOut);
    alpha = lerp(alpha, max(alpha, 0.25), staticFactor);
    alpha = lerp(alpha, 0.72, alignGuard);

    // Descartar el color antiguo cuando coinciden la fuente y la CNN.
    float chroma = length(histYCC.yz - curYCC.yz);
    float support = 1.0 - smoothstep(0.02, 0.08, length(lowYCC.yz - curYCC.yz));
    alpha = lerp(alpha, 1.0, support * smoothstep(0.04, 0.16, chroma));

    float reject = max(1.0 - fbConf, max(edgeDiscont * 0.80, disoccBoost * 0.90));
    alpha = lerp(alpha, 1.0, saturate(reject));
    // At 2x, prefer the current CNN sample on moving, mismatched detail.
    if (all(outSize == 2.0 * inSize) && hud <= 0.12) {
        float moving = smoothstep(0.5, 3.0, vLenOut);
        float mismatch = smoothstep(0.012, 0.055, lumaMismatch);
        alpha = lerp(alpha, 1.0, moving * mismatch);
    }
    if (hasHud && hud > 0.12) alpha = lerp(alpha, 1.0, smoothstep(0.12, 0.25, hud));

    float3 outCol = lerp(yCoCgToRgb(clippedYCC), curSpatial, alpha);
    if (any((asuint(outCol) & 0x7f800000u) == 0x7f800000u)) outCol = curSpatial;
    OutC[id.xy] = float4(dec(outCol), 1.0);
}

[numthreads(8, 8, 1)]
void RcasMit(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= uint2(outSize))) return;
    int2 lim = int2(outSize) - 1;
    int2 p = int2(id.xy);

    float3 cRaw = T0[p].rgb;
    float sharp = param0;
    if (sharp <= 0.01) {
        OutC[id.xy] = float4(cRaw, 1.0);
        return;
    }

    float3 c = enc(cRaw);
    float3 n = enc(T0[clamp(p + int2( 0, -1), int2(0, 0), lim)].rgb);
    float3 s = enc(T0[clamp(p + int2( 0,  1), int2(0, 0), lim)].rgb);
    float3 w = enc(T0[clamp(p + int2(-1,  0), int2(0, 0), lim)].rgb);
    float3 e = enc(T0[clamp(p + int2( 1,  0), int2(0, 0), lim)].rgb);

    float lC = luma(c), lN = luma(n), lS = luma(s), lW = luma(w), lE = luma(e);
    float lMin4 = min(min(lN, lS), min(lW, lE));
    float lMax4 = max(max(lN, lS), max(lW, lE));
    float span4 = lMax4 - lMin4;

    float inRamp = (span4 > 1e-4) ? saturate(min(lC - lMin4, lMax4 - lC) / (0.28 * span4)) : 0.0;
    float contrast = smoothstep(0.015, 0.12, span4);
    float k = -0.20 * saturate(sharp) * contrast * lerp(0.20, 1.0, inRamp);

    float3 sharpCol = (c + k * (n + s + w + e)) / (1.0 + 4.0 * k);
    float3 cMin = min(c, min(min(n, s), min(w, e)));
    float3 cMax = max(c, max(max(n, s), max(w, e)));
    sharpCol = clamp(sharpCol, cMin, cMax);
    OutC[id.xy] = float4(dec(sharpCol), 1.0);
}
