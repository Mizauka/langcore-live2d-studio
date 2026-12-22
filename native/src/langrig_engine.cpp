#include "langrig_engine.hpp"

#include <d3dcompiler.h>
#include <dxgi1_3.h>
#include <intrin.h>
#include <wincodec.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <thread>

#include "langrig_simd.hpp"
#include "psd_reader.hpp"

namespace langrig {

namespace {

using Microsoft::WRL::ComPtr;

constexpr float kBodyRollSwing = 0.54f;
constexpr float kBodyRollSink = 0.0041f;
constexpr float kBodyBowSink = 0.43f;
constexpr float kBodyBackRise = 0.10f;
constexpr float kBodyPitchNeck = 0.04f;
constexpr float kBodyUpper = 0.8f;
constexpr float kCatEarSeat = 0.5f;

struct MeshVertex {
  float x;
  float y;
  float u;
  float v;
};

thread_local SkullSurface* gTlsSkull = nullptr;
thread_local PartRole gTlsSkullRole = PartRole::FACE_BASE;

struct ScopedThreadSkull {
  SkullSurface* prevSkull;
  PartRole prevRole;
  ScopedThreadSkull(SkullSurface* s, PartRole r)
      : prevSkull(gTlsSkull), prevRole(gTlsSkullRole) {
    gTlsSkull = s;
    gTlsSkullRole = r;
  }
  ~ScopedThreadSkull() {
    gTlsSkull = prevSkull;
    gTlsSkullRole = prevRole;
  }
};

// VSConstants & PSConstants are defined in langrig_engine.hpp (shared with langrig_moc3_runtime.cpp)

static const char* kHlslShaderSource = R"HLSL(
cbuffer VSCB : register(b0) {
  float2 u_canvasSize;
  float2 u_viewportSize;
  float2 u_pan;
  float2 u_offsetPx;
  float u_zoom;
  float3 _vsPad;
};

cbuffer PSCB : register(b1) {
  float u_opacity;
  float u_alphaCutoff;
  float u_ledGlow;
  float u_cheekBlush;
  float u_sparkleBoost;
  float u_useClip;
  int u_mode;
  int u_blendMode;
  float2 u_headAngles;
  float2 u_faceOrigin;
  float4 u_faceAxis;
  float4 u_nose;
  float4 u_noseAxis;
  float4 u_faceRows;
  float4 u_faceEdge[12];
  float4 u_mulColor;
  float4 u_scrColor;
};

Texture2D u_tex : register(t0);
Texture2D u_clipMask : register(t1);
Texture2D u_backdrop : register(t2);
SamplerState u_samp : register(s0);

struct VSIn {
  float2 pos : POSITION;
  float2 uv : TEXCOORD0;
};

struct PSIn {
  float4 svPos : SV_Position;
  float2 uv : TEXCOORD0;
  float2 pos : TEXCOORD1;
};

PSIn VSMain(VSIn input) {
  PSIn o;
  o.uv = input.uv;
  o.pos = input.pos;
  float modelAspect = u_canvasSize.x / max(1.0, u_canvasSize.y);
  float viewAspect = u_viewportSize.x / max(1.0, u_viewportSize.y);
  float scaleX = 1.0;
  float scaleY = 1.0;
  if (viewAspect > modelAspect) {
    scaleX = modelAspect / viewAspect;
  } else {
    scaleY = viewAspect / modelAspect;
  }
  float2 norm = ((input.pos + u_offsetPx) / u_canvasSize) * 2.0 - 1.0;
  norm.y = -norm.y;
  float2 fitted = float2(norm.x * scaleX, norm.y * scaleY) * u_zoom + u_pan;
  o.svPos = float4(fitted, 0.0, 1.0);
  return o;
}

float2 GetFaceEdge(int idx) {
  float4 v = u_faceEdge[idx >> 1];
  return ((idx & 1) == 0) ? v.xy : v.zw;
}

float4 EvalMainSample(PSIn input) {
  if (u_mode == 1) {
    return float4(0.32, 0.78, 1.0, 0.44);
  }
  if (u_mode == 5) {
    float dx = (input.uv.x - 0.5) * 2.0;
    float halfW = lerp(0.72, 0.60, smoothstep(0.18, 0.64, input.uv.y));
    float tipY = 0.54;
    float tipR = 0.40;
    float shapeDist = input.uv.y <= tipY
      ? abs(dx) / halfW
      : length(float2(dx / halfW, (input.uv.y - tipY) / tipR));
    float aa = max(fwidth(shapeDist), 0.03);
    float fillMask = 1.0 - smoothstep(1.0 - aa, 1.0 + aa, shapeDist);
    float topFade = smoothstep(0.18, 0.42, input.uv.y);
    float a = fillMask * topFade * u_opacity;
    if (a <= 0.002) discard;

    float4 s0 = u_tex.SampleLevel(u_samp, float2(0.5, 0.50), 0.0);
    float4 s1 = u_tex.SampleLevel(u_samp, float2(0.5, 0.40), 0.0);
    float4 s2 = u_tex.SampleLevel(u_samp, float2(0.5, 0.62), 0.0);
    float4 s3 = u_tex.SampleLevel(u_samp, float2(0.5, 0.72), 0.0);
    float3 rgbSum = float3(0.0, 0.0, 0.0);
    float wSum = 0.0;
    if (s0.a > 0.2) { rgbSum += saturate(s0.rgb / s0.a) * s0.a; wSum += s0.a; }
    if (s1.a > 0.2) { rgbSum += saturate(s1.rgb / s1.a) * s1.a; wSum += s1.a; }
    if (s2.a > 0.2) { rgbSum += saturate(s2.rgb / s2.a) * s2.a; wSum += s2.a; }
    if (s3.a > 0.2) { rgbSum += saturate(s3.rgb / s3.a) * s3.a; wSum += s3.a; }
    float3 baseRgb = wSum > 0.01 ? (rgbSum / wSum) : float3(0.95, 0.58, 0.58);

    float upperShadow = (1.0 - smoothstep(0.20, 0.50, input.uv.y)) * 0.20;
    float groove = (1.0 - smoothstep(0.0, 0.14, abs(dx)))
      * smoothstep(0.26, 0.42, input.uv.y)
      * (1.0 - smoothstep(0.64, 0.80, input.uv.y)) * 0.10;
    float2 sheenPos = float2(dx * 1.4, (input.uv.y - 0.68) * 3.4);
    float sheen = exp(-dot(sheenPos, sheenPos)) * 0.12;
    float3 col = baseRgb * (1.0 - upperShadow - groove) + float3(1.0, 0.92, 0.94) * sheen;
    float rim = smoothstep(0.76, 0.96, shapeDist) * smoothstep(0.28, 0.44, input.uv.y);
    float3 rimCol = baseRgb * float3(0.54, 0.36, 0.40);
    col = saturate(lerp(col, rimCol, rim * 0.72));
    return float4(col * a, a);
  }

  float4 c = u_tex.Sample(u_samp, input.uv);
  if (u_mode == 2) {
    if (c.a < u_alphaCutoff) discard;
    return float4(1.0, 1.0, 1.0, 1.0);
  }
  if (u_mode == 4) {
    float m = (u_alphaCutoff <= 0.02)
      ? c.a
      : saturate((c.a - u_alphaCutoff) / max(fwidth(c.a), 1e-4) + 0.5);
    return float4(m, m, m, m);
  }
  if (c.a <= 0.002) discard;

  if (u_mulColor.a > 0.5) {
    float3 srgb = saturate(c.rgb / max(c.a, 1e-5));
    srgb = saturate(srgb * u_mulColor.rgb);
    srgb = saturate(srgb + u_scrColor.rgb - srgb * u_scrColor.rgb);
    c.rgb = srgb * c.a;
  }

  if (u_mode == 3) {
    float sa = c.a * u_opacity;
    float3 shadowCol = float3(0.24, 0.19, 0.42);
    return float4(shadowCol * sa, sa);
  }

  if (u_ledGlow > 0.001 || u_sparkleBoost > 0.001 || u_cheekBlush > 0.001) {
    float3 rgb = saturate(c.rgb / c.a);
    if (u_ledGlow > 0.001) {
      float cyanMask = smoothstep(0.32, 0.85, rgb.b) * smoothstep(0.24, 0.78, rgb.g);
      float magentaMask = smoothstep(0.42, 0.90, rgb.r) * smoothstep(0.42, 0.90, rgb.b) * (1.0 - smoothstep(0.35, 0.82, rgb.g));
      float limeMask = smoothstep(0.42, 0.85, rgb.g) * (1.0 - smoothstep(0.35, 0.75, rgb.r * 0.5)) * (1.0 - smoothstep(0.45, 0.85, rgb.b));
      rgb += float3(0.08, 0.36, 0.54) * cyanMask * u_ledGlow * 0.85;
      rgb += float3(0.50, 0.12, 0.48) * magentaMask * u_ledGlow * 0.85;
      rgb += float3(0.20, 0.46, 0.09) * limeMask * u_ledGlow * 0.7;
      rgb = min(rgb, float3(1.0, 1.0, 1.0));
    }
    if (u_sparkleBoost > 0.001) {
      rgb = min(float3(1.0, 1.0, 1.0), rgb * (1.0 + u_sparkleBoost * 0.32));
    }
    if (u_cheekBlush > 0.001) {
      float2 leftCheek = float2(0.23, 0.69);
      float2 rightCheek = float2(0.77, 0.69);
      float dL = length((input.uv - leftCheek) * float2(1.0, 1.55));
      float dR = length((input.uv - rightCheek) * float2(1.0, 1.55));
      float blush = (smoothstep(0.24, 0.02, dL) + smoothstep(0.24, 0.02, dR)) * u_cheekBlush * 0.38;
      rgb = lerp(rgb, float3(1.0, 0.44, 0.54), clamp(blush, 0.0, 0.48));
    }
    c.rgb = rgb * c.a;
  }

  if (u_headAngles.x != 0.0 || u_headAngles.y != 0.0) {
    float2 r = input.uv * u_faceAxis.xy + u_faceOrigin;
    float ct = cos(u_faceAxis.z), st = sin(u_faceAxis.z);
    float2 f = float2(ct * r.x + st * r.y, -st * r.x + ct * r.y);
    float down = max(0.0, -u_headAngles.y);
    float side = smoothstep(0.33, 1.04, abs(f.x));
    float shade = down * (0.038 * smoothstep(0.10, 0.74, f.y) + 0.045 * side);
    c.rgb *= float3(1.0, 1.0, 1.0) - float3(0.62, 1.0, 0.88) * shade;

    if (u_faceAxis.w > 0.5) {
      if (u_faceRows.z > 0.0 && u_headAngles.x != 0.0) {
        float h = saturate((f.y - u_faceRows.x) / max(1e-4, u_faceRows.y - u_faceRows.x));
        float t = h * 23.0;
        int i0 = clamp((int)floor(t), 0, 23);
        int i1 = min(i0 + 1, 23);
        float2 e = lerp(GetFaceEdge(i0), GetFaceEdge(i1), t - (float)i0);
        float s = (f.x - e.x) / max(1e-3, e.y - e.x);
        float sn = u_headAngles.x > 0.0 ? s : (1.0 - s);
        float k = smoothstep(0.05, 0.85, abs(u_headAngles.x));
        float plane = (1.0 - smoothstep(0.10, 0.36, sn)) * smoothstep(0.08, 0.30, h) * k;
        plane *= 1.0 - 0.6 * smoothstep(0.55, 0.75, h);
        c.rgb *= float3(1.0, 1.0, 1.0) - float3(0.0, 0.028, 0.03) * plane;
      } else if (u_faceRows.z <= 0.0) {
        c.rgb *= float3(1.0, 1.0, 1.0) - float3(0.62, 1.0, 0.88) * smoothstep(0.18, 0.92, -f.x * u_headAngles.x) * 0.105;
      }
    }

    if (u_nose.w > 0.5 && u_nose.z > 0.0 && abs(u_headAngles.x) > 0.02) {
      float2 d = input.pos - u_nose.xy;
      float2 q = float2(u_noseAxis.x * d.x + u_noseAxis.y * d.y,
                        -u_noseAxis.y * d.x + u_noseAxis.x * d.y) / u_nose.z;
      float yaw = u_headAngles.x;
      float k = smoothstep(0.08, 0.75, abs(yaw));
      q.x *= (yaw >= 0.0 ? 1.0 : -1.0);
      float2 B = float2(-0.05 * k, -0.16);
      float2 C = float2(-0.035 * k, 0.062);
      float aa = max(fwidth(q.x), fwidth(q.y));
      float soft = max(0.007, aa);
      float tU = saturate(dot(q, B) / dot(B, B));
      float tL = saturate(dot(q, C) / dot(C, C));
      float lineU = (1.0 - smoothstep(0.002, 0.004 + 1.6 * soft, length(q - B * tU)))
        * (1.0 - tU) * (1.0 - tU) * 0.22;
      float wL = 0.0045 * (1.2 - 0.6 * tL);
      float lineL = (1.0 - smoothstep(wL - 0.002, wL + soft, length(q - C * tL))) * (1.0 - 0.5 * tL);
      float lineVal = max(lineU, lineL) * k;
      float edge = q.y < 0.0 ? B.x * (q.y / B.y) : C.x * (q.y / C.y);
      float behind = edge - q.x;
      float plane = smoothstep(0.0, 0.015, behind) * (1.0 - smoothstep(0.02, 0.10, behind))
        * smoothstep(-0.18, -0.06, q.y) * (1.0 - smoothstep(0.04, 0.09, q.y)) * k;
      c.rgb *= float3(1.0, 1.0, 1.0) - float3(0.30, 0.70, 0.62) * plane * 0.14;
      c.rgb = lerp(c.rgb, c.rgb * float3(0.80, 0.62, 0.58), lineVal * 0.75);
    }
  }

  float4 outColor = float4(c.rgb * u_opacity, c.a * u_opacity);
  if (u_useClip > 0.5 && u_mode != 6) {
    float maskA = u_clipMask.Load(int3(int2(input.svPos.xy), 0)).r;
    outColor *= maskA;
  } else if (u_useClip < -0.5 && u_mode != 6) {
    float maskA = u_clipMask.Load(int3(int2(input.svPos.xy), 0)).r;
    outColor *= (1.0 - maskA);
  }
  return outColor;
}

float4 PSMain(PSIn input) : SV_Target {
  return EvalMainSample(input);
}

// ---------------------------------------------------------------------------
// Complete Photoshop / CSP Layer Blend Modes (Exact W3C / Adobe PDF Spec)
// ---------------------------------------------------------------------------

float PsColorBurnCh(float b, float s) {
  if (b >= 1.0 - 1e-5) return 1.0;
  if (s <= 1e-5) return 0.0;
  return 1.0 - min(1.0, (1.0 - b) / s);
}

float PsColorDodgeCh(float b, float s) {
  if (b <= 1e-5) return 0.0;
  if (s >= 1.0 - 1e-5) return 1.0;
  return min(1.0, b / (1.0 - s));
}

float PsOverlayCh(float b, float s) {
  return (b <= 0.5) ? (2.0 * b * s) : (1.0 - 2.0 * (1.0 - b) * (1.0 - s));
}

float PsSoftLightCh(float b, float s) {
  if (s <= 0.5) {
    return b - (1.0 - 2.0 * s) * b * (1.0 - b);
  }
  float d = (b <= 0.25) ? (((16.0 * b - 12.0) * b + 4.0) * b) : sqrt(max(0.0, b));
  return b + (2.0 * s - 1.0) * (d - b);
}

float PsVividLightCh(float b, float s) {
  return (s <= 0.5) ? PsColorBurnCh(b, 2.0 * s) : PsColorDodgeCh(b, 2.0 * s - 1.0);
}

float PsPinLightCh(float b, float s) {
  return (s <= 0.5) ? min(b, 2.0 * s) : max(b, 2.0 * s - 1.0);
}

float PsDivideCh(float b, float s) {
  if (s <= 1e-5) return (b <= 1e-5) ? 0.0 : 1.0;
  return saturate(b / s);
}

float PsLum(float3 c) {
  return dot(c, float3(0.30, 0.59, 0.11));
}

float3 PsClipColor(float3 c) {
  float l = PsLum(c);
  float n = min(c.r, min(c.g, c.b));
  float x = max(c.r, max(c.g, c.b));
  if (n < 0.0) c = l + ((c - l) * l) / max(l - n, 1e-5);
  if (x > 1.0) c = l + ((c - l) * (1.0 - l)) / max(x - l, 1e-5);
  return saturate(c);
}

float3 PsSetLum(float3 c, float l) {
  return PsClipColor(c + (l - PsLum(c)));
}

float PsSat(float3 c) {
  return max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
}

float3 PsSetSat(float3 c, float s) {
  float cMin = min(c.r, min(c.g, c.b));
  float cMax = max(c.r, max(c.g, c.b));
  float delta = cMax - cMin;
  if (delta <= 1e-5) return float3(0.0, 0.0, 0.0);
  return ((c - cMin) * s) / delta;
}

float3 ApplyPsBlend(float3 b, float3 s, int mode) {
  if (mode == 1) return min(b, s);                                           // Darken
  if (mode == 2) return b * s;                                               // Multiply
  if (mode == 3) return float3(PsColorBurnCh(b.r, s.r), PsColorBurnCh(b.g, s.g), PsColorBurnCh(b.b, s.b));
  if (mode == 4) return saturate(b + s - 1.0);                               // Linear Burn
  if (mode == 5) return (PsLum(s) < PsLum(b)) ? s : b;                       // Darker Color
  if (mode == 6) return max(b, s);                                           // Lighten
  if (mode == 7) return b + s - b * s;                                       // Screen
  if (mode == 8) return float3(PsColorDodgeCh(b.r, s.r), PsColorDodgeCh(b.g, s.g), PsColorDodgeCh(b.b, s.b));
  if (mode == 9) return saturate(b + s);                                     // Linear Dodge (Add)
  if (mode == 10) return (PsLum(s) > PsLum(b)) ? s : b;                      // Lighter Color
  if (mode == 11) return saturate(b + s * (1.0 + 0.5 * b));                  // Glow (Add Glow)
  if (mode == 12) return float3(PsOverlayCh(b.r, s.r), PsOverlayCh(b.g, s.g), PsOverlayCh(b.b, s.b));
  if (mode == 13) return float3(PsSoftLightCh(b.r, s.r), PsSoftLightCh(b.g, s.g), PsSoftLightCh(b.b, s.b));
  if (mode == 14) return float3(PsOverlayCh(s.r, b.r), PsOverlayCh(s.g, b.g), PsOverlayCh(s.b, b.b));
  if (mode == 15) return float3(PsVividLightCh(b.r, s.r), PsVividLightCh(b.g, s.g), PsVividLightCh(b.b, s.b));
  if (mode == 16) return saturate(b + 2.0 * s - 1.0);                        // Linear Light
  if (mode == 17) return float3(PsPinLightCh(b.r, s.r), PsPinLightCh(b.g, s.g), PsPinLightCh(b.b, s.b));
  if (mode == 18) return step(1.0, b + s);                                   // Hard Mix
  if (mode == 19) return abs(b - s);                                         // Difference
  if (mode == 20) return b + s - 2.0 * b * s;                                // Exclusion
  if (mode == 21) return saturate(b - s);                                    // Subtract
  if (mode == 22) return float3(PsDivideCh(b.r, s.r), PsDivideCh(b.g, s.g), PsDivideCh(b.b, s.b));
  if (mode == 23) return PsSetLum(PsSetSat(s, PsSat(b)), PsLum(b));          // Hue
  if (mode == 24) return PsSetLum(PsSetSat(b, PsSat(s)), PsLum(b));          // Saturation
  if (mode == 25) return PsSetLum(s, PsLum(b));                              // Color
  if (mode == 26) return PsSetLum(b, PsLum(s));                              // Luminosity
  return s;
}

float4 PSBlendMain(PSIn input) : SV_Target {
  float4 src = EvalMainSample(input);
  if (src.a <= 0.002) discard;
  float4 dst = u_backdrop.Load(int3(int2(input.svPos.xy), 0));
  float sa = saturate(src.a);
  float da = saturate(dst.a);
  float3 Cs = saturate(src.rgb / sa);
  float3 Cb = da > 1e-4 ? saturate(dst.rgb / da) : float3(0.0, 0.0, 0.0);
  float3 B = (u_blendMode == 0) ? Cs : ApplyPsBlend(Cb, Cs, u_blendMode);
  if (u_mode == 6) {
    // Exact Photoshop Clipping Mask / Alpha-Locked Group Composite (SrcAtop):
    // Prevents raw unblended darkening/burn tints from leaking into feathered AA edges or bloating alpha.
    if (da <= 1e-4) return dst;
    float effSa = sa;
    if (u_useClip > 0.5) {
      float maskA = u_clipMask.Load(int3(int2(input.svPos.xy), 0)).r;
      effSa *= saturate(maskA / max(da, 1e-4));
    } else if (u_useClip < -0.5) {
      float maskA = 1.0 - u_clipMask.Load(int3(int2(input.svPos.xy), 0)).r;
      effSa *= saturate(maskA / max(da, 1e-4));
    }
    float3 outRgb = (1.0 - effSa) * dst.rgb + effSa * da * B;
    return float4(saturate(outRgb), da);
  }
  float outA = saturate(sa + da * (1.0 - sa));
  float3 outRgb = (1.0 - da) * src.rgb + (1.0 - sa) * dst.rgb + sa * da * B;
  float4 outA_final = float4(saturate(outRgb), outA);
  return outA_final;
}

// Tier 3: Ultra-fast Single-Render Dual-Output Blit (4K OBS Clean-Feed -> Stage Preview)
cbuffer BlitCB : register(b0) {
  float4 u_uvScaleOffset;  // xy = scale, zw = offset (or cropXY)
  float4 u_blitFlags;      // x = srcIsTransparent, y = exactLoadMode, z = checkerboardMode, w = cellPx
  float4 u_checkerLight;
  float4 u_checkerDark;
};

struct BlitPSIn {
  float4 svPos : SV_Position;
  float2 uv : TEXCOORD0;
};

BlitPSIn BlitVSMain(uint id : SV_VertexID) {
  BlitPSIn o;
  o.uv = float2((id << 1) & 2, id & 2);
  o.svPos = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
  return o;
}

float4 BlitPSMain(BlitPSIn input) : SV_Target {
  if (u_blitFlags.z > 0.5 && u_blitFlags.z < 1.5) {
    uint2 cell = uint2(input.svPos.xy) / max(1u, uint(u_blitFlags.w));
    return ((cell.x ^ cell.y) & 1u) != 0u ? u_checkerDark : u_checkerLight;
  }
  if (u_blitFlags.y > 0.5) {
    // Exact 1:1 integer pixel copy for Tier 2B StaticBand cache (zero UV drift / zero bilinear blur!)
    int2 coord = int2(input.svPos.xy) - int2(u_uvScaleOffset.zw);
    return u_tex.Load(int3(coord, 0));
  }
  float2 suv = input.uv * u_uvScaleOffset.xy + u_uvScaleOffset.zw;
  float4 src = float4(0.0, 0.0, 0.0, 0.0);
  if (u_blitFlags.x < 0.5 || (suv.x >= 0.0 && suv.x <= 1.0 && suv.y >= 0.0 && suv.y <= 1.0)) {
    src = u_tex.Sample(u_samp, saturate(suv));
  }
  if (u_blitFlags.z >= 1.5 && u_blitFlags.z < 2.5) {
    // Fused single-pass checkerboard backdrop + premultiplied alpha-over (zero extra Clear/Draw!)
    uint2 cell = uint2(input.svPos.xy) / max(1u, uint(u_blitFlags.w));
    float3 bg = (((cell.x ^ cell.y) & 1u) != 0u ? u_checkerDark.rgb : u_checkerLight.rgb);
    return float4(saturate(src.rgb + bg * (1.0 - src.a)), 1.0);
  }
  if (u_blitFlags.z >= 2.5) {
    // Fused single-pass solid backdrop + premultiplied alpha-over (zero extra ClearRTV!)
    return float4(saturate(src.rgb + u_checkerLight.rgb * (1.0 - src.a)), 1.0);
  }
  return src;
}
)HLSL";

struct alignas(16) BlitCBData {
  float uvScaleOffset[4];
  float blitFlags[4];
  float checkerLight[4];
  float checkerDark[4];
};

std::vector<float> BuildAxisBreaks(
    float start, float len, int baseCount, float bandLo, float bandHi, float fineStep) {
  std::vector<float> out = {0.0f};
  const float coarse = len / static_cast<float>(baseCount);
  for (int i = 0; i < baseCount; ++i) {
    const float a = start + static_cast<float>(i) * coarse;
    const float bEnd = a + coarse;
    const bool overlaps = fineStep > 0.0f && bEnd > bandLo && a < bandHi;
    const int subdiv = overlaps ? std::max(1, static_cast<int>(std::ceil(coarse / fineStep))) : 1;
    for (int k = 1; k <= subdiv; ++k) {
      out.push_back((static_cast<float>(i) + static_cast<float>(k) / static_cast<float>(subdiv)) /
                    static_cast<float>(baseCount));
    }
  }
  out.back() = 1.0f;
  return out;
}

std::vector<float> RefineAxisBreaks(
    const std::vector<float>& breaks,
    float start,
    float len,
    float bandLo,
    float bandHi,
    float fineStep) {
  std::vector<float> out = {breaks.front()};
  for (size_t i = 1; i < breaks.size(); ++i) {
    const float a = breaks[i - 1], b = breaks[i];
    const float pa = start + a * len, pb = start + b * len;
    const int subdiv = (pb > bandLo && pa < bandHi)
                           ? std::max(1, static_cast<int>(std::ceil((pb - pa) / fineStep)))
                           : 1;
    for (int k = 1; k <= subdiv; ++k) {
      out.push_back(a + ((b - a) * static_cast<float>(k)) / static_cast<float>(subdiv));
    }
  }
  return out;
}

bool StartsWithStr(const std::string& s, const char* prefix) {
  const size_t n = std::strlen(prefix);
  return s.size() >= n && s.compare(0, n, prefix) == 0;
}

bool EndsWithStr(const std::string& s, const char* suffix) {
  const size_t n = std::strlen(suffix);
  return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

}  // namespace

LangRigEngine::~LangRigEngine() {
  Shutdown();
}

bool LangRigEngine::Initialize(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const std::wstring& exeDir,
    uint32_t width,
    uint32_t height) {
  device_ = device;
  context_ = context;
  exeDir_ = std::filesystem::path(exeDir);
  viewportW_ = std::max(1u, width);
  viewportH_ = std::max(1u, height);
  if (!InitD3DResources()) return false;
  postFx_.Initialize(device_, context_, exeDir_);
  return EnsureRenderTargets(viewportW_, viewportH_);
}

void LangRigEngine::Shutdown() {
  StopDeformWorkers();
  postFx_.Shutdown();
  ReleaseParts();
  for (auto& slot : auxTargets_) {
    slot = {};
  }
  dsv_ = nullptr;
  clipRtv_ = nullptr;
  clipSrv_ = nullptr;
  obsCapStagingTex_.Reset();
  obsCapRtv_.Reset();
  obsCapRtTex_.Reset();
  obsCapW_ = 0;
  obsCapH_ = 0;
  for (auto& slot : auxTargets_) {
    slot.backdropSrv.Reset();
    slot.backdropTex.Reset();
    slot.backdropW = 0;
    slot.backdropH = 0;
    slot.backdropFormat = DXGI_FORMAT_UNKNOWN;
  }
  hasDeformedFrame_ = false;
  vsCbValid_ = false;
  psCbValid_ = false;
  lastBoundSrv0_ = nullptr;
  dsStencilTestEq_.Reset();
  dsStencilWrite_.Reset();
  dsDisabled_.Reset();
  gpuSyncQuery_.Reset();
  blendNoColor_.Reset();
  blendWire_.Reset();
  blendReplace_.Reset();
  blendScreen_.Reset();
  blendMultiply_.Reset();
  blendAdditive_.Reset();
  blendPremul_.Reset();
  samplerLinear_.Reset();
  rastState_.Reset();
  psCb_.Reset();
  vsCb_.Reset();
  blitCb_.Reset();
  bakeQuadVb_.Reset();
  inputLayout_.Reset();
  blitPs_.Reset();
  blitVs_.Reset();
  psBlend_.Reset();
  ps_.Reset();
  vs_.Reset();
  if (context_) {
    context_->ClearState();
    context_->Flush();
  }
  modelLoaded_ = false;
  device_ = nullptr;
  context_ = nullptr;
}

void LangRigEngine::OnResize(uint32_t width, uint32_t height) {
  viewportW_ = std::max(1u, width);
  viewportH_ = std::max(1u, height);
  lastRenderHadDirtyView_ = true;
  EnsureRenderTargets(viewportW_, viewportH_);
}

bool LangRigEngine::InitD3DResources() {
  if (!device_) return false;
  ComPtr<ID3DBlob> vsBlob, psBlob, psBlendBlob, blitVsBlob, blitPsBlob, errBlob;
  const UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
  HRESULT hr = D3DCompile(
      kHlslShaderSource, std::strlen(kHlslShaderSource), "langrig.hlsl",
      nullptr, nullptr, "VSMain", "vs_5_0", flags, 0, &vsBlob, &errBlob);
  if (FAILED(hr) || !vsBlob) return false;

  hr = D3DCompile(
      kHlslShaderSource, std::strlen(kHlslShaderSource), "langrig.hlsl",
      nullptr, nullptr, "PSMain", "ps_5_0", flags, 0, &psBlob, &errBlob);
  if (FAILED(hr) || !psBlob) return false;

  hr = D3DCompile(
      kHlslShaderSource, std::strlen(kHlslShaderSource), "langrig.hlsl",
      nullptr, nullptr, "PSBlendMain", "ps_5_0", flags, 0, &psBlendBlob, &errBlob);
  if (FAILED(hr) || !psBlendBlob) return false;

  hr = D3DCompile(
      kHlslShaderSource, std::strlen(kHlslShaderSource), "langrig.hlsl",
      nullptr, nullptr, "BlitVSMain", "vs_5_0", flags, 0, &blitVsBlob, &errBlob);
  if (FAILED(hr) || !blitVsBlob) return false;

  hr = D3DCompile(
      kHlslShaderSource, std::strlen(kHlslShaderSource), "langrig.hlsl",
      nullptr, nullptr, "BlitPSMain", "ps_5_0", flags, 0, &blitPsBlob, &errBlob);
  if (FAILED(hr) || !blitPsBlob) return false;

  if (FAILED(device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs_))) {
    return false;
  }
  if (FAILED(device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps_))) {
    return false;
  }
  if (FAILED(device_->CreatePixelShader(psBlendBlob->GetBufferPointer(), psBlendBlob->GetBufferSize(), nullptr, &psBlend_))) {
    return false;
  }
  if (FAILED(device_->CreateVertexShader(blitVsBlob->GetBufferPointer(), blitVsBlob->GetBufferSize(), nullptr, &blitVs_))) {
    return false;
  }
  if (FAILED(device_->CreatePixelShader(blitPsBlob->GetBufferPointer(), blitPsBlob->GetBufferSize(), nullptr, &blitPs_))) {
    return false;
  }

  D3D11_INPUT_ELEMENT_DESC layout[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
      {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 1, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
  };
  if (FAILED(device_->CreateInputLayout(layout, 2, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &inputLayout_))) {
    return false;
  }

  D3D11_BUFFER_DESC cbDesc = {};
  cbDesc.Usage = D3D11_USAGE_DYNAMIC;
  cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
  cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  cbDesc.ByteWidth = sizeof(VSConstants);
  if (FAILED(device_->CreateBuffer(&cbDesc, nullptr, &vsCb_))) return false;
  cbDesc.ByteWidth = sizeof(PSConstants);
  if (FAILED(device_->CreateBuffer(&cbDesc, nullptr, &psCb_))) return false;
  cbDesc.ByteWidth = sizeof(BlitCBData);
  if (FAILED(device_->CreateBuffer(&cbDesc, nullptr, &blitCb_))) return false;

  D3D11_BUFFER_DESC qbd = {};
  qbd.Usage = D3D11_USAGE_DYNAMIC;
  qbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
  qbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  qbd.ByteWidth = sizeof(SharedMeshVertex) * 6;
  if (FAILED(device_->CreateBuffer(&qbd, nullptr, &bakeQuadVb_))) return false;

  D3D11_RASTERIZER_DESC rd = {};
  rd.FillMode = D3D11_FILL_SOLID;
  rd.CullMode = D3D11_CULL_NONE;
  rd.FrontCounterClockwise = FALSE;
  rd.DepthClipEnable = FALSE;
  if (FAILED(device_->CreateRasterizerState(&rd, &rastState_))) return false;

  D3D11_SAMPLER_DESC sd = {};
  sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
  sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
  sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
  sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
  sd.MaxLOD = D3D11_FLOAT32_MAX;
  if (FAILED(device_->CreateSamplerState(&sd, &samplerLinear_))) return false;

  auto makeBlend = [&](bool enable, D3D11_BLEND src, D3D11_BLEND dst,
                       D3D11_BLEND srcA, D3D11_BLEND dstA, UINT8 mask, ComPtr<ID3D11BlendState>& out) {
    D3D11_BLEND_DESC bd = {};
    bd.RenderTarget[0].BlendEnable = enable ? TRUE : FALSE;
    bd.RenderTarget[0].SrcBlend = src;
    bd.RenderTarget[0].DestBlend = dst;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = srcA;
    bd.RenderTarget[0].DestBlendAlpha = dstA;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = mask;
    return SUCCEEDED(device_->CreateBlendState(&bd, &out));
  };
  if (!makeBlend(true, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA,
                 D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_COLOR_WRITE_ENABLE_ALL, blendPremul_)) return false;
  if (!makeBlend(true, D3D11_BLEND_ONE, D3D11_BLEND_ONE,
                 D3D11_BLEND_ZERO, D3D11_BLEND_ONE, D3D11_COLOR_WRITE_ENABLE_ALL, blendAdditive_)) return false;
  if (!makeBlend(true, D3D11_BLEND_DEST_COLOR, D3D11_BLEND_INV_SRC_ALPHA,
                 D3D11_BLEND_ZERO, D3D11_BLEND_ONE, D3D11_COLOR_WRITE_ENABLE_ALL, blendMultiply_)) return false;
  // Exact W3C Screen for ALL source & backdrop alphas: Do = Ds + Db*(1 - Ds), ao = as + ab*(1 - as)
  if (!makeBlend(true, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_COLOR,
                 D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_COLOR_WRITE_ENABLE_ALL, blendScreen_)) return false;
  if (!makeBlend(false, D3D11_BLEND_ONE, D3D11_BLEND_ZERO,
                 D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_COLOR_WRITE_ENABLE_ALL, blendReplace_)) return false;
  if (!makeBlend(true, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA,
                 D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_COLOR_WRITE_ENABLE_ALL, blendWire_)) return false;
  if (!makeBlend(false, D3D11_BLEND_ONE, D3D11_BLEND_ZERO,
                 D3D11_BLEND_ONE, D3D11_BLEND_ZERO, 0, blendNoColor_)) return false;

  D3D11_DEPTH_STENCIL_DESC dsd = {};
  dsd.DepthEnable = FALSE;
  dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
  dsd.StencilEnable = FALSE;
  if (FAILED(device_->CreateDepthStencilState(&dsd, &dsDisabled_))) return false;

  dsd.StencilEnable = TRUE;
  dsd.StencilReadMask = 0xFF;
  dsd.StencilWriteMask = 0xFF;
  dsd.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
  dsd.FrontFace.StencilPassOp = D3D11_STENCIL_OP_REPLACE;
  dsd.FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
  dsd.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
  dsd.BackFace = dsd.FrontFace;
  if (FAILED(device_->CreateDepthStencilState(&dsd, &dsStencilWrite_))) return false;

  dsd.FrontFace.StencilFunc = D3D11_COMPARISON_EQUAL;
  dsd.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
  dsd.BackFace = dsd.FrontFace;
  if (FAILED(device_->CreateDepthStencilState(&dsd, &dsStencilTestEq_))) return false;

  D3D11_QUERY_DESC qd = {};
  qd.Query = D3D11_QUERY_EVENT;
  qd.MiscFlags = 0;
  device_->CreateQuery(&qd, &gpuSyncQuery_);

  return true;
}

void LangRigEngine::FlushAndSyncGpu(bool waitEvent) {
  if (!context_) return;
  if (waitEvent && gpuSyncQuery_) {
    context_->End(gpuSyncQuery_.Get());
    context_->Flush();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
    while (context_->GetData(gpuSyncQuery_.Get(), nullptr, 0, 0) == S_FALSE) {
      if (std::chrono::steady_clock::now() >= deadline) break;
      ::Sleep(0);
    }
  } else {
    context_->Flush();
  }
}

void LangRigEngine::TrimDxgiDevice() {
  if (!device_) return;
  ComPtr<IDXGIDevice3> dxgiDev3;
  if (SUCCEEDED(device_->QueryInterface(IID_PPV_ARGS(&dxgiDev3))) && dxgiDev3) {
    dxgiDev3->Trim();
  }
}

bool LangRigEngine::CreateAuxRenderTargets(uint32_t width, uint32_t height, AuxRenderTargets& outSlot) {
  outSlot = {};
  if (!device_ || width == 0 || height == 0) return false;
  // Lazy allocation: dsvTex (D24S8) and clipTex (R8_UNORM) are created ONLY when actually used!
  outSlot.w = width;
  outSlot.h = height;
  return true;
}

bool LangRigEngine::EnsureAuxDsv(AuxRenderTargets& slot) {
  if (slot.dsv && slot.dsvTex) return true;
  if (!device_ || slot.w == 0 || slot.h == 0) return false;
  D3D11_TEXTURE2D_DESC dsDesc = {};
  dsDesc.Width = slot.w;
  dsDesc.Height = slot.h;
  dsDesc.MipLevels = 1;
  dsDesc.ArraySize = 1;
  dsDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
  dsDesc.SampleDesc.Count = 1;
  dsDesc.Usage = D3D11_USAGE_DEFAULT;
  dsDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
  if (FAILED(device_->CreateTexture2D(&dsDesc, nullptr, &slot.dsvTex))) return false;
  if (FAILED(device_->CreateDepthStencilView(slot.dsvTex.Get(), nullptr, &slot.dsv))) {
    slot.dsvTex.Reset();
    return false;
  }
  return true;
}

bool LangRigEngine::EnsureAuxClip(AuxRenderTargets& slot) {
  if (slot.clipRtv && slot.clipSrv && slot.clipTex) return true;
  if (!device_ || slot.w == 0 || slot.h == 0) return false;
  // R8_UNORM is 4x smaller than RGBA8 (7.9 MB vs 31.6 MB at 4K) & 4x faster to fill/sample!
  D3D11_TEXTURE2D_DESC cDesc = {};
  cDesc.Width = slot.w;
  cDesc.Height = slot.h;
  cDesc.MipLevels = 1;
  cDesc.ArraySize = 1;
  cDesc.Format = DXGI_FORMAT_R8_UNORM;
  cDesc.SampleDesc.Count = 1;
  cDesc.Usage = D3D11_USAGE_DEFAULT;
  cDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
  if (FAILED(device_->CreateTexture2D(&cDesc, nullptr, &slot.clipTex))) return false;
  if (FAILED(device_->CreateRenderTargetView(slot.clipTex.Get(), nullptr, &slot.clipRtv))) {
    slot.clipTex.Reset();
    return false;
  }
  if (FAILED(device_->CreateShaderResourceView(slot.clipTex.Get(), nullptr, &slot.clipSrv))) {
    slot.clipRtv.Reset();
    slot.clipTex.Reset();
    return false;
  }
  return true;
}

bool LangRigEngine::EnsureRenderTargets(uint32_t width, uint32_t height) {
  if (!device_ || width == 0 || height == 0) return false;
  for (size_t i = 0; i < auxTargets_.size(); ++i) {
    auto& slot = auxTargets_[i];
    if (slot.w == width && slot.h == height) {
      activeAuxSlot_ = i;
      dsv_ = slot.dsv.Get();
      clipRtv_ = slot.clipRtv.Get();
      clipSrv_ = slot.clipSrv.Get();
      return true;
    }
  }

  // Pick an empty slot first; otherwise evict in round-robin order so Stage + OBS Clean Feed
  // coexist simultaneously at distinct resolutions with zero per-frame reallocations.
  size_t slotIdx = nextAuxEvictSlot_;
  for (size_t i = 0; i < auxTargets_.size(); ++i) {
    if (auxTargets_[i].w == 0 || auxTargets_[i].h == 0) {
      slotIdx = i;
      break;
    }
  }
  nextAuxEvictSlot_ = (slotIdx + 1) % auxTargets_.size();

  auto& slot = auxTargets_[slotIdx];
  if (!CreateAuxRenderTargets(width, height, slot)) return false;

  activeAuxSlot_ = slotIdx;
  dsv_ = slot.dsv.Get();
  clipRtv_ = slot.clipRtv.Get();
  clipSrv_ = slot.clipSrv.Get();
  return true;
}

void LangRigEngine::InvalidateAllStaticBands(bool releaseGpu) {
  lastRenderHadDirtyView_ = true;
  for (auto& slot : auxTargets_) {
    for (auto& b : slot.staticBands) {
      if (releaseGpu) {
        b.ReleaseGpu();
      } else {
        b.valid = false;
        b.stableFrames = 0;
      }
    }
  }
  if (releaseGpu) {
    staticCacheVramBytes_ = 0;
  }
}

bool LangRigEngine::EnsureStaticBandTexture(
    StaticBandCache& band,
    uint32_t cropW,
    uint32_t cropH,
    uint32_t maxW,
    uint32_t maxH,
    bool matchFullViewport,
    DXGI_FORMAT fmt) {
  if (!device_ || cropW == 0 || cropH == 0) return false;
  if (fmt == DXGI_FORMAT_UNKNOWN) fmt = DXGI_FORMAT_R8G8B8A8_UNORM;
  uint32_t wantW = cropW;
  uint32_t wantH = cropH;
  if (!matchFullViewport) {
    wantW = std::min<uint32_t>(maxW, ((cropW + 63u) / 64u) * 64u);
    wantH = std::min<uint32_t>(maxH, ((cropH + 63u) / 64u) * 64u);
  }
  if (band.tex && band.rtv && band.srv && band.texFormat == fmt) {
    if (matchFullViewport) {
      if (band.texW == wantW && band.texH == wantH) return true;
    } else if (band.texW >= cropW && band.texH >= cropH &&
               band.texW <= maxW && band.texH <= maxH &&
               static_cast<uint64_t>(band.texW) * band.texH <= static_cast<uint64_t>(wantW) * wantH * 2ull) {
      return true;
    }
  }

  band.srv.Reset();
  band.rtv.Reset();
  band.tex.Reset();
  band.texW = band.texH = 0;
  band.texFormat = DXGI_FORMAT_UNKNOWN;

  D3D11_TEXTURE2D_DESC td = {};
  td.Width = wantW;
  td.Height = wantH;
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = fmt;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_DEFAULT;
  td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
  if (FAILED(device_->CreateTexture2D(&td, nullptr, &band.tex))) return false;
  if (FAILED(device_->CreateRenderTargetView(band.tex.Get(), nullptr, &band.rtv))) {
    band.tex.Reset();
    return false;
  }
  if (FAILED(device_->CreateShaderResourceView(band.tex.Get(), nullptr, &band.srv))) {
    band.rtv.Reset();
    band.tex.Reset();
    return false;
  }
  band.texW = wantW;
  band.texH = wantH;
  band.texFormat = fmt;
  return true;
}

void LangRigEngine::BlitStaticBandToTarget(
    const StaticBandCache& band,
    ID3D11RenderTargetView* targetRtv,
    ID3D11DepthStencilView* targetDsv,
    uint32_t targetW,
    uint32_t targetH) {
  if (!context_ || !band.srv || !targetRtv || !blitVs_ || !blitPs_ || !blitCb_ ||
      band.cropW == 0 || band.cropH == 0 || band.texW == 0 || band.texH == 0) {
    return;
  }
  ID3D11ShaderResourceView* nullSrvs[3] = {nullptr, nullptr, nullptr};
  context_->PSSetShaderResources(0, 3, nullSrvs);
  context_->OMSetRenderTargets(1, &targetRtv, targetDsv);
  context_->OMSetDepthStencilState(dsDisabled_.Get(), 0);
  const float bf[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  context_->OMSetBlendState(band.snapOpaqueBg ? blendReplace_.Get() : blendPremul_.Get(), bf, 0xFFFFFFFF);

  D3D11_VIEWPORT bvp = {
      static_cast<float>(band.cropX),
      static_cast<float>(band.cropY),
      static_cast<float>(band.cropW),
      static_cast<float>(band.cropH),
      0.0f,
      1.0f,
  };
  context_->RSSetViewports(1, &bvp);
  context_->IASetInputLayout(nullptr);
  context_->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);
  context_->IASetIndexBuffer(nullptr, DXGI_FORMAT_R32_UINT, 0);
  context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

  D3D11_MAPPED_SUBRESOURCE mapped = {};
  if (SUCCEEDED(context_->Map(blitCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
    BlitCBData cb = {};
    cb.uvScaleOffset[0] = static_cast<float>(band.cropW) / static_cast<float>(band.texW);
    cb.uvScaleOffset[1] = static_cast<float>(band.cropH) / static_cast<float>(band.texH);
    cb.uvScaleOffset[2] = static_cast<float>(band.cropX);
    cb.uvScaleOffset[3] = static_cast<float>(band.cropY);
    cb.blitFlags[0] = 0.0f;
    cb.blitFlags[1] = 1.0f;  // Exact integer Load(svPos.xy - cropXY) for 0-error 1:1 band blit!
    std::memcpy(mapped.pData, &cb, sizeof(cb));
    context_->Unmap(blitCb_.Get(), 0);
  }

  context_->VSSetShader(blitVs_.Get(), nullptr, 0);
  context_->PSSetShader(blitPs_.Get(), nullptr, 0);
  ID3D11Buffer* bcb = blitCb_.Get();
  context_->PSSetConstantBuffers(0, 1, &bcb);
  ID3D11SamplerState* samp = samplerLinear_.Get();
  context_->PSSetSamplers(0, 1, &samp);
  ID3D11ShaderResourceView* bSrv = band.srv.Get();
  context_->PSSetShaderResources(0, 1, &bSrv);
  context_->Draw(3, 0);
  context_->PSSetShaderResources(0, 1, nullSrvs);

  // Restore standard mesh draw pipeline state for any remaining dynamic draws
  D3D11_VIEWPORT fullVp = {0.0f, 0.0f, static_cast<float>(targetW), static_cast<float>(targetH), 0.0f, 1.0f};
  context_->RSSetViewports(1, &fullVp);
  context_->IASetInputLayout(inputLayout_.Get());
  ID3D11Buffer* vbPtrs[2] = {sharedPosBuffer_.Get(), sharedUvBuffer_.Get()};
  UINT vbStrides[2] = {sizeof(float) * 2, sizeof(float) * 2};
  UINT vbOffsets[2] = {0, 0};
  context_->IASetVertexBuffers(0, 2, vbPtrs, vbStrides, vbOffsets);
  context_->IASetIndexBuffer(sharedIndexBuffer_.Get(), DXGI_FORMAT_R32_UINT, 0);
  context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  context_->VSSetShader(vs_.Get(), nullptr, 0);
  context_->PSSetShader(ps_.Get(), nullptr, 0);
  ID3D11Buffer* vsCbPtr = vsCb_.Get();
  ID3D11Buffer* psCbPtr = psCb_.Get();
  context_->VSSetConstantBuffers(0, 1, &vsCbPtr);
  context_->PSSetConstantBuffers(1, 1, &psCbPtr);
  context_->OMSetBlendState(blendPremul_.Get(), bf, 0xFFFFFFFF);
  lastBoundSrv0_ = nullptr;
}

void LangRigEngine::ReleaseUnusedAuxTargets(
    uint32_t keepW1, uint32_t keepH1, uint32_t keepW2, uint32_t keepH2) {
  bool releasedAny = false;
  if (context_) {
    context_->ClearState();
    vsCbValid_ = false;
    psCbValid_ = false;
    lastBoundSrv0_ = nullptr;
  }
  for (auto& slot : auxTargets_) {
    if (slot.w == 0 || slot.h == 0) continue;
    const bool keep1 = (keepW1 > 0 && keepH1 > 0 && slot.w == keepW1 && slot.h == keepH1);
    const bool keep2 = (keepW2 > 0 && keepH2 > 0 && slot.w == keepW2 && slot.h == keepH2);
    if (!keep1 && !keep2) {
      slot = {};
      releasedAny = true;
    }
  }
  const uint64_t pfxBefore = postFx_.GetAllocatedVramBytes();
  postFx_.ReleaseUnusedTargets(keepW1, keepH1, keepW2, keepH2);
  if (postFx_.GetAllocatedVramBytes() != pfxBefore) releasedAny = true;

  uint64_t scBytes = 0;
  for (const auto& slot : auxTargets_) {
    for (const auto& b : slot.staticBands) {
      if (b.tex) scBytes += static_cast<uint64_t>(b.texW) * b.texH * 4ull;
    }
  }
  staticCacheVramBytes_ = scBytes;
  dsv_ = nullptr;
  clipRtv_ = nullptr;
  clipSrv_ = nullptr;

  if (releasedAny && context_) {
    FlushAndSyncGpu(true);
    TrimDxgiDevice();
  }
}

void LangRigEngine::ReleaseParts() {
  const bool hadParts = !parts_.empty() || !bakedStacks_.empty() || moc3Active_;
  ReleaseMoc3Runtime();
  if (context_) {
    // Unbind ALL pipeline SRVs/RTVs/VBs BEFORE releasing COM textures so D3D11 doesn't retain deferred refs!
    context_->ClearState();
    vsCbValid_ = false;
    psCbValid_ = false;
    lastBoundSrv0_ = nullptr;
  }
  bakedStacks_.clear();
  bakedStackCount_ = 0;
  bakedPartCount_ = 0;
  savedVramBakeBytes_ = 0;
  anyBakedStackDirty_ = false;
  InvalidateAllStaticBands(/*releaseGpu=*/true);
  parts_.clear();
  sharedPosBuffer_.Reset();
  sharedUvBuffer_.Reset();
  sharedIndexBuffer_.Reset();
  sharedWireIndexBuffer_.Reset();
  skeletonOverlayPosVb_.Reset();
  skeletonOverlayUvVb_.Reset();
  skeletonOverlayVertexCap_ = 0;
  skeleton_.Reset();
  lastSkeletonPoseVersion_ = 0;
  skeletonChangedThisFrame_ = false;
  sharedStagingPos_.clear();
  sharedStagingPos_.shrink_to_fit();
  totalVertices_ = 0;
  sharedVbDirty_ = true;
  forceFullDeform_ = true;
  hasLastDeformDomains_ = false;
  lastFrameStaticCacheHitBands_ = 0;
  lastFrameStaticCacheSkippedDraws_ = 0;
  lastFrameSkippedDeforms_ = 0;
  partIndexById_.clear();
  allBangsIndices_.clear();
  drawOrder_.clear();
  activeBangs_.clear();
  deformRunMask_.clear();
  for (auto& slot : auxTargets_) {
    slot.backdropSrv.Reset();
    slot.backdropTex.Reset();
    slot.backdropW = 0;
    slot.backdropH = 0;
    slot.backdropFormat = DXGI_FORMAT_UNKNOWN;
  }
  hasDeformedFrame_ = false;
  exactBangsIndex_ = -1;
  faceBaseIndex_ = -1;
  eyeLScleraIndex_ = -1;
  eyeRScleraIndex_ = -1;
  hasDedicatedBlush_ = false;
  hasEarRole_ = false;
  lashThroughIndices_.clear();
  browIndices_.clear();
  mouthCavityIndices_.clear();
  mouthTongueIndices_.clear();
  mouthTongueOutIndices_.clear();
  head9AxisGroups_.clear();
  hasBoundHead9AxisGrids_ = false;
  hasDynamicZShift_ = false;
  hasIndependentPupilsL_ = false;
  hasIndependentPupilsR_ = false;
  faceProfile_ = {};
  jawCache_ = {};
  lidEdgesL_ = {};
  lidEdgesR_ = {};
  mouthEdges_ = {};
  hasNoseRest_ = false;
  vramEstimateBytes_ = 0;
  croppedPartCount_ = 0;
  savedVramCropBytes_ = 0;
  if (context_ && hadParts) {
    FlushAndSyncGpu(true);
    // Reclaim driver-pooled RenderTarget slabs (NVIDIA RT free-list from previous baked/4K models)!
    TrimDxgiDevice();
  }
}

bool LangRigEngine::LoadModelFromFile(const std::filesystem::path& l2rigPath, std::string* outError) {
  return LoadModelInternal(l2rigPath, false, outError);
}

bool LangRigEngine::LoadModelInternal(
    const std::filesystem::path& l2rigPath,
    bool forceRebuildCache,
    std::string* outError) {
  if (!device_ || !context_) {
    if (outError) *outError = "D3D11_NOT_INITIALIZED";
    return false;
  }
  std::error_code ec;
  const bool isV2Package = PackageFs::IsLangRigV2Path(l2rigPath);
  if (!isV2Package && !std::filesystem::is_regular_file(l2rigPath, ec)) {
    if (outError) *outError = "MODEL_FILE_NOT_FOUND";
    return false;
  }

  nlohmann::json parsed;
  RigManifest nextManifest;
  PackageFs nextPkgFs;
  RigGraphRuntime nextV2Graph;
  bool nextV2LegacyCompat = false;
  std::filesystem::path baseDir = l2rigPath.parent_path();

  if (isV2Package) {
    if (!nextPkgFs.Open(l2rigPath, outError)) {
      return false;
    }
    if (!nextV2Graph.LoadFromPackage(nextPkgFs, nextManifest, parsed, nextV2LegacyCompat, outError)) {
      return false;
    }
    baseDir = nextPkgFs.IsArchive() ? l2rigPath.parent_path() : nextPkgFs.RootPath();
  } else {
    std::ifstream ifs(l2rigPath, std::ios::binary);
    if (!ifs) {
      if (outError) *outError = "MODEL_OPEN_FAILED";
      return false;
    }
    parsed = nlohmann::json::parse(ifs, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
      if (outError) *outError = "MODEL_JSON_PARSE_ERROR";
      return false;
    }
    if (!ParseRigJsonIntoManifest(parsed, baseDir, nextManifest, outError)) {
      return false;
    }
  }

  // Native Zero-DLL .moc3 runtime path (100% original Cubism deformers, blendshapes & .physics3.json!)
  if (nextManifest.moc3Runtime.enabled) {
    if (!LoadMoc3Runtime(nextManifest, baseDir, outError)) {
      return false;
    }
    rawRigJson_ = std::move(parsed);
    currentModelPath_ = std::filesystem::weakly_canonical(l2rigPath, ec);
    lastRigWriteTime_ = std::filesystem::last_write_time(currentModelPath_, ec);
    currentHead9AxisPath_.clear();
    currentPartsCacheDir_.clear();
    lastLoadWasCacheHit_ = false;
    if (!manifest_.sourcePsd.empty()) {
      const auto psdPath = baseDir / std::filesystem::u8path(manifest_.sourcePsd);
      currentSourcePsdPath_ = std::filesystem::weakly_canonical(psdPath, ec);
      if (ec) currentSourcePsdPath_ = psdPath;
      lastPsdWriteTime_ = std::filesystem::last_write_time(currentSourcePsdPath_, ec);
    } else {
      currentSourcePsdPath_.clear();
    }
    lastHotReloadPoll_ = std::chrono::steady_clock::now();
    return true;
  }

  // Sort parts by zIndex
  std::vector<PartMeta> sorted = nextManifest.parts;
  std::stable_sort(sorted.begin(), sorted.end(), [](const PartMeta& a, const PartMeta& b) {
    return a.zIndex < b.zIndex;
  });

  auto computeNeedAlpha = [&](const PartMeta& pm, const ClassifiedPart& classified) -> bool {
    const int faceMesh = (classified.role == PartRole::FACE_BASE && nextManifest.faceTurn.has_value()) ? 28 : 0;
    const bool lineMesh = nextManifest.render.mouthLine &&
                          (classified.role == PartRole::MOUTH_CAVITY || classified.role == PartRole::MOUTH_POUT);
    return (faceMesh > 0) ||
           (nextManifest.render.lashBend && classified.role == PartRole::EYE_SCLERA) ||
           (nextManifest.render.mouthBend && (pm.id == "mouth_cavity" || pm.id == "mouth_closed")) ||
           (lineMesh && (pm.id == "mouth_cavity" || classified.role == PartRole::MOUTH_POUT));
  };

  // If the rig uses the standard editable sourcePsd format, unpack/verify layers into the App Parts Cache
  qitide::PsdCacheResult psdCache;
  bool usePsdCache = false;
  std::filesystem::path resolvedPsdPath;
  if (!nextManifest.sourcePsd.empty()) {
    resolvedPsdPath = baseDir / std::filesystem::u8path(nextManifest.sourcePsd);
    std::vector<qitide::PsdPartRequest> reqs;
    reqs.reserve(sorted.size());
    for (const auto& pm : sorted) {
      const auto classified = ClassifyPartRole(pm);
      qitide::PsdPartRequest r;
      r.partId = pm.id;
      r.layerName = pm.layer.empty() ? pm.id : pm.layer;
      r.manifestBounds = qitide::PsdLayerRect{
          static_cast<int32_t>(std::lround(pm.bounds.x)),
          static_cast<int32_t>(std::lround(pm.bounds.y)),
          static_cast<int32_t>(std::lround(pm.bounds.w)),
          static_cast<int32_t>(std::lround(pm.bounds.h)),
      };
      // Disable alpha-crop on parts whose AlphaMap is sampled over full meta.bounds (face/sclera/mouth)
      r.allowAlphaCrop = !computeNeedAlpha(pm, classified);
      reqs.push_back(std::move(r));
    }
    if (isV2Package && nextPkgFs.IsArchive()) {
      std::filesystem::path cacheKeyPath;
      uint64_t psdSz = 0;
      int64_t psdMtime = 0;
      if (!nextPkgFs.GetEntryFingerprint(nextManifest.sourcePsd, cacheKeyPath, psdSz, psdMtime)) {
        if (outError) *outError = "V2_ARCHIVE_PSD_NOT_FOUND:" + nextManifest.sourcePsd;
        return false;
      }
      auto loader = [&](std::vector<uint8_t>& outBytes, std::string* err) -> bool {
        return nextPkgFs.ReadBytes(nextManifest.sourcePsd, outBytes, err);
      };
      if (!qitide::EnsurePsdPartsCachedFromProvider(
              nextManifest.id, cacheKeyPath, psdSz, psdMtime, loader, reqs, forceRebuildCache, psdCache, outError)) {
        return false;
      }
      resolvedPsdPath.clear();
    } else {
      if (isV2Package) {
        resolvedPsdPath = nextPkgFs.ResolveDiskPath(nextManifest.sourcePsd);
      }
      if (!qitide::EnsurePsdPartsCached(
              nextManifest.id, resolvedPsdPath, reqs, forceRebuildCache, psdCache, outError)) {
        return false;
      }
    }
    usePsdCache = true;
    // Sync bounds if artist painted outside old layer bounds in Photoshop/CSP/Krita
    // and inherit original Photoshop layer blend modes whenever not overridden in .l2rig.json
    for (auto& pm : sorted) {
      auto bit = psdCache.resolvedBounds.find(pm.id);
      if (bit != psdCache.resolvedBounds.end() && bit->second.w > 0 && bit->second.h > 0) {
        pm.bounds.x = static_cast<float>(bit->second.x);
        pm.bounds.y = static_cast<float>(bit->second.y);
        pm.bounds.w = static_cast<float>(bit->second.w);
        pm.bounds.h = static_cast<float>(bit->second.h);
      }
      if (!pm.blendModeExplicit) {
        auto bkit = psdCache.layerBlendKeys.find(pm.id);
        if (bkit != psdCache.layerBlendKeys.end()) {
          pm.blendMode = LayerBlendModeFromPsdKey(bkit->second);
        }
      }
    }
  }

  ReleaseParts();
  pkgFs_ = std::move(nextPkgFs);
  v2Graph_ = std::move(nextV2Graph);
  v2PackageActive_ = isV2Package;
  v2PureDataDriven_ = isV2Package && !nextV2LegacyCompat;
  manifest_ = std::move(nextManifest);
  manifest_.parts = sorted;
  rawRigJson_ = std::move(parsed);
  currentModelPath_ = std::filesystem::weakly_canonical(l2rigPath, ec);
  if (ec) currentModelPath_ = l2rigPath;
  lastRigWriteTime_ = std::filesystem::last_write_time(
      (isV2Package && !pkgFs_.IsArchive()) ? (pkgFs_.RootPath() / L"manifest.json") : currentModelPath_, ec);
  currentHead9AxisPath_.clear();
  if (!manifest_.head9AxisRef.empty() && !isV2Package) {
    currentHead9AxisPath_ = baseDir / std::filesystem::u8path(manifest_.head9AxisRef);
    lastH9WriteTime_ = std::filesystem::last_write_time(currentHead9AxisPath_, ec);
  }
  currentSourcePsdPath_.clear();
  currentPartsCacheDir_.clear();
  lastLoadWasCacheHit_ = false;
  if (usePsdCache) {
    if (!resolvedPsdPath.empty()) {
      currentSourcePsdPath_ = std::filesystem::weakly_canonical(resolvedPsdPath, ec);
      if (ec) currentSourcePsdPath_ = resolvedPsdPath;
      lastPsdWriteTime_ = std::filesystem::last_write_time(currentSourcePsdPath_, ec);
    }
    currentPartsCacheDir_ = psdCache.cacheDir;
    lastLoadWasCacheHit_ = psdCache.cacheHit;
  }
  lastHotReloadPoll_ = std::chrono::steady_clock::now();

  auto classifyBust = [&](PartRole role, const PartMeta& meta) -> BustMode {
    if (!manifest_.bust.has_value() || manifest_.bust->amount <= 0.0f) return BustMode::NONE;
    const auto& bc = *manifest_.bust;
    const auto& b = meta.bounds;
    const float x0 = std::min(bc.leftX, bc.rightX) - bc.radiusX;
    const float x1 = std::max(bc.leftX, bc.rightX) + bc.radiusX;
    const float y0 = std::min(bc.leftY, bc.rightY) - bc.radiusY;
    const float y1 = std::max(bc.leftY, bc.rightY) + bc.radiusY;
    if (b.x > x1 || b.x + b.w < x0 || b.y > y1 || b.y + b.h < y0) return BustMode::NONE;
    switch (role) {
      case PartRole::BODY_INNER:
      case PartRole::BODY_GENERIC:
      case PartRole::JACKET_TORSO:
      case PartRole::STRAP:
        return BustMode::SOFT;
      case PartRole::CHEST_ACCESSORY:
        return (StartsWithStr(meta.id, "bodice_") || StartsWithStr(meta.id, "shoulder_lace_"))
                   ? BustMode::SOFT
                   : BustMode::RIGID;
      case PartRole::FALLBACK_BODY:
        return meta.group == "body" ? BustMode::SOFT : BustMode::RIGID;
      default:
        return BustMode::NONE;
    }
  };

  // Precompute texture paths, crop rects, alpha-map flags, and estimated decoded sizes
  struct PartLoadPlan {
    ClassifiedPart classified;
    std::filesystem::path texPath;
    PartRect texRect;
    bool needAlpha = false;
    bool isCropped = false;
    uint64_t estRgbaBytes = 0;
  };
  std::vector<PartLoadPlan> plans(sorted.size());
  const uint32_t maxTexEdge = viewCfg_.maxTextureSize;
  for (size_t idx = 0; idx < sorted.size(); ++idx) {
    const auto& meta = sorted[idx];
    auto& pl = plans[idx];
    pl.classified = ClassifyPartRole(meta);
    const int faceMesh = (pl.classified.role == PartRole::FACE_BASE && manifest_.faceTurn.has_value()) ? 28 : 0;
    const bool lineMesh = manifest_.render.mouthLine &&
                          (pl.classified.role == PartRole::MOUTH_CAVITY || pl.classified.role == PartRole::MOUTH_POUT);
    pl.needAlpha =
        (faceMesh > 0) ||
        (manifest_.render.lashBend && pl.classified.role == PartRole::EYE_SCLERA) ||
        (manifest_.render.mouthBend && (meta.id == "mouth_cavity" || meta.id == "mouth_closed")) ||
        (lineMesh && (meta.id == "mouth_cavity" || pl.classified.role == PartRole::MOUTH_POUT));
    pl.texPath = usePsdCache
                     ? psdCache.partPngPaths[meta.id]
                     : (baseDir / std::filesystem::u8path(meta.src));
    pl.texRect = meta.bounds;
    if (usePsdCache) {
      auto tit = psdCache.textureRects.find(meta.id);
      if (tit != psdCache.textureRects.end() && tit->second.w > 0 && tit->second.h > 0) {
        pl.texRect.x = static_cast<float>(tit->second.x);
        pl.texRect.y = static_cast<float>(tit->second.y);
        pl.texRect.w = static_cast<float>(tit->second.w);
        pl.texRect.h = static_cast<float>(tit->second.h);
        pl.isCropped = (pl.texRect.w * pl.texRect.h < meta.bounds.w * meta.bounds.h - 1.0f);
      }
    }
    uint64_t ew = static_cast<uint64_t>(std::max(1.0f, pl.texRect.w));
    uint64_t eh = static_cast<uint64_t>(std::max(1.0f, pl.texRect.h));
    if (maxTexEdge > 0 && (ew > maxTexEdge || eh > maxTexEdge)) {
      const double sc = std::min(static_cast<double>(maxTexEdge) / static_cast<double>(ew),
                                 static_cast<double>(maxTexEdge) / static_cast<double>(eh));
      ew = std::max<uint64_t>(1, static_cast<uint64_t>(std::lround(ew * sc)));
      eh = std::max<uint64_t>(1, static_cast<uint64_t>(std::lround(eh * sc)));
    }
    pl.estRgbaBytes = ew * eh * 4ull;
  }

  // Pipelined bounded-RAM parallel WIC decode + periodic D3D11 Flush loop:
  // Keeps CPU decode RAM and unflushed D3D11 UpdateSubresource staging strictly <= ~256 MB per chunk
  // (allowing 4x 4096x4096 textures to decode concurrently while preventing multi-GB staging spikes).
  constexpr uint64_t kMaxUploadBatchBytes = 256ull * 1024ull * 1024ull;
  constexpr size_t kMaxUploadBatchParts = 16;
  const unsigned int hwThreads = std::thread::hardware_concurrency();
  const size_t maxDecodeWorkers = std::clamp<size_t>(hwThreads == 0 ? 4u : hwThreads, 2u, 8u);

  ComPtr<IWICImagingFactory> mainThreadWicFactory;
  ::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&mainThreadWicFactory));

  parts_.reserve(sorted.size());
  std::vector<float> allInitPos;
  std::vector<float> allInitUvs;
  std::vector<uint32_t> allIndices;
  std::vector<uint32_t> allWireIndices;
  size_t batchStart = 0;
  while (batchStart < sorted.size()) {
    size_t batchEnd = batchStart;
    uint64_t batchBytes = 0;
    while (batchEnd < sorted.size() && (batchEnd - batchStart) < kMaxUploadBatchParts) {
      const uint64_t nextBytes = plans[batchEnd].estRgbaBytes;
      if (batchEnd > batchStart && batchBytes + nextBytes > kMaxUploadBatchBytes) {
        break;
      }
      batchBytes += nextBytes;
      batchEnd++;
    }

    const size_t batchCount = batchEnd - batchStart;
    std::vector<qitide::DecodedPremulImage> decodedBatch(batchCount);
    std::vector<uint8_t> decodedOk(batchCount, 0);

    if (batchCount == 1) {
      const auto& pl = plans[batchStart];
      decodedOk[0] = qitide::DecodePremultipliedImageWic(
                         mainThreadWicFactory.Get(), pl.texPath, maxTexEdge, pl.needAlpha, decodedBatch[0])
                         ? 1
                         : 0;
    } else {
      const size_t workers = std::min(batchCount, maxDecodeWorkers);
      std::atomic<size_t> nextLocal{0};
      auto decodeWorker = [&]() {
        const HRESULT coHr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool needUninit = SUCCEEDED(coHr);
        struct CoGuard {
          bool active = false;
          ~CoGuard() {
            if (active) ::CoUninitialize();
          }
        } coGuard{needUninit};

        ComPtr<IWICImagingFactory> wicFactory;
        ::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wicFactory));

        while (true) {
          const size_t li = nextLocal.fetch_add(1, std::memory_order_relaxed);
          if (li >= batchCount) break;
          const auto& pl = plans[batchStart + li];
          decodedOk[li] = qitide::DecodePremultipliedImageWic(
                              wicFactory.Get(), pl.texPath, maxTexEdge, pl.needAlpha, decodedBatch[li])
                              ? 1
                              : 0;
        }
      };

      std::vector<std::thread> threads;
      threads.reserve(workers);
      for (size_t w = 0; w < workers; ++w) {
        threads.emplace_back(decodeWorker);
      }
      for (auto& th : threads) {
        if (th.joinable()) th.join();
      }
    }

    for (size_t li = 0; li < batchCount; ++li) {
      const size_t idx = batchStart + li;
      const auto& meta = sorted[idx];
      const auto& pl = plans[idx];
      const auto& classified = pl.classified;
      auto& img = decodedBatch[li];

      if (!decodedOk[li]) {
        if (outError) *outError = "TEXTURE_LOAD_FAILED:" + (meta.src.empty() ? meta.id : meta.src);
        ReleaseParts();
        return false;
      }

      LoadedPart lp;
      lp.meta = meta;
      lp.baseOrderIndex = idx;
      lp.role = classified.role;
      lp.sideSign = classified.sideSign;
      lp.isExactId = classified.isExactId;
      lp.isBowHead = StartsWithStr(meta.id, "bow_head_");
      lp.isNeckSubPart = meta.id.find("neck") != std::string::npos;
      lp.isChestDarkHair = (classified.role == PartRole::HAIR_SIDE && meta.id.find("_dark_") != std::string::npos);
      lp.isIrisGlow = meta.id.find("iris_glow") != std::string::npos;
      lp.isTailGlow = classified.role == PartRole::TAIL && meta.id.find("glow") != std::string::npos;
      lp.isGlowOverlay = meta.glowOverlay;
      lp.glowPhase = meta.glowPhase;
      lp.isSkirtPanel = StartsWithStr(meta.id, "skirt_panel_");
      lp.isSkirtRibbon = StartsWithStr(meta.id, "skirt_ribbon_");
      lp.isBackLayer = EndsWithStr(meta.id, "_back");
      lp.hashPhase = classified.isExactId ? 0.0f : HashIdToPhase(meta.id);
      lp.rootX = meta.pivotX;
      lp.rootY = meta.pivotY;
      lp.bustMode = classifyBust(classified.role, meta);
      lp.bustAnchorX = meta.bounds.x + meta.bounds.w * 0.5f;
      lp.bustAnchorY = meta.bounds.y + meta.bounds.h * 0.75f;
      lp.liveOpacity = meta.opacity;

      if (!qitide::UploadPremultipliedTextureD3D11(device_, context_, img, lp.texture)) {
        if (outError) *outError = "TEXTURE_UPLOAD_FAILED:" + (meta.src.empty() ? meta.id : meta.src);
        ReleaseParts();
        return false;
      }
      lp.texPath = pl.texPath;
      lp.texRect = pl.texRect;
      lp.maxTexEdge = maxTexEdge;
      lp.needAlpha = pl.needAlpha;

      // Immediately free decoded CPU RGBA payload right after D3D11 submission
      img.pixels.clear();
      img.pixels.shrink_to_fit();

      const uint64_t actualTexVram =
          (static_cast<uint64_t>(lp.texture.width) * lp.texture.height * 4ull * 4ull) / 3ull;
      vramEstimateBytes_ += actualTexVram;
      if (pl.isCropped) {
        croppedPartCount_++;
        const uint64_t uncroppedVram =
            (static_cast<uint64_t>(std::max(1.0f, meta.bounds.w)) *
             static_cast<uint64_t>(std::max(1.0f, meta.bounds.h)) * 4ull * 4ull) / 3ull;
        if (uncroppedVram > actualTexVram) {
          savedVramCropBytes_ += (uncroppedVram - actualTexVram);
        }
      }

      if (pl.needAlpha && !img.alphaMap.empty()) {
        lp.alpha.w = static_cast<int>(lp.texture.width);
        lp.alpha.h = static_cast<int>(lp.texture.height);
        lp.alpha.data = std::move(img.alphaMap);
      }

      const int faceMesh = (classified.role == PartRole::FACE_BASE && manifest_.faceTurn.has_value()) ? 28 : 0;
      const bool lineMesh = manifest_.render.mouthLine &&
                            (classified.role == PartRole::MOUTH_CAVITY || classified.role == PartRole::MOUTH_POUT);
      const bool bendMouthPart =
          manifest_.render.mouthBend && manifest_.kinematics.mouth.continuousBend &&
          (classified.role == PartRole::MOUTH_CLOSED ||
           classified.role == PartRole::MOUTH_CAVITY ||
           classified.role == PartRole::MOUTH_TONGUE);

      const PartRect& texRect = pl.texRect;
      const int bendCols = bendMouthPart ? std::min(32, std::max(16, static_cast<int>(std::round(texRect.w)))) : 0;
      const int bendRows =
          (bendMouthPart && classified.role == PartRole::MOUTH_CAVITY)
              ? std::min(18, std::max(12, static_cast<int>(std::round(texRect.h * 0.75f))))
              : 0;
      const int baseCols = std::max({2, meta.meshCols, faceMesh, lineMesh ? static_cast<int>(std::round(texRect.w)) : 0, bendCols});
      const int baseRows = std::max({2, meta.meshRows, faceMesh, lineMesh ? static_cast<int>(std::round(texRect.h)) : 0, bendRows});

      std::vector<float> uBreaks;
      std::vector<float> vBreaks;
      if (lp.bustMode == BustMode::SOFT && manifest_.bust.has_value()) {
        const auto& bc = *manifest_.bust;
        const float fine = std::max(4.0f, std::min(bc.radiusX, bc.radiusY) / 5.0f);
        auto ub = BuildAxisBreaks(texRect.x, texRect.w, baseCols,
                                  std::min(bc.leftX, bc.rightX) - bc.radiusX,
                                  std::max(bc.leftX, bc.rightX) + bc.radiusX, fine);
        auto vb = BuildAxisBreaks(texRect.y, texRect.h, baseRows,
                                  std::min(bc.leftY, bc.rightY) - bc.radiusY,
                                  std::max(bc.leftY, bc.rightY) + bc.radiusY, fine);
        const size_t extra = meta.grip.has_value() ? 2 : 0;
        if ((ub.size() + extra) * (vb.size() + extra) <= 65535) {
          uBreaks = std::move(ub);
          vBreaks = std::move(vb);
        }
      }
      if (manifest_.render.collarTop.has_value() && classified.role == PartRole::BODY_INNER) {
        const float cy = *manifest_.render.collarTop * manifest_.canvasHeight;
        if (vBreaks.empty()) {
          vBreaks.resize(static_cast<size_t>(baseRows + 1));
          for (int i = 0; i <= baseRows; ++i) vBreaks[static_cast<size_t>(i)] = static_cast<float>(i) / static_cast<float>(baseRows);
        }
        vBreaks = RefineAxisBreaks(vBreaks, texRect.y, texRect.h, cy - 48.0f, cy + 8.0f, 3.0f);
      }
      if (manifest_.render.mouthBend && meta.id == "mouth_cavity" && lp.alpha.valid() && meta.bounds.h > 0.0f) {
        const auto edges = ComputeMouthEdgesFromAlpha(lp.alpha, meta.bounds, nullptr, nullptr);
        if (edges.valid) {
          const float seamV = (edges.seamY - texRect.y) / std::max(1e-5f, texRect.h);
          vBreaks = InsertAxisBreak(vBreaks.empty() ? nullptr : &vBreaks, baseRows, seamV);
        }
      }
      if (meta.grip.has_value()) {
        uBreaks = GripAxisBreaks(uBreaks.empty() ? nullptr : &uBreaks, baseCols,
                                 texRect.x, texRect.w, meta.pivotX, meta.grip->atX);
        vBreaks = GripAxisBreaks(vBreaks.empty() ? nullptr : &vBreaks, baseRows,
                                 texRect.y, texRect.h, meta.pivotY, meta.grip->atY);
      }

      if (meta.customMesh.has_value() && meta.customMesh->xy.size() >= 6 &&
          meta.customMesh->uv.size() == meta.customMesh->xy.size() &&
          meta.customMesh->indices.size() >= 3) {
        // Custom arbitrary polygon mesh (Spine weighted meshes / adaptive contour meshes)
        const auto& cm = *meta.customMesh;
        const size_t vertCount = cm.xy.size() >> 1;
        lp.isCustomMesh = true;
        lp.cols = 0;
        lp.rows = 0;
        lp.basePositions = cm.xy;
        lp.deformedPositions = cm.xy;
        lp.uvs.resize(vertCount * 2);
        lp.texUvs = cm.uv;

        lp.baseVertexLocation = static_cast<UINT>(allInitPos.size() >> 1);
        allInitPos.resize(allInitPos.size() + vertCount * 2);
        allInitUvs.resize(allInitUvs.size() + vertCount * 2);

        const float invMetaW = meta.bounds.w > 1e-5f ? (1.0f / meta.bounds.w) : 0.0f;
        const float invMetaH = meta.bounds.h > 1e-5f ? (1.0f / meta.bounds.h) : 0.0f;
        const float invTexW = texRect.w > 1e-5f ? (1.0f / texRect.w) : 0.0f;
        const float invTexH = texRect.h > 1e-5f ? (1.0f / texRect.h) : 0.0f;
        size_t vPosOff = static_cast<size_t>(lp.baseVertexLocation) * 2;

        for (size_t v = 0; v < vertCount; ++v) {
          const float px = cm.xy[v * 2];
          const float py = cm.xy[v * 2 + 1];
          float tu = cm.uv[v * 2];
          float tv = cm.uv[v * 2 + 1];
          if (pl.isCropped) {
            const float lx = meta.bounds.x + tu * meta.bounds.w;
            const float ly = meta.bounds.y + tv * meta.bounds.h;
            tu = Clamp01((lx - texRect.x) * invTexW);
            tv = Clamp01((ly - texRect.y) * invTexH);
            lp.texUvs[v * 2] = tu;
            lp.texUvs[v * 2 + 1] = tv;
          }
          lp.uvs[v * 2] = Clamp01((px - meta.bounds.x) * invMetaW);
          lp.uvs[v * 2 + 1] = Clamp01((py - meta.bounds.y) * invMetaH);
          allInitPos[vPosOff] = px;
          allInitPos[vPosOff + 1] = py;
          allInitUvs[vPosOff] = tu;
          allInitUvs[vPosOff + 1] = tv;
          vPosOff += 2;
        }

        const size_t triIdxCount = (cm.indices.size() / 3u) * 3u;
        const size_t wireIdxCount = (triIdxCount / 3u) * 6u;
        lp.startIndexLocation = static_cast<UINT>(allIndices.size());
        lp.startWireIndexLocation = static_cast<UINT>(allWireIndices.size());
        lp.indexCount = static_cast<UINT>(triIdxCount);
        lp.wireIndexCount = static_cast<UINT>(wireIdxCount);
        allIndices.reserve(allIndices.size() + triIdxCount);
        allWireIndices.reserve(allWireIndices.size() + wireIdxCount);
        for (size_t t = 0; t + 2 < triIdxCount; t += 3) {
          const uint32_t i0 = std::min<uint32_t>(cm.indices[t], static_cast<uint32_t>(vertCount - 1));
          const uint32_t i1 = std::min<uint32_t>(cm.indices[t + 1], static_cast<uint32_t>(vertCount - 1));
          const uint32_t i2 = std::min<uint32_t>(cm.indices[t + 2], static_cast<uint32_t>(vertCount - 1));
          allIndices.push_back(i0);
          allIndices.push_back(i1);
          allIndices.push_back(i2);
          allWireIndices.push_back(i0); allWireIndices.push_back(i1);
          allWireIndices.push_back(i1); allWireIndices.push_back(i2);
          allWireIndices.push_back(i2); allWireIndices.push_back(i0);
        }
      } else {
        lp.cols = uBreaks.empty() ? baseCols : static_cast<int>(uBreaks.size()) - 1;
        lp.rows = vBreaks.empty() ? baseRows : static_cast<int>(vBreaks.size()) - 1;
        lp.uBreaks = std::move(uBreaks);
        lp.vBreaks = std::move(vBreaks);

        const size_t vertCount = static_cast<size_t>(lp.cols + 1) * static_cast<size_t>(lp.rows + 1);
        lp.basePositions.resize(vertCount * 2);
        lp.deformedPositions.resize(vertCount * 2);
        lp.uvs.resize(vertCount * 2);
        lp.texUvs.resize(vertCount * 2);

        lp.baseVertexLocation = static_cast<UINT>(allInitPos.size() >> 1);
        allInitPos.resize(allInitPos.size() + vertCount * 2);
        allInitUvs.resize(allInitUvs.size() + vertCount * 2);

        const float invMetaW = meta.bounds.w > 1e-5f ? (1.0f / meta.bounds.w) : 0.0f;
        const float invMetaH = meta.bounds.h > 1e-5f ? (1.0f / meta.bounds.h) : 0.0f;

        size_t vi = 0;
        size_t vPosOff = static_cast<size_t>(lp.baseVertexLocation) * 2;
        for (int r = 0; r <= lp.rows; ++r) {
          const float tv = lp.vBreaks.empty() ? static_cast<float>(r) / static_cast<float>(lp.rows)
                                              : lp.vBreaks[static_cast<size_t>(r)];
          const float py = texRect.y + tv * texRect.h;
          const float deformV = pl.isCropped ? Clamp01((py - meta.bounds.y) * invMetaH) : tv;
          for (int c = 0; c <= lp.cols; ++c) {
            const float tu = lp.uBreaks.empty() ? static_cast<float>(c) / static_cast<float>(lp.cols)
                                                : lp.uBreaks[static_cast<size_t>(c)];
            const float px = texRect.x + tu * texRect.w;
            const float deformU = pl.isCropped ? Clamp01((px - meta.bounds.x) * invMetaW) : tu;
            lp.basePositions[vi] = px;
            lp.basePositions[vi + 1] = py;
            lp.deformedPositions[vi] = px;
            lp.deformedPositions[vi + 1] = py;
            lp.uvs[vi] = deformU;
            lp.uvs[vi + 1] = deformV;
            lp.texUvs[vi] = tu;
            lp.texUvs[vi + 1] = tv;
            allInitPos[vPosOff] = px;
            allInitPos[vPosOff + 1] = py;
            allInitUvs[vPosOff] = tu;
            allInitUvs[vPosOff + 1] = tv;
            vPosOff += 2;
            vi += 2;
          }
        }

        const size_t partIdxCount = static_cast<size_t>(lp.rows * lp.cols * 6);
        const size_t partWireCount = static_cast<size_t>(lp.rows * lp.cols * 10);
        lp.startIndexLocation = static_cast<UINT>(allIndices.size());
        lp.startWireIndexLocation = static_cast<UINT>(allWireIndices.size());
        lp.indexCount = static_cast<UINT>(partIdxCount);
        lp.wireIndexCount = static_cast<UINT>(partWireCount);
        allIndices.resize(allIndices.size() + partIdxCount);
        allWireIndices.resize(allWireIndices.size() + partWireCount);

        size_t ii = lp.startIndexLocation;
        size_t wi = lp.startWireIndexLocation;
        for (int r = 0; r < lp.rows; ++r) {
          for (int c = 0; c < lp.cols; ++c) {
            const uint32_t tl = static_cast<uint32_t>(r * (lp.cols + 1) + c);
            const uint32_t tr = tl + 1;
            const uint32_t bl = tl + static_cast<uint32_t>(lp.cols + 1);
            const uint32_t br = bl + 1;
            allIndices[ii++] = tl;
            allIndices[ii++] = bl;
            allIndices[ii++] = tr;
            allIndices[ii++] = tr;
            allIndices[ii++] = bl;
            allIndices[ii++] = br;
            allWireIndices[wi++] = tl; allWireIndices[wi++] = tr;
            allWireIndices[wi++] = tr; allWireIndices[wi++] = br;
            allWireIndices[wi++] = br; allWireIndices[wi++] = bl;
            allWireIndices[wi++] = bl; allWireIndices[wi++] = tl;
            allWireIndices[wi++] = tr; allWireIndices[wi++] = bl;
          }
        }
      }

      partIndexById_[meta.id] = parts_.size();
      parts_.push_back(std::move(lp));
    }

    // Drain D3D11 upload staging queue per chunk (<= 256 MB) so PrivateMemory/WS never balloon!
    FlushAndSyncGpu(true);
    batchStart = batchEnd;
  }

  // Dual-stream unified vertex buffers: Stream 0 = DYNAMIC float2 pos (halves PCIe upload!), Stream 1 = IMMUTABLE float2 uv.
  totalVertices_ = allInitPos.size() >> 1;
  sharedStagingPos_ = std::move(allInitPos);
  sharedVbDirty_ = true;
  if (!sharedStagingPos_.empty() && !allIndices.empty()) {
    D3D11_BUFFER_DESC pbd = {};
    pbd.ByteWidth = static_cast<UINT>(sharedStagingPos_.size() * sizeof(float));
    pbd.Usage = D3D11_USAGE_DYNAMIC;
    pbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    pbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    D3D11_SUBRESOURCE_DATA initP = {sharedStagingPos_.data(), 0, 0};
    if (FAILED(device_->CreateBuffer(&pbd, &initP, &sharedPosBuffer_))) {
      ReleaseParts();
      return false;
    }

    D3D11_BUFFER_DESC ubd = {};
    ubd.ByteWidth = static_cast<UINT>(allInitUvs.size() * sizeof(float));
    ubd.Usage = D3D11_USAGE_IMMUTABLE;
    ubd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA initU = {allInitUvs.data(), 0, 0};
    if (FAILED(device_->CreateBuffer(&ubd, &initU, &sharedUvBuffer_))) {
      ReleaseParts();
      return false;
    }

    D3D11_BUFFER_DESC ibd = {};
    ibd.ByteWidth = static_cast<UINT>(allIndices.size() * sizeof(uint32_t));
    ibd.Usage = D3D11_USAGE_IMMUTABLE;
    ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA initI = {allIndices.data(), 0, 0};
    if (FAILED(device_->CreateBuffer(&ibd, &initI, &sharedIndexBuffer_))) {
      ReleaseParts();
      return false;
    }

    ibd.ByteWidth = static_cast<UINT>(allWireIndices.size() * sizeof(uint32_t));
    initI.pSysMem = allWireIndices.data();
    if (FAILED(device_->CreateBuffer(&ibd, &initI, &sharedWireIndexBuffer_))) {
      ReleaseParts();
      return false;
    }
  }

  physicsCfg_ = manifest_.physics.defaults;
  physics_.ConfigureFromSpec(manifest_.physics);
  physics_.Reset();
  skeleton_.Configure(manifest_.skeleton);
  lastSkeletonPoseVersion_ = 0;
  BuildDerivedCaches();
  BindSkeletonToParts();
  if (v2PackageActive_) {
    v2Graph_.BindEnginePartIndices(partIndexById_);
  }
  BuildCoMovingBakedStacks();
  modelLoaded_ = true;
  return true;
}

void LangRigEngine::ReleaseBakedStacks(bool reloadEvictedTextures) {
  for (auto& st : bakedStacks_) {
    if (st.evictedMemberVramBytes > 0) {
      vramEstimateBytes_ += st.evictedMemberVramBytes;
      st.evictedMemberVramBytes = 0;
    }
    if (reloadEvictedTextures) {
      for (size_t m : st.memberIndices) {
        if (m < parts_.size()) {
          EnsurePartTextureLoaded(parts_[m]);
        }
      }
    }
  }
  for (auto& p : parts_) {
    p.bakedStackIndex = -1;
  }
  bakedStacks_.clear();
  bakedStackCount_ = 0;
  bakedPartCount_ = 0;
  savedVramBakeBytes_ = 0;
  anyBakedStackDirty_ = false;
}

bool LangRigEngine::EnsurePartTextureLoaded(LoadedPart& part) {
  if (part.texture.srv && part.texture.texture) return true;
  if (!device_ || !context_ || part.texPath.empty()) return false;
  ComPtr<IWICImagingFactory> wicFactory;
  if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wicFactory))) ||
      !wicFactory) {
    return false;
  }
  qitide::DecodedPremulImage img;
  if (!qitide::DecodePremultipliedImageWic(wicFactory.Get(), part.texPath, part.maxTexEdge, false, img)) {
    return false;
  }
  const bool ok = qitide::UploadPremultipliedTextureD3D11(device_, context_, img, part.texture);
  img.pixels.clear();
  img.pixels.shrink_to_fit();
  return ok;
}

void LangRigEngine::MarkPartBakedStackDirty(size_t partIdx) {
  if (partIdx >= parts_.size()) return;
  const int sIdx = parts_[partIdx].bakedStackIndex;
  if (sIdx < 0 || static_cast<size_t>(sIdx) >= bakedStacks_.size()) return;
  auto& st = bakedStacks_[static_cast<size_t>(sIdx)];
  st.dirty = true;
  st.keepMemberTextures = true;
  anyBakedStackDirty_ = true;
}

bool LangRigEngine::BakeCoMovingStack(CoMovingBakedStack& stack, bool evictMemberTextures) {
  if (!device_ || !context_ || !vs_ || !ps_ || !psBlend_ || !bakeQuadVb_ || stack.memberIndices.size() < 2) {
    stack.active = false;
    return false;
  }
  auto& base = parts_[stack.basePartIndex];
  if (base.meta.blendMode != LayerBlendMode::Normal) {
    // Base layer changed to a non-normal blend mode against layers below the stack -> render live!
    for (size_t m : stack.memberIndices) EnsurePartTextureLoaded(parts_[m]);
    if (stack.evictedMemberVramBytes > 0) {
      vramEstimateBytes_ += stack.evictedMemberVramBytes;
      savedVramBakeBytes_ = (savedVramBakeBytes_ >= stack.evictedMemberVramBytes)
                                ? (savedVramBakeBytes_ - stack.evictedMemberVramBytes)
                                : 0;
      stack.evictedMemberVramBytes = 0;
    }
    stack.active = false;
    stack.dirty = false;
    return false;
  }

  for (size_t m : stack.memberIndices) {
    if (!EnsurePartTextureLoaded(parts_[m])) {
      stack.active = false;
      stack.dirty = false;
      return false;
    }
  }

  const uint32_t bw = std::max(1u, base.texture.width);
  const uint32_t bh = std::max(1u, base.texture.height);
  if (!stack.bakedTex || !stack.bakedRtv || !stack.bakedSrv || stack.texW != bw || stack.texH != bh) {
    stack.bakedSrv.Reset();
    stack.bakedRtv.Reset();
    stack.bakedTex.Reset();
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = bw;
    td.Height = bh;
    td.MipLevels = 0;  // Full mip chain via GenerateMips for crisp downsampling at any zoom!
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &stack.bakedTex))) return false;

    D3D11_RENDER_TARGET_VIEW_DESC rtvd = {};
    rtvd.Format = td.Format;
    rtvd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    rtvd.Texture2D.MipSlice = 0;
    if (FAILED(device_->CreateRenderTargetView(stack.bakedTex.Get(), &rtvd, &stack.bakedRtv))) return false;
    if (FAILED(device_->CreateShaderResourceView(stack.bakedTex.Get(), nullptr, &stack.bakedSrv))) return false;
    stack.texW = bw;
    stack.texH = bh;
    stack.bakeRect = base.texRect;
  }

  auto isAdditiveLightenMode = [](LayerBlendMode bm) -> bool {
    switch (bm) {
      case LayerBlendMode::Lighten:
      case LayerBlendMode::Screen:
      case LayerBlendMode::ColorDodge:
      case LayerBlendMode::LinearDodge:
      case LayerBlendMode::LighterColor:
      case LayerBlendMode::Glow:
        return true;
      default:
        return false;
    }
  };

  // Lazy temporary mip-0 backdrop texture if any visible member uses programmable blend or SrcAtop clipping
  bool needTempBackdrop = false;
  for (size_t k = 1; k < stack.memberIndices.size(); ++k) {
    const auto& mem = parts_[stack.memberIndices[k]];
    const bool clipped = (mem.clipByIndex == static_cast<int>(stack.basePartIndex));
    if (mem.meta.visible && mem.meta.opacity > 0.002f &&
        (clipped || (mem.meta.blendMode != LayerBlendMode::Normal && mem.meta.blendMode != LayerBlendMode::Screen))) {
      needTempBackdrop = true;
      break;
    }
  }
  ComPtr<ID3D11Texture2D> tmpBdTex;
  ComPtr<ID3D11ShaderResourceView> tmpBdSrv;
  if (needTempBackdrop) {
    D3D11_TEXTURE2D_DESC btd = {};
    btd.Width = bw;
    btd.Height = bh;
    btd.MipLevels = 1;
    btd.ArraySize = 1;
    btd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    btd.SampleDesc.Count = 1;
    btd.Usage = D3D11_USAGE_DEFAULT;
    btd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device_->CreateTexture2D(&btd, nullptr, &tmpBdTex)) ||
        FAILED(device_->CreateShaderResourceView(tmpBdTex.Get(), nullptr, &tmpBdSrv))) {
      return false;
    }
  }

  ID3D11ShaderResourceView* nullSrvs[3] = {nullptr, nullptr, nullptr};
  context_->PSSetShaderResources(0, 3, nullSrvs);
  ID3D11RenderTargetView* rtv = stack.bakedRtv.Get();
  context_->OMSetRenderTargets(1, &rtv, nullptr);
  const float zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  context_->ClearRenderTargetView(rtv, zero);

  D3D11_VIEWPORT vp = {0.0f, 0.0f, static_cast<float>(bw), static_cast<float>(bh), 0.0f, 1.0f};
  context_->RSSetViewports(1, &vp);
  context_->RSSetState(rastState_.Get());
  context_->OMSetDepthStencilState(dsDisabled_.Get(), 0);
  context_->IASetInputLayout(inputLayout_.Get());
  ID3D11Buffer* vbPtrs[2] = {bakeQuadVb_.Get(), bakeQuadVb_.Get()};
  UINT strides[2] = {sizeof(SharedMeshVertex), sizeof(SharedMeshVertex)};
  UINT offsets[2] = {0, sizeof(float) * 2};
  context_->IASetVertexBuffers(0, 2, vbPtrs, strides, offsets);
  context_->IASetIndexBuffer(nullptr, DXGI_FORMAT_R32_UINT, 0);
  context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  context_->VSSetShader(vs_.Get(), nullptr, 0);
  ID3D11Buffer* vsCbPtr = vsCb_.Get();
  ID3D11Buffer* psCbPtr = psCb_.Get();
  context_->VSSetConstantBuffers(0, 1, &vsCbPtr);
  context_->PSSetConstantBuffers(1, 1, &psCbPtr);
  ID3D11SamplerState* samp = samplerLinear_.Get();
  context_->PSSetSamplers(0, 1, &samp);

  // 1:1 pixel-locked projection of stack.bakeRect onto [0..bw] x [0..bh]
  {
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (SUCCEEDED(context_->Map(vsCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
      VSConstants cb = {};
      cb.canvasSize[0] = std::max(1.0f, stack.bakeRect.w);
      cb.canvasSize[1] = std::max(1.0f, stack.bakeRect.h);
      cb.viewportSize[0] = cb.canvasSize[0];
      cb.viewportSize[1] = cb.canvasSize[1];
      cb.pan[0] = 0.0f;
      cb.pan[1] = 0.0f;
      cb.offsetPx[0] = -stack.bakeRect.x;
      cb.offsetPx[1] = -stack.bakeRect.y;
      cb.zoom = 1.0f;
      std::memcpy(mapped.pData, &cb, sizeof(cb));
      context_->Unmap(vsCb_.Get(), 0);
    }
  }

  const float bf[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  bool anyVis = false;
  const bool baseVisForClip = base.meta.visible && base.meta.opacity > 0.01f;

  for (size_t k = 0; k < stack.memberIndices.size(); ++k) {
    const size_t mIdx = stack.memberIndices[k];
    auto& mem = parts_[mIdx];
    if (!mem.meta.visible || mem.meta.opacity <= 0.002f) continue;
    const bool clippedToBase = (k > 0 && mem.clipByIndex == static_cast<int>(stack.basePartIndex));
    if (clippedToBase && !baseVisForClip) continue;

    // Write member's exact texRect quad (6 verts = 2 tris)
    {
      D3D11_MAPPED_SUBRESOURCE mapped = {};
      if (SUCCEEDED(context_->Map(bakeQuadVb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        const float x0 = mem.texRect.x;
        const float y0 = mem.texRect.y;
        const float x1 = mem.texRect.x + mem.texRect.w;
        const float y1 = mem.texRect.y + mem.texRect.h;
        const SharedMeshVertex q[6] = {
            {x0, y0, 0.0f, 0.0f}, {x1, y0, 1.0f, 0.0f}, {x0, y1, 0.0f, 1.0f},
            {x1, y0, 1.0f, 0.0f}, {x1, y1, 1.0f, 1.0f}, {x0, y1, 0.0f, 1.0f},
        };
        std::memcpy(mapped.pData, q, sizeof(q));
        context_->Unmap(bakeQuadVb_.Get(), 0);
      }
    }

    const auto bm = mem.meta.blendMode;
    // Use exact Photoshop SrcAtop (mode=6) for clipped layers and darkening/contrast/color blends inside the group
    // so semi-transparent AA feather edges never emit bright unblended tint halos or bloat alpha.
    const bool useAtop = (k > 0) && (clippedToBase || (bm != LayerBlendMode::Normal && !isAdditiveLightenMode(bm)));
    const bool useProgrammable = useAtop || (bm != LayerBlendMode::Normal && bm != LayerBlendMode::Screen);
    {
      D3D11_MAPPED_SUBRESOURCE mapped = {};
      if (SUCCEEDED(context_->Map(psCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        PSConstants cb = {};
        cb.opacity = mem.meta.opacity;
        cb.alphaCutoff = 0.32f;
        cb.useClip = clippedToBase ? 1.0f : 0.0f;
        cb.mode = useAtop ? 6 : 0;
        cb.blendMode = useProgrammable ? static_cast<int>(bm) : 0;
        std::memcpy(mapped.pData, &cb, sizeof(cb));
        context_->Unmap(psCb_.Get(), 0);
      }
    }

    ID3D11ShaderResourceView* srvs[3] = {
        mem.texture.srv.Get(),
        clippedToBase ? base.texture.srv.Get() : nullptr,
        nullptr,
    };

    if (useProgrammable && tmpBdTex && tmpBdSrv) {
      context_->PSSetShaderResources(0, 3, nullSrvs);
      context_->CopySubresourceRegion(tmpBdTex.Get(), 0, 0, 0, 0, stack.bakedTex.Get(), 0, nullptr);
      srvs[2] = tmpBdSrv.Get();
      context_->PSSetShader(psBlend_.Get(), nullptr, 0);
      context_->OMSetBlendState(blendReplace_.Get(), bf, 0xFFFFFFFF);
    } else if (bm == LayerBlendMode::Screen && blendScreen_) {
      context_->PSSetShader(ps_.Get(), nullptr, 0);
      context_->OMSetBlendState(blendScreen_.Get(), bf, 0xFFFFFFFF);
    } else {
      context_->PSSetShader(ps_.Get(), nullptr, 0);
      context_->OMSetBlendState(blendPremul_.Get(), bf, 0xFFFFFFFF);
    }

    context_->PSSetShaderResources(0, 3, srvs);
    context_->Draw(6, 0);
    context_->PSSetShaderResources(0, 3, nullSrvs);
    anyVis = true;
  }

  ID3D11RenderTargetView* nullRtv = nullptr;
  context_->OMSetRenderTargets(1, &nullRtv, nullptr);
  context_->GenerateMips(stack.bakedSrv.Get());

  // Invalidate cached VS/PS state so main render loop re-uploads cleanly
  vsCbValid_ = false;
  psCbValid_ = false;
  lastBoundSrv0_ = nullptr;

  stack.hasVisibleMember = anyVis;
  stack.active = true;
  stack.dirty = false;

  // Immediately evict individual source textures on initial bake to slash 4K GPU VRAM by ~65-80%!
  if (evictMemberTextures && !stack.keepMemberTextures) {
    uint64_t memberBytes = 0;
    for (size_t m : stack.memberIndices) {
      auto& mp = parts_[m];
      if (mp.texture.texture) {
        memberBytes += (static_cast<uint64_t>(mp.texture.width) * mp.texture.height * 4ull * 4ull) / 3ull;
        mp.texture.srv.Reset();
        mp.texture.texture.Reset();
      }
    }
    const uint64_t bakedBytes = (static_cast<uint64_t>(bw) * bh * 4ull * 4ull) / 3ull;
    const uint64_t netSaved = (memberBytes > bakedBytes) ? (memberBytes - bakedBytes) : 0;
    stack.evictedMemberVramBytes = netSaved;
    if (vramEstimateBytes_ >= netSaved) vramEstimateBytes_ -= netSaved;
    savedVramBakeBytes_ += netSaved;
  }
  return true;
}

void LangRigEngine::BuildCoMovingBakedStacks() {
  ReleaseBakedStacks(/*reloadEvictedTextures=*/true);
  if (!viewCfg_.bakeCoMovingStacks || !device_ || !context_ || parts_.size() < 2) return;

  auto isRoleBakeEligible = [](PartRole r) -> bool {
    switch (r) {
      case PartRole::FACE_BASE:
      case PartRole::BLUSH:
      case PartRole::NOSE:
      case PartRole::NECK_SHADOW:
      case PartRole::HAIR_BANGS:
      case PartRole::EYE_SCLERA:
      case PartRole::EYE_IRIS:
      case PartRole::EYE_PUPIL:
      case PartRole::EYE_HIGHLIGHT_MAIN:
      case PartRole::EYE_HIGHLIGHT_SUB:
      case PartRole::EYE_STARRY:
      case PartRole::EYE_LASHES_UPPER:
      case PartRole::EYE_LASHES_LOWER:
      case PartRole::EYE_CREASE:
      case PartRole::EYE_CLOSED:
      case PartRole::EYE_GENERIC:
      case PartRole::BROW:
      case PartRole::MOUTH_CLOSED:
      case PartRole::MOUTH_POUT:
      case PartRole::MOUTH_CAVITY:
      case PartRole::MOUTH_TEETH:
      case PartRole::MOUTH_TONGUE:
      case PartRole::MOUTH_TONGUE_OUT:
      case PartRole::MOUTH_GENERIC:
      case PartRole::BUTTERFLY:
      case PartRole::CAT_EAR:
        return false;
      default:
        return true;
    }
  };

  auto canPartJoin = [&](const LoadedPart& p) -> bool {
    if (!isRoleBakeEligible(p.role)) return false;
    if (p.meta.zShiftByAngleX.has_value() || p.meta.angleOpacity.has_value() || p.meta.grip.has_value()) return false;
    if (p.isGlowOverlay || p.isIrisGlow || p.isTailGlow || p.hasPairedGlowOverlay) return false;
    if (p.hasLbsSkinning || p.rigidBoneIndex >= 0 || !p.meta.slot.empty() || p.isCustomMesh) return false;
    if (p.alpha.valid()) return false;
    return true;
  };

  // Find parts referenced by clipBy or grip from OTHER parts so non-base members are never externally depended on
  std::vector<int> externalRefCount(parts_.size(), 0);
  for (size_t i = 0; i < parts_.size(); ++i) {
    if (parts_[i].gripTargetIndex >= 0) {
      externalRefCount[static_cast<size_t>(parts_[i].gripTargetIndex)]++;
    }
  }

  auto isRectContained = [](const PartRect& inner, const PartRect& outer, float tol) -> bool {
    return inner.x >= outer.x - tol &&
           inner.y >= outer.y - tol &&
           (inner.x + inner.w) <= (outer.x + outer.w) + tol &&
           (inner.y + inner.h) <= (outer.y + outer.h) + tol;
  };

  bool bakedAny = false;
  size_t i = 0;
  while (i < parts_.size()) {
    auto& base = parts_[i];
    if (!canPartJoin(base) || base.meta.blendMode != LayerBlendMode::Normal || base.clipByIndex >= 0 ||
        !base.texture.srv) {
      ++i;
      continue;
    }

    std::vector<size_t> group = {i};
    size_t j = i + 1;
    while (j < parts_.size()) {
      auto& mem = parts_[j];
      if (!canPartJoin(mem) || !mem.texture.srv) break;
      if (externalRefCount[j] > 0) break;
      if (mem.clipByIndex >= 0 && mem.clipByIndex != static_cast<int>(i)) break;
      // Check if any OTHER part outside [i..j] clips to mem
      bool memIsClipTarget = false;
      for (size_t k = 0; k < parts_.size(); ++k) {
        if (parts_[k].clipByIndex == static_cast<int>(j)) {
          memIsClipTarget = true;
          break;
        }
      }
      if (memIsClipTarget) break;

      // Exact co-moving deformation invariance check
      if (mem.role != base.role ||
          mem.meta.group != base.meta.group ||
          std::fabs(mem.sideSign - base.sideSign) > 1e-4f ||
          mem.bustMode != base.bustMode ||
          std::fabs(mem.rootX - base.rootX) > 0.5f ||
          std::fabs(mem.rootY - base.rootY) > 0.5f ||
          std::fabs(mem.meta.physicsScale - base.meta.physicsScale) > 1e-4f ||
          mem.head9AxisPartGrid != nullptr || base.head9AxisPartGrid != nullptr ||
          mem.head9AxisGroupIndex != base.head9AxisGroupIndex) {
        break;
      }
      if (mem.bustMode == BustMode::RIGID &&
          (std::fabs(mem.bustAnchorX - base.bustAnchorX) > 0.5f ||
           std::fabs(mem.bustAnchorY - base.bustAnchorY) > 0.5f)) {
        break;
      }
      // Spatial containment: clipped children are strictly inside base, unclipped children must fit base.texRect
      if (mem.clipByIndex < 0 && !isRectContained(mem.texRect, base.texRect, 1.5f)) {
        break;
      }
      group.push_back(j);
      ++j;
    }

    if (group.size() >= 2) {
      // Harmonize strand hashPhase within the co-moving stack so shadows never lag behind their base layer
      for (size_t k = 1; k < group.size(); ++k) {
        parts_[group[k]].hashPhase = base.hashPhase;
      }
      const int stackIdx = static_cast<int>(bakedStacks_.size());
      CoMovingBakedStack st;
      st.basePartIndex = i;
      st.memberIndices = group;
      if (BakeCoMovingStack(st, /*evictMemberTextures=*/true)) {
        for (size_t m : group) {
          parts_[m].bakedStackIndex = stackIdx;
        }
        bakedPartCount_ += static_cast<uint32_t>(group.size());
        bakedStacks_.push_back(std::move(st));
        bakedAny = true;
      }
      i = j;
    } else {
      ++i;
    }
  }

  bakedStackCount_ = static_cast<uint32_t>(bakedStacks_.size());
  if (bakedAny && context_) {
    // Reclaim evicted source textures immediately on WDDM right after baking!
    context_->ClearState();
    FlushAndSyncGpu(true);
    TrimDxgiDevice();
  }
  InvalidateAllStaticBands(false);
  forceFullDeform_ = true;
}

void LangRigEngine::EnsureBakedStacksUpToDate() {
  if (!anyBakedStackDirty_) return;
  anyBakedStackDirty_ = false;
  for (auto& st : bakedStacks_) {
    if (!st.dirty) continue;
    BakeCoMovingStack(st, /*evictMemberTextures=*/false);
  }
}

void LangRigEngine::BuildDerivedCaches() {
  allBangsIndices_.clear();
  exactBangsIndex_ = -1;
  lashThroughIndices_.clear();
  browIndices_.clear();
  mouthCavityIndices_.clear();
  mouthTongueIndices_.clear();
  mouthTongueOutIndices_.clear();
  head9AxisGroups_.clear();
  hasBoundHead9AxisGrids_ = false;
  hasDynamicZShift_ = false;
  hasIndependentPupilsL_ = false;
  hasIndependentPupilsR_ = false;
  faceBaseIndex_ = -1;
  eyeLScleraIndex_ = -1;
  eyeRScleraIndex_ = -1;
  hasDedicatedBlush_ = (partIndexById_.count("blush_L") > 0 || partIndexById_.count("blush_R") > 0);
  hasEarRole_ = false;
  for (const auto& p : parts_) {
    if (p.role == PartRole::EAR) {
      hasEarRole_ = true;
      break;
    }
  }
  if (auto it = partIndexById_.find("face_base"); it != partIndexById_.end()) {
    faceBaseIndex_ = static_cast<int>(it->second);
  }
  if (auto it = partIndexById_.find("eye_L_sclera"); it != partIndexById_.end()) {
    eyeLScleraIndex_ = static_cast<int>(it->second);
  }
  if (auto it = partIndexById_.find("eye_R_sclera"); it != partIndexById_.end()) {
    eyeRScleraIndex_ = static_cast<int>(it->second);
  }

  for (size_t i = 0; i < parts_.size(); ++i) {
    auto& p = parts_[i];
    p.head9AxisPartGrid = nullptr;
    p.head9AxisGroupIndex = -1;
    p.clipByIndex = -1;
    p.gripTargetIndex = -1;
    p.hasPairedGlowOverlay = false;
    if (!p.meta.clipBy.empty()) {
      auto cit = partIndexById_.find(p.meta.clipBy);
      if (cit != partIndexById_.end()) p.clipByIndex = static_cast<int>(cit->second);
    }
    if (p.meta.grip.has_value()) {
      auto git = partIndexById_.find(p.meta.grip->part);
      if (git != partIndexById_.end()) p.gripTargetIndex = static_cast<int>(git->second);
    }
    if (p.role == PartRole::CAT_EAR) {
      auto glIt = partIndexById_.find(p.meta.id + "_glow");
      if (glIt != partIndexById_.end() && parts_[glIt->second].isGlowOverlay) {
        p.hasPairedGlowOverlay = true;
      }
    }
    if (manifest_.head9Axis.present && IsHead9AxisEligiblePart(p.meta)) {
      auto it = manifest_.head9Axis.parts.find(p.meta.id);
      if (it != manifest_.head9Axis.parts.end()) {
        p.head9AxisPartGrid = &it->second;
        hasBoundHead9AxisGrids_ = true;
      }
    }
    if (p.role == PartRole::HAIR_BANGS) {
      allBangsIndices_.push_back(i);
      if (p.meta.id == "hair_bangs") exactBangsIndex_ = static_cast<int>(i);
    }
    if (p.meta.overBangs &&
        (p.role == PartRole::EYE_LASHES_UPPER || p.role == PartRole::EYE_CREASE || p.role == PartRole::EYE_CLOSED)) {
      lashThroughIndices_.push_back(i);
    }
    if (p.meta.overBangs && p.role == PartRole::BROW) {
      browIndices_.push_back(i);
    }
    if (p.role == PartRole::MOUTH_CAVITY && !IsCavityTonguePartId(p.meta.id)) {
      mouthCavityIndices_.push_back(i);
    }
    if (p.role == PartRole::MOUTH_TONGUE || IsCavityTonguePartId(p.meta.id)) {
      mouthTongueIndices_.push_back(i);
    }
    if (p.role == PartRole::MOUTH_TONGUE_OUT) {
      mouthTongueOutIndices_.push_back(i);
    }
    if (p.role == PartRole::EYE_PUPIL) {
      if (p.sideSign > 0.0f) hasIndependentPupilsL_ = true;
      if (p.sideSign < 0.0f) hasIndependentPupilsR_ = true;
    }
    if (p.meta.zShiftByAngleX.has_value()) {
      hasDynamicZShift_ = true;
    }
  }

  if (manifest_.head9Axis.present) {
    for (const auto& gd : manifest_.head9Axis.groups) {
      std::vector<size_t> bound;
      for (size_t i = 0; i < parts_.size(); ++i) {
        const auto& p = parts_[i];
        if (p.meta.group != gd.group || !IsHead9AxisEligiblePart(p.meta)) continue;
        if (std::find(gd.exclude.begin(), gd.exclude.end(), p.meta.id) != gd.exclude.end()) continue;
        bound.push_back(i);
      }
      if (bound.empty()) continue;
      PartRect bounds;
      if (gd.bounds.has_value()) {
        bounds = *gd.bounds;
      } else {
        float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
        for (size_t bi : bound) {
          const auto& b = parts_[bi].meta.bounds;
          minX = std::min(minX, b.x);
          minY = std::min(minY, b.y);
          maxX = std::max(maxX, b.x + b.w);
          maxY = std::max(maxY, b.y + b.h);
        }
        bounds = {minX, minY, std::max(1.0f, maxX - minX), std::max(1.0f, maxY - minY)};
      }
      const int gIdx = static_cast<int>(head9AxisGroups_.size());
      LoadedHead9AxisGroup lg;
      lg.group = gd.group;
      lg.bounds = bounds;
      lg.invW = 1.0f / std::max(1e-6f, bounds.w);
      lg.invH = 1.0f / std::max(1e-6f, bounds.h);
      lg.gridSet = gd.gridSet;
      head9AxisGroups_.push_back(std::move(lg));
      for (size_t bi : bound) parts_[bi].head9AxisGroupIndex = gIdx;
      hasBoundHead9AxisGrids_ = true;
    }
  }

  hasNoseRest_ = false;
  auto noseIt = partIndexById_.find("nose");
  if (noseIt != partIndexById_.end()) {
    const auto& nb = parts_[noseIt->second].meta.bounds;
    noseRestX_ = nb.x + nb.w * 0.5f;
    noseRestY_ = nb.y + nb.h * 0.6f;
    hasNoseRest_ = true;
  }

  expressionFrame_ = BuildExpressionFrame(manifest_);
  ComputeUnifiedAnchors();
  if (manifest_.render.mouthLine) MeasureMouthLines();
  BuildJawCache();
  BuildLidCaches();
  BuildMouthEdgeCache();
  BuildFaceProfileCache();

  // Tier 2A: Precompute fine-grained kinematic motion domain mask per part (0 MB extra VRAM!)
  // Separating BodyPose, Breath, ShoulderPitch, Cloth, Bust, Arms, Head, Eyes, Mouth, Hair, Ears, Tail
  // ensures partial updates ONLY re-deform truly affected parts (e.g. legs NEVER deform on breath/gaze,
  // torso/bust NEVER deform on horizontal yaw/eyes/mouth, and zero-delta ticks short-circuit completely!).
  constexpr uint32_t kDmBodyPose = 1u << 0;
  constexpr uint32_t kDmHead = 1u << 1;
  constexpr uint32_t kDmEyes = 1u << 2;
  constexpr uint32_t kDmMouth = 1u << 3;
  constexpr uint32_t kDmHair = 1u << 4;
  constexpr uint32_t kDmEars = 1u << 5;
  constexpr uint32_t kDmTail = 1u << 6;
  constexpr uint32_t kDmTime = 1u << 7;
  constexpr uint32_t kDmBust = 1u << 8;
  constexpr uint32_t kDmCloth = 1u << 9;
  constexpr uint32_t kDmArms = 1u << 10;
  constexpr uint32_t kDmBreath = 1u << 11;
  constexpr uint32_t kDmShoulderPitch = 1u << 12;
  constexpr uint32_t kDmLedGlow = 1u << 13;

  const float eyeSpanStatic = ClampF(
      std::hypot(manifest_.eyeLCenterX - manifest_.eyeRCenterX,
                 manifest_.eyeLCenterY - manifest_.eyeRCenterY),
      40.0f, 120.0f);
  const float staticPoseSpan =
      (manifest_.faceTurn.has_value() && manifest_.kinematics.head.skull3D) ? eyeSpanStatic : 0.0f;
  const float chestBottomY = anchors_.neckBase0Y + 4.6f * staticPoseSpan;

  for (auto& p : parts_) {
    uint32_t m = kDmBodyPose;
    if (p.role != PartRole::LOWER_BODY) m |= kDmBreath;
    if (p.bustMode != BustMode::NONE) m |= kDmBust;
    switch (p.role) {
      case PartRole::TAIL:
        m |= kDmTail;
        break;
      case PartRole::JACKET_TORSO:
      case PartRole::SKIRT_PLEATED:
      case PartRole::CLOTH_SWAY:
      case PartRole::STRAP:
      case PartRole::WAIST_RIBBON:
      case PartRole::RIBBON:
      case PartRole::HIP_POUCH:
        m |= kDmCloth;
        break;
      case PartRole::ARM_LIMB:
        m |= kDmArms | kDmCloth;
        break;
      case PartRole::BACK_HAIR_WARP:
      case PartRole::TWINTAIL:
      case PartRole::HAIR_BACK_STRAND:
      case PartRole::HAIR_SIDE:
      case PartRole::HAIR_BANGS:
      case PartRole::AHOGE:
        m |= kDmHead | kDmHair;
        break;
      case PartRole::CAT_EAR:
      case PartRole::HEAD_FIN:
      case PartRole::MAID_HEADDRESS:
      case PartRole::EAR:
      case PartRole::PROP_HEAD:
        m |= kDmHead | kDmEars | kDmHair;
        break;
      case PartRole::FACE_BASE:
      case PartRole::FACE_EXTRA:
        m |= kDmHead | kDmMouth;
        break;
      case PartRole::BLUSH:
      case PartRole::NOSE:
      case PartRole::NECK_SHADOW:
      case PartRole::GLASSES:
      case PartRole::FALLBACK_HEAD:
        m |= kDmHead;
        break;
      case PartRole::EYE_SCLERA:
      case PartRole::EYE_IRIS:
      case PartRole::EYE_PUPIL:
      case PartRole::EYE_HIGHLIGHT_MAIN:
      case PartRole::EYE_HIGHLIGHT_SUB:
      case PartRole::EYE_STARRY:
      case PartRole::EYE_LASHES_UPPER:
      case PartRole::EYE_LASHES_LOWER:
      case PartRole::EYE_CREASE:
      case PartRole::EYE_CLOSED:
      case PartRole::EYE_GENERIC:
      case PartRole::BROW:
        m |= kDmHead | kDmEyes;
        break;
      case PartRole::MOUTH_CLOSED:
      case PartRole::MOUTH_POUT:
      case PartRole::MOUTH_CAVITY:
      case PartRole::MOUTH_TEETH:
      case PartRole::MOUTH_TONGUE:
      case PartRole::MOUTH_TONGUE_OUT:
      case PartRole::MOUTH_GENERIC:
        m |= kDmHead | kDmMouth;
        break;
      case PartRole::PROP_HAND:
        m |= kDmArms | kDmCloth | kDmTime;
        break;
      case PartRole::PROP_SHOULDER:
      case PartRole::PROP_FLOAT:
      case PartRole::BUTTERFLY:
        m |= kDmHead | kDmEars | kDmTime;
        break;
      case PartRole::BODY_INNER:
        m |= kDmHead;  // Neck vertices (< collar / neckJoin) depend on head; torso uses neckOnly skip!
        break;
      case PartRole::BODY_GENERIC:
        if (p.isNeckSubPart) m |= kDmHead;
        break;
      default:
        break;
    }
    if (p.isGlowOverlay) m |= kDmLedGlow | kDmTime;
    else if (p.role == PartRole::CAT_EAR && !p.hasPairedGlowOverlay) m |= kDmLedGlow;
    if (p.isIrisGlow) m |= kDmEyes | kDmTime;
    if (p.isTailGlow) m |= kDmTail | kDmTime;
    if (p.meta.angleOpacity.has_value() || p.meta.zShiftByAngleX.has_value() ||
        p.head9AxisPartGrid != nullptr || p.head9AxisGroupIndex >= 0 || p.isBowHead) {
      m |= kDmHead;
    }
    if (staticPoseSpan > 0.0f) {
      if (p.role == PartRole::ARM_LIMB) {
        const bool isL = p.sideSign >= 0.0f;
        const float shY = isL ? (anchors_.hasArmL ? anchors_.armLRootY : p.rootY)
                              : (anchors_.hasArmR ? anchors_.armRRootY : p.rootY);
        if (shY < chestBottomY) m |= kDmShoulderPitch;
      } else if ((m & kDmHead) == 0 || p.role == PartRole::BODY_INNER || p.role == PartRole::BODY_GENERIC) {
        if (p.meta.bounds.y < chestBottomY) m |= kDmShoulderPitch;
      }
    }
    if (!p.meta.bone.empty() || !p.meta.slot.empty() || p.meta.skinning.has_value()) {
      m |= (1u << 14);
    }
    p.motionDomainMask = m;
    p.hasValidDeform = false;
    p.frameDispPx = 999.0f;
    p.attrsChangedThisFrame = true;
  }
  // Propagate motion domain mask through grip bindings (2 passes for chains)
  for (int pass = 0; pass < 2; ++pass) {
    for (auto& p : parts_) {
      if (p.gripTargetIndex >= 0 && static_cast<size_t>(p.gripTargetIndex) < parts_.size()) {
        p.motionDomainMask |= parts_[static_cast<size_t>(p.gripTargetIndex)].motionDomainMask;
      }
    }
  }
  forceFullDeform_ = true;
  hasLastDeformDomains_ = false;
  allPartsMarkedZeroDisp_ = false;
  hasLastHeadPivot_ = false;
  hasSortedDrawOrder_ = false;
  lastRenderHadDirtyView_ = true;
  RebuildPartPrecompCache();
}

void LangRigEngine::RebuildPartPrecompCache() {
  const float eyeSpan = ClampF(
      std::hypot(manifest_.eyeLCenterX - manifest_.eyeRCenterX,
                 manifest_.eyeLCenterY - manifest_.eyeRCenterY),
      40.0f, 120.0f);
  const float staticPoseSpan = (manifest_.faceTurn.has_value() && manifest_.kinematics.head.skull3D) ? eyeSpan : 0.0f;
  const float chestTopY = anchors_.neckBase0Y + 8.0f;
  const float chinStart = manifest_.kinematics.head.chinLockStartV;
  const float chinStr = manifest_.kinematics.head.chinLockStrength;
  const float chinDenom = std::max(0.05f, 1.0f - chinStart);
  const bool hasNeckJoin = manifest_.faceTurn.has_value() && manifest_.faceTurn->hasNeckJoin && staticPoseSpan > 0.0f;
  const float neckJoinX = hasNeckJoin ? manifest_.faceTurn->neckJoinX : 0.0f;
  const float neckJoinY = hasNeckJoin ? manifest_.faceTurn->neckJoinY : 0.0f;
  const float earSpan = std::max(48.0f, staticPoseSpan > 0.0f ? staticPoseSpan * 1.45f : 92.0f);

  for (auto& p : parts_) {
    p.isReferencedByOther = (p.role == PartRole::FACE_BASE || p.role == PartRole::EYE_SCLERA ||
                             p.role == PartRole::HAIR_BANGS || p.role == PartRole::MOUTH_TONGUE ||
                             p.role == PartRole::EYE_LASHES_UPPER || p.role == PartRole::BROW);
  }
  for (const auto& p : parts_) {
    if (p.gripTargetIndex >= 0 && static_cast<size_t>(p.gripTargetIndex) < parts_.size()) {
      parts_[static_cast<size_t>(p.gripTargetIndex)].isReferencedByOther = true;
    }
    if (p.clipByIndex >= 0 && static_cast<size_t>(p.clipByIndex) < parts_.size()) {
      parts_[static_cast<size_t>(p.clipByIndex)].isReferencedByOther = true;
    }
  }

  for (auto& part : parts_) {
    const size_t nVerts = part.basePositions.size() >> 1;
    part.precompVerts.resize(nVerts);
    const auto& b = part.meta.bounds;
    const bool isLeftPart = part.sideSign >= 0.0f;
    const float rootX = part.rootX;
    const float rootY = part.rootY;
    const bool hasSideParent = isLeftPart ? anchors_.hasSideHairL : anchors_.hasSideHairR;
    const float sideParentTopY = isLeftPart ? (anchors_.hasSideHairL ? anchors_.sideHairLTopY : b.y) : (anchors_.hasSideHairR ? anchors_.sideHairRTopY : b.y);
    const float sideParentH = isLeftPart ? (anchors_.hasSideHairL ? anchors_.sideHairLH : std::max(1.0f, b.h)) : (anchors_.hasSideHairR ? anchors_.sideHairRH : std::max(1.0f, b.h));
    const float armTopY = isLeftPart ? (anchors_.hasArmL ? anchors_.armLTopY : b.y) : (anchors_.hasArmR ? anchors_.armRTopY : b.y);
    const float armH = isLeftPart ? (anchors_.hasArmL ? anchors_.armLH : std::max(1.0f, b.h)) : (anchors_.hasArmR ? anchors_.armRH : std::max(1.0f, b.h));
    const float finRootX = part.role == PartRole::HEAD_FIN
                               ? (isLeftPart ? (anchors_.hasHeadFinL ? anchors_.headFinLRootX : rootX) : (anchors_.hasHeadFinR ? anchors_.headFinRRootX : rootX))
                               : rootX;
    const float finRootY = part.role == PartRole::HEAD_FIN
                               ? (isLeftPart ? (anchors_.hasHeadFinL ? anchors_.headFinLRootY : rootY) : (anchors_.hasHeadFinR ? anchors_.headFinRRootY : rootY))
                               : rootY;
    const auto& tailSpine = anchors_.tailSpine;
    const bool needNeckJoin = hasNeckJoin && (part.role == PartRole::BODY_INNER || part.role == PartRole::NECK_SHADOW || part.role == PartRole::FACE_BASE);

    for (size_t vi = 0; vi < nVerts; ++vi) {
      const float bx0 = part.basePositions[vi * 2];
      const float by0 = part.basePositions[vi * 2 + 1];
      const float u = part.uvs[vi * 2];
      const float v = part.uvs[vi * 2 + 1];
      LoadedPart::PrecompVert pv;

      if (needNeckJoin) {
        const float d = std::hypot((bx0 - neckJoinX) * 0.76f, by0 - neckJoinY) / staticPoseSpan;
        if (d < 1.22f) {
          const float t = Clamp01((1.22f - d) / 0.88f);
          pv.neckJoinW = t * t * (3.0f - 2.0f * t);
        }
      }

      switch (part.role) {
        case PartRole::BODY_INNER:
          pv.w1 = std::sin(Clamp01((by0 - chestTopY) / 240.0f) * kPi);
          if (hasNeckJoin) {
            pv.w2 = Clamp01((std::fabs(bx0 - anchors_.neckBase0X) / staticPoseSpan - 0.65f) / 1.15f);
          }
          break;
        case PartRole::BODY_GENERIC:
          pv.w1 = std::sin(Clamp01(v) * kPi);
          break;
        case PartRole::JACKET_TORSO:
          pv.w1 = v * std::sqrt(std::max(0.0f, v));
          break;
        case PartRole::CLOTH_SWAY:
          pv.w1 = std::sin(v * kPi * 0.85f);
          pv.w2 = v * std::sqrt(std::max(0.0f, v));
          break;
        case PartRole::STRAP:
          pv.w1 = std::pow(std::max(0.0f, v), 1.55f);
          break;
        case PartRole::HIP_POUCH:
          pv.w1 = std::min(1.0f, v / 0.42f);
          pv.w2 = std::pow(std::max(0.0f, (v - 0.32f) / 0.68f), 1.45f);
          break;
        case PartRole::WAIST_RIBBON:
          pv.w1 = std::sin(v * kPi * 0.85f);
          pv.w2 = std::pow(std::max(0.0f, (v - 0.16f) / 0.84f), 1.45f);
          break;
        case PartRole::RIBBON:
          pv.w1 = std::sin(v * kPi);
          pv.w2 = std::pow(std::max(0.0f, v), 1.35f);
          break;
        case PartRole::TAIL: {
          const float proj = (bx0 - tailSpine.rootX) * tailSpine.dirX + (by0 - tailSpine.rootY) * tailSpine.dirY;
          const float s = Clamp01(proj / tailSpine.maxProj);
          pv.w1 = std::sin(s * kPi * 1.15f);
          pv.w2 = std::pow(s, 1.55f);
          pv.extra = s;
          pv.extra2 = std::sin(s * kPi * 1.75f);
          pv.extra3 = std::cos(s * kPi * 1.75f);
          break;
        }
        case PartRole::ARM_LIMB: {
          const float armV = Clamp01((by0 - armTopY) / armH);
          pv.w1 = std::pow(armV, 1.65f);
          break;
        }
        case PartRole::TWINTAIL:
          pv.w1 = std::sin(v * kPi * 0.9f);
          pv.w2 = std::pow(std::max(0.0f, v), 1.65f);
          break;
        case PartRole::BACK_HAIR_WARP:
          pv.hairRootW = ComputeHairRootWeight(anchors_.hairRoots, by0, v);
          break;
        case PartRole::HAIR_BACK_STRAND: {
          const float gv = anchors_.hasBackHairBounds ? Clamp01((by0 - anchors_.backHairTopY) / anchors_.backHairH) : v;
          pv.w1 = std::sin(gv * kPi * 0.88f);
          pv.w2 = std::pow(gv, 1.6f);
          pv.hairRootW = ComputeHairRootWeight(anchors_.hairRoots, by0, gv);
          break;
        }
        case PartRole::HAIR_SIDE: {
          const float gv = Clamp01((by0 - sideParentTopY) / sideParentH);
          pv.w1 = std::sin(gv * kPi * 0.85f);
          pv.w2 = std::pow(gv, 1.75f);
          pv.hairRootW = ComputeHairRootWeight(anchors_.hairRoots, by0, hasSideParent ? gv : 0.0f);
          break;
        }
        case PartRole::HAIR_BANGS: {
          const float gv = anchors_.hasBangsBounds ? Clamp01((by0 - anchors_.bangsTopY) / anchors_.bangsH) : v;
          pv.w2 = std::pow(std::max(0.0f, (gv - 0.18f) / 0.82f), 1.65f);
          pv.hairRootW = ComputeHairRootWeight(anchors_.hairRoots, by0, gv);
          break;
        }
        case PartRole::CAT_EAR:
        case PartRole::HEAD_FIN:
          pv.w2 = std::min(1.25f, std::hypot(bx0 - finRootX, by0 - finRootY) / earSpan);
          break;
        case PartRole::MAID_HEADDRESS:
          pv.w1 = std::pow(std::fabs(u - 0.5f) * 2.0f, 1.4f);
          break;
        case PartRole::FACE_BASE:
          pv.w1 = 1.0f - std::pow(std::max(0.0f, (v - chinStart) / chinDenom), 1.5f) * chinStr;
          break;
        case PartRole::NECK_SHADOW:
          pv.extra = JawYAt(bx0);
          break;
        case PartRole::EYE_LASHES_UPPER:
          pv.w1 = isLeftPart ? std::pow(u, 2.2f) : std::pow(1.0f - u, 2.2f);
          pv.w2 = EvalBezierPath1D(u, 0.55f, 1.12f, 1.12f, 0.55f);
          pv.extra = EvalBezierPath1D(u, 0.15f, -0.45f, -0.45f, 0.15f);
          pv.hairRootW = LidYAt(isLeftPart, bx0, false);
          pv.extra2 = LidYAt(isLeftPart, bx0, true);
          pv.extra3 = std::max(0.0f, 1.0f - LidOutside(isLeftPart, bx0) / 10.0f);
          break;
        case PartRole::EYE_LASHES_LOWER:
          pv.w1 = EvalBezierPath1D(u, 0.1f, 1.0f, 1.0f, 0.1f);
          pv.hairRootW = LidYAt(isLeftPart, bx0, true);
          pv.extra3 = std::max(0.0f, 1.0f - LidOutside(isLeftPart, bx0) / 10.0f);
          break;
        case PartRole::EYE_CREASE:
          pv.w1 = EvalBezierPath1D(u, 0.5f, 1.08f, 1.08f, 0.5f);
          break;
        case PartRole::EYE_CLOSED:
          pv.w1 = EvalBezierPath1D(u, 0.1f, 1.1f, 1.1f, 0.1f);
          break;
        case PartRole::BROW:
          pv.w1 = EvalBezierPath1D(u, -0.3f, 1.0f, 1.0f, -0.3f);
          break;
        default:
          break;
      }
      part.precompVerts[vi] = pv;
    }

    // Build 8-padded contiguous SoA vertex arrays + separable cubic Bezier basis tables + sparse neck-join list
    part.vertCount = nVerts;
    const size_t padN = ((nVerts + 7u) & ~size_t(7u)) + 8u;
    part.baseX.assign(padN, 0.0f);
    part.baseY.assign(padN, 0.0f);
    part.uvU.assign(padN, 0.0f);
    part.uvV.assign(padN, 0.0f);
    part.preHairRootW.assign(padN, 0.0f);
    part.preW1.assign(padN, 0.0f);
    part.preW2.assign(padN, 0.0f);
    part.preStrandW.assign(padN, 1.0f);
    part.neckJoinIndices.clear();
    part.neckJoinWeights.clear();
    const float skCx = (manifest_.eyeLCenterX + manifest_.eyeRCenterX) * 0.5f;
    const float skCy = (manifest_.eyeLCenterY + manifest_.eyeRCenterY) * 0.5f;
    const float skAngle = std::atan2(manifest_.eyeLCenterY - manifest_.eyeRCenterY, manifest_.eyeLCenterX - manifest_.eyeRCenterX);
    const float skCInv = staticPoseSpan > 0.0f ? (std::cos(skAngle) / staticPoseSpan) : 0.0f;
    const float skSInv = staticPoseSpan > 0.0f ? (std::sin(skAngle) / staticPoseSpan) : 0.0f;
    const float lastBx = nVerts > 0 ? part.basePositions[(nVerts - 1) * 2] : 0.0f;
    const float lastBy = nVerts > 0 ? part.basePositions[(nVerts - 1) * 2 + 1] : 0.0f;
    const float lastU = nVerts > 0 ? part.uvs[(nVerts - 1) * 2] : 0.0f;
    const float lastV = nVerts > 0 ? part.uvs[(nVerts - 1) * 2 + 1] : 0.0f;
    for (size_t vi = 0; vi < nVerts; ++vi) {
      const float bx = part.basePositions[vi * 2];
      const float by = part.basePositions[vi * 2 + 1];
      part.baseX[vi] = bx;
      part.baseY[vi] = by;
      part.uvU[vi] = part.uvs[vi * 2];
      part.uvV[vi] = part.uvs[vi * 2 + 1];
      part.preHairRootW[vi] = part.precompVerts[vi].hairRootW;
      part.preW1[vi] = part.precompVerts[vi].w1;
      part.preW2[vi] = part.precompVerts[vi].w2;
      if (staticPoseSpan > 0.0f) {
        const float swT = Clamp01((-(bx - skCx) * skSInv + (by - skCy) * skCInv + 0.55f) / 1.4f);
        part.preStrandW[vi] = swT * swT * (3.0f - 2.0f * swT);
      } else {
        part.preStrandW[vi] = 1.0f;
      }
      if (part.precompVerts[vi].neckJoinW > 0.0f) {
        part.neckJoinIndices.push_back(static_cast<uint32_t>(vi));
        part.neckJoinWeights.push_back(part.precompVerts[vi].neckJoinW);
      }
    }
    for (size_t vi = nVerts; vi < padN; ++vi) {
      part.baseX[vi] = lastBx;
      part.baseY[vi] = lastBy;
      part.uvU[vi] = lastU;
      part.uvV[vi] = lastV;
      part.preHairRootW[vi] = 0.0f;
      part.preW1[vi] = 0.0f;
      part.preW2[vi] = 0.0f;
      part.preStrandW[vi] = 1.0f;
    }

    // Neck-collar contiguous prefix row count for BODY_INNER / BODY_GENERIC
    const float staticCollarY = manifest_.render.collarTop.has_value()
                                    ? (*manifest_.render.collarTop * manifest_.canvasHeight)
                                    : (anchors_.neckBase0Y + 8.0f);
    part.neckPrefixVerts = 0;
    const int stride = part.cols + 1;
    if ((part.role == PartRole::BODY_INNER || part.isNeckSubPart) && stride > 0) {
      int neckRows = 0;
      for (int r = 0; r <= part.rows; ++r) {
        const size_t vi0 = static_cast<size_t>(r) * static_cast<size_t>(stride);
        if (vi0 < nVerts && part.baseY[vi0] < staticCollarY) {
          neckRows = r + 1;
        } else {
          break;
        }
      }
      part.neckPrefixVerts = std::min(nVerts, static_cast<size_t>(neckRows) * static_cast<size_t>(stride));
    }

    // Separable cubic Bernstein column/row basis tables for O(cols+rows) warp evaluation (rectilinear grids only)
    if (part.isCustomMesh || part.cols <= 0 || part.rows <= 0) {
      part.colBu0.clear();
      part.colBu1.clear();
      part.colBu2.clear();
      part.colBu3.clear();
      part.rowBv4.clear();
      part.h9GrpColBu0.clear();
      part.h9GrpColBu1.clear();
      part.h9GrpColBu2.clear();
      part.h9GrpColBu3.clear();
      part.h9GrpRowBv4.clear();
      continue;
    }
    const size_t colPad = static_cast<size_t>(stride) + 8u;
    part.colBu0.assign(colPad, 0.0f);
    part.colBu1.assign(colPad, 0.0f);
    part.colBu2.assign(colPad, 0.0f);
    part.colBu3.assign(colPad, 0.0f);
    for (int c = 0; c < stride; ++c) {
      const float u = static_cast<size_t>(c) < nVerts ? part.uvU[static_cast<size_t>(c)] : 0.0f;
      const float su = 1.0f - u;
      part.colBu0[c] = su * su * su;
      part.colBu1[c] = 3.0f * su * su * u;
      part.colBu2[c] = 3.0f * su * u * u;
      part.colBu3[c] = u * u * u;
    }
    part.rowBv4.assign(static_cast<size_t>(part.rows + 1) * 4u, 0.0f);
    for (int r = 0; r <= part.rows; ++r) {
      const size_t vi0 = static_cast<size_t>(r) * static_cast<size_t>(stride);
      const float v = vi0 < nVerts ? part.uvV[vi0] : 0.0f;
      const float sv = 1.0f - v;
      part.rowBv4[r * 4 + 0] = sv * sv * sv;
      part.rowBv4[r * 4 + 1] = 3.0f * sv * sv * v;
      part.rowBv4[r * 4 + 2] = 3.0f * sv * v * v;
      part.rowBv4[r * 4 + 3] = v * v * v;
    }

    part.h9GrpColBu0.clear();
    part.h9GrpColBu1.clear();
    part.h9GrpColBu2.clear();
    part.h9GrpColBu3.clear();
    part.h9GrpRowBv4.clear();
    if (part.head9AxisGroupIndex >= 0 &&
        static_cast<size_t>(part.head9AxisGroupIndex) < head9AxisGroups_.size()) {
      const auto& grp = head9AxisGroups_[static_cast<size_t>(part.head9AxisGroupIndex)];
      part.h9GrpColBu0.assign(colPad, 0.0f);
      part.h9GrpColBu1.assign(colPad, 0.0f);
      part.h9GrpColBu2.assign(colPad, 0.0f);
      part.h9GrpColBu3.assign(colPad, 0.0f);
      for (int c = 0; c < stride; ++c) {
        const float bx0 = static_cast<size_t>(c) < nVerts ? part.baseX[static_cast<size_t>(c)] : 0.0f;
        const float gu = Clamp01((bx0 - grp.bounds.x) * grp.invW);
        const float s = 1.0f - gu;
        part.h9GrpColBu0[c] = s * s * s;
        part.h9GrpColBu1[c] = 3.0f * s * s * gu;
        part.h9GrpColBu2[c] = 3.0f * s * gu * gu;
        part.h9GrpColBu3[c] = gu * gu * gu;
      }
      part.h9GrpRowBv4.assign(static_cast<size_t>(part.rows + 1) * 4u, 0.0f);
      for (int r = 0; r <= part.rows; ++r) {
        const size_t vi0 = static_cast<size_t>(r) * static_cast<size_t>(stride);
        const float by0 = vi0 < nVerts ? part.baseY[vi0] : 0.0f;
        const float gv = Clamp01((by0 - grp.bounds.y) * grp.invH);
        const float s = 1.0f - gv;
        part.h9GrpRowBv4[r * 4 + 0] = s * s * s;
        part.h9GrpRowBv4[r * 4 + 1] = 3.0f * s * s * gv;
        part.h9GrpRowBv4[r * 4 + 2] = 3.0f * s * gv * gv;
        part.h9GrpRowBv4[r * 4 + 3] = gv * gv * gv;
      }
    }
  }
}

void LangRigEngine::ComputeUnifiedAnchors() {
  anchors_ = {};
  const float W = manifest_.canvasWidth;
  const float H = manifest_.canvasHeight;
  anchors_.headBase0X = manifest_.headPivotX;
  anchors_.headBase0Y = manifest_.headPivotY;
  anchors_.neckBase0X = manifest_.neckPivotX;
  anchors_.neckBase0Y = manifest_.neckPivotY;

  auto getPart = [&](const char* id) -> const LoadedPart* {
    auto it = partIndexById_.find(id);
    return it != partIndexById_.end() ? &parts_[it->second] : nullptr;
  };

  // Tail spine
  std::vector<const LoadedPart*> tailParts;
  for (const auto& p : parts_) {
    if (p.role == PartRole::TAIL) tailParts.push_back(&p);
  }
  const LoadedPart* pelvisPart = getPart("skirt_pleated");
  if (!pelvisPart) {
    for (const auto& p : parts_) {
      if (p.role == PartRole::SKIRT_PLEATED || p.role == PartRole::LOWER_BODY) {
        pelvisPart = &p;
        break;
      }
    }
  }
  const float rawTailCx = pelvisPart ? (pelvisPart->meta.bounds.x + pelvisPart->meta.bounds.w * 0.5f)
                                     : (anchors_.neckBase0X != 0.0f ? anchors_.neckBase0X : W * 0.5f);
  const float tailCenterX = ClampF(rawTailCx, W * 0.35f, W * 0.65f);
  anchors_.tailSpine = {W * 0.5f, H * 0.7f, tailCenterX, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f};
  if (!tailParts.empty()) {
    const LoadedPart* rp = getPart("tail");
    if (!rp) rp = getPart("tail_base");
    if (!rp) rp = getPart("whale_tail");
    if (!rp) rp = getPart("whale_tail_base");
    if (!rp) rp = tailParts[0];
    const float rX = rp->rootX;
    const float rY = rp->rootY;
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    for (const auto* tp : tailParts) {
      const auto& b = tp->meta.bounds;
      minX = std::min(minX, b.x);
      minY = std::min(minY, b.y);
      maxX = std::max(maxX, b.x + b.w);
      maxY = std::max(maxY, b.y + b.h);
    }
    const float spX = (minX + maxX) * 0.5f - rX;
    const float spY = (minY + maxY) * 0.5f - rY;
    const float spLen = std::hypot(spX, spY);
    const float dirX = spLen >= 4.0f ? (spX / spLen) : 0.0f;
    const float dirY = spLen >= 4.0f ? (spY / spLen) : 1.0f;
    float maxProj = 24.0f;
    maxProj = std::max(maxProj, (minX - rX) * dirX + (minY - rY) * dirY);
    maxProj = std::max(maxProj, (maxX - rX) * dirX + (minY - rY) * dirY);
    maxProj = std::max(maxProj, (minX - rX) * dirX + (maxY - rY) * dirY);
    maxProj = std::max(maxProj, (maxX - rX) * dirX + (maxY - rY) * dirY);
    anchors_.tailSpine = {rX, rY, tailCenterX, dirX, dirY, dirY, -dirX, maxProj};
  }

  if (const auto* sk = getPart("skirt_pleated")) {
    anchors_.hasSkirtBounds = true;
    anchors_.skirtX = sk->meta.bounds.x;
    anchors_.skirtY = sk->meta.bounds.y;
    anchors_.skirtW = std::max(1.0f, sk->meta.bounds.w);
    anchors_.skirtH = std::max(1.0f, sk->meta.bounds.h);
  }
  const LoadedPart* backCore = getPart("hair_back_core");
  if (!backCore) backCore = getPart("back_hair");
  const LoadedPart* bangsMain = getPart("hair_bangs");
  anchors_.hairRoots = ComputeHairRootBand(
      bangsMain ? &bangsMain->meta.bounds : nullptr,
      backCore ? &backCore->meta.bounds : nullptr,
      (manifest_.eyeLCenterY + manifest_.eyeRCenterY) * 0.5f);
  if (backCore) {
    anchors_.hasBackHairBounds = true;
    anchors_.backHairTopY = backCore->meta.bounds.y;
    anchors_.backHairH = std::max(1.0f, backCore->meta.bounds.h);
  }
  if (bangsMain) {
    anchors_.hasBangsBounds = true;
    anchors_.bangsTopY = bangsMain->meta.bounds.y;
    anchors_.bangsH = std::max(1.0f, bangsMain->meta.bounds.h);
  }
  if (const auto* sl = getPart("hair_side_L")) {
    anchors_.hasSideHairL = true;
    anchors_.sideHairLRootX = sl->rootX;
    anchors_.sideHairLRootY = sl->rootY;
    anchors_.sideHairLTopY = sl->meta.bounds.y;
    anchors_.sideHairLH = std::max(1.0f, sl->meta.bounds.h);
  }
  if (const auto* sr = getPart("hair_side_R")) {
    anchors_.hasSideHairR = true;
    anchors_.sideHairRRootX = sr->rootX;
    anchors_.sideHairRRootY = sr->rootY;
    anchors_.sideHairRTopY = sr->meta.bounds.y;
    anchors_.sideHairRH = std::max(1.0f, sr->meta.bounds.h);
  }
  if (const auto* al = getPart("arm_L")) {
    anchors_.hasArmL = true;
    anchors_.armLRootX = al->rootX;
    anchors_.armLRootY = al->rootY;
    anchors_.armLTopY = al->meta.bounds.y;
    anchors_.armLH = std::max(1.0f, al->meta.bounds.h);
  }
  if (const auto* ar = getPart("arm_R")) {
    anchors_.hasArmR = true;
    anchors_.armRRootX = ar->rootX;
    anchors_.armRRootY = ar->rootY;
    anchors_.armRTopY = ar->meta.bounds.y;
    anchors_.armRH = std::max(1.0f, ar->meta.bounds.h);
  }
  if (const auto* fl = getPart("head_fin_L")) {
    anchors_.hasHeadFinL = true;
    anchors_.headFinLRootX = fl->rootX;
    anchors_.headFinLRootY = fl->rootY;
  }
  if (const auto* fr = getPart("head_fin_R")) {
    anchors_.hasHeadFinR = true;
    anchors_.headFinRRootX = fr->rootX;
    anchors_.headFinRRootY = fr->rootY;
  }
  const LoadedPart* hd = getPart("maid_headdress_base");
  if (!hd) hd = getPart("maid_headdress");
  if (hd) {
    anchors_.hasHeaddressBase = true;
    anchors_.headdressRootX = hd->rootX;
    anchors_.headdressRootY = hd->rootY;
  }

  const LoadedPart* scL = getPart("eye_L_sclera");
  const LoadedPart* scR = getPart("eye_R_sclera");
  if (scL || scR) {
    const float avgW = (scL && scR) ? (scL->meta.bounds.w + scR->meta.bounds.w) * 0.5f : (scL ? scL : scR)->meta.bounds.w;
    const float avgH = (scL && scR) ? (scL->meta.bounds.h + scR->meta.bounds.h) * 0.5f : (scL ? scL : scR)->meta.bounds.h;
    anchors_.eyeGazeScaleX = ClampF(avgW / 64.0f, 0.48f, 1.0f);
    anchors_.eyeGazeScaleY = ClampF(avgH / 48.0f, 0.45f, 1.0f);
    anchors_.eyeBlinkScale = ClampF(avgH / 48.0f, 0.55f, 1.0f);
  }
}

void LangRigEngine::MeasureMouthLines() {
  const LoadedPart* cavity = nullptr;
  auto it = partIndexById_.find("mouth_cavity");
  if (it != partIndexById_.end()) cavity = &parts_[it->second];
  for (auto& part : parts_) {
    const LoadedPart* ref = part.role == PartRole::MOUTH_POUT ? &part
                            : (part.role == PartRole::MOUTH_CAVITY ? cavity : nullptr);
    if (ref && ref->alpha.valid()) {
      part.lineDist = ComputeOutlineDistances(ref->alpha, ref->meta.bounds, part.basePositions);
    } else {
      part.lineDist.clear();
    }
  }
}

void LangRigEngine::BuildJawCache() {
  jawCache_ = {};
  auto it = partIndexById_.find("face_base");
  if (it == partIndexById_.end()) return;
  const auto& part = parts_[it->second];
  if (!part.alpha.valid()) return;
  const int w = part.alpha.w;
  const int h = part.alpha.h;
  const auto& data = part.alpha.data;
  const float qNaN = std::numeric_limits<float>::quiet_NaN();
  std::vector<float> ys(static_cast<size_t>(w), qNaN);
  for (int i = 0; i < w; ++i) {
    for (int j = h - 1; j >= 0; --j) {
      const float a0 = static_cast<float>(data[static_cast<size_t>(j * w + i)]);
      if (a0 > 127.0f) {
        const float a1 = j + 1 < h ? static_cast<float>(data[static_cast<size_t>((j + 1) * w + i)]) : 0.0f;
        ys[static_cast<size_t>(i)] = static_cast<float>(j) + 0.5f + (a0 - 127.5f) / std::max(1.0f, a0 - a1);
        break;
      }
    }
  }
  for (int pass = 0; pass < 2; ++pass) {
    std::vector<float> sm = ys;
    for (int i = 1; i + 1 < w; ++i) {
      if (!std::isnan(ys[static_cast<size_t>(i - 1)]) && !std::isnan(ys[static_cast<size_t>(i + 1)])) {
        sm[static_cast<size_t>(i)] = (ys[static_cast<size_t>(i - 1)] + 2.0f * ys[static_cast<size_t>(i)] + ys[static_cast<size_t>(i + 1)]) * 0.25f;
      }
    }
    ys = std::move(sm);
  }
  jawCache_.valid = true;
  jawCache_.partIdx = it->second;
  jawCache_.ys = std::move(ys);
}

void LangRigEngine::BuildLidCaches() {
  auto buildOne = [&](const char* id, LidEdges& out) {
    out = {};
    auto it = partIndexById_.find(id);
    if (it == partIndexById_.end()) return;
    const auto& part = parts_[it->second];
    if (!part.alpha.valid()) return;
    const int w = part.alpha.w, h = part.alpha.h;
    const auto& data = part.alpha.data;
    const float qNaN = std::numeric_limits<float>::quiet_NaN();
    std::vector<float> top(static_cast<size_t>(w), qNaN);
    std::vector<float> bot(static_cast<size_t>(w), qNaN);
    int i0 = -1, i1 = -1;
    for (int i = 0; i < w; ++i) {
      for (int j = 0; j < h; ++j) {
        const float a1 = static_cast<float>(data[static_cast<size_t>(j * w + i)]);
        if (a1 > 127.0f) {
          const float a0 = j > 0 ? static_cast<float>(data[static_cast<size_t>((j - 1) * w + i)]) : 0.0f;
          top[static_cast<size_t>(i)] = static_cast<float>(j) + 0.5f - (a1 - 127.5f) / std::max(1.0f, a1 - a0);
          if (i0 < 0) i0 = i;
          i1 = i;
          break;
        }
      }
      for (int j = h - 1; j >= 0; --j) {
        const float a0 = static_cast<float>(data[static_cast<size_t>(j * w + i)]);
        if (a0 > 127.0f) {
          const float a1 = j + 1 < h ? static_cast<float>(data[static_cast<size_t>((j + 1) * w + i)]) : 0.0f;
          bot[static_cast<size_t>(i)] = static_cast<float>(j) + 0.5f + (a0 - 127.5f) / std::max(1.0f, a0 - a1);
          break;
        }
      }
    }
    if (i0 < 0) return;
    const int r = std::max(1, static_cast<int>(std::round((2.5f * static_cast<float>(w)) / part.meta.bounds.w)));
    auto smooth = [&](std::vector<float>& ys) {
      for (int i = i0 + 1; i <= i1; ++i) {
        if (std::isnan(ys[static_cast<size_t>(i)])) ys[static_cast<size_t>(i)] = ys[static_cast<size_t>(i - 1)];
      }
      for (int pass = 0; pass < 2; ++pass) {
        std::vector<float> sm = ys;
        for (int i = i0; i <= i1; ++i) {
          float sum = 0.0f;
          for (int k = -r; k <= r; ++k) sum += ys[static_cast<size_t>(std::clamp(i + k, i0, i1))];
          sm[static_cast<size_t>(i)] = sum / static_cast<float>(2 * r + 1);
        }
        ys = std::move(sm);
      }
    };
    smooth(top);
    smooth(bot);
    out.valid = true;
    out.partIdx = it->second;
    out.top = std::move(top);
    out.bot = std::move(bot);
    out.i0 = i0;
    out.i1 = i1;
  };
  buildOne("eye_L_sclera", lidEdgesL_);
  buildOne("eye_R_sclera", lidEdgesR_);
}

void LangRigEngine::BuildMouthEdgeCache() {
  mouthEdges_ = {};
  auto it = partIndexById_.find("mouth_cavity");
  if (it == partIndexById_.end() || !parts_[it->second].alpha.valid()) return;
  auto cit = partIndexById_.find("mouth_closed");
  const LoadedPart* closedP = (cit != partIndexById_.end() && parts_[cit->second].alpha.valid()) ? &parts_[cit->second] : nullptr;
  mouthEdges_ = ComputeMouthEdgesFromAlpha(
      parts_[it->second].alpha, parts_[it->second].meta.bounds,
      closedP ? &closedP->alpha : nullptr, closedP ? &closedP->meta.bounds : nullptr);
}

void LangRigEngine::BuildFaceProfileCache() {
  faceProfile_ = {};
  if (!manifest_.faceTurn.has_value() || !manifest_.kinematics.head.skull3D) return;
  const float span = ClampF(
      std::hypot(manifest_.eyeLCenterX - manifest_.eyeRCenterX, manifest_.eyeLCenterY - manifest_.eyeRCenterY),
      40.0f, 120.0f);
  for (const auto& p : parts_) {
    if (p.role == PartRole::FACE_BASE && p.alpha.valid()) {
      SkullSurface tmp;
      tmp.Prepare(manifest_, span, 0.0f, 0.0f, manifest_.kinematics.head.turnRad, manifest_.kinematics.head.turnSqueeze);
      faceProfile_ = tmp.BuildProfile(p.alpha, p.meta.bounds);
      break;
    }
  }
}

void LangRigEngine::SetParametersPatch(const std::unordered_map<std::string, float>& patch, bool isFullFrame) {
  if (isFullFrame) {
    ParamValues next;
    uiCustomParams_.clear();
    if (moc3Active_ && moc3Model_) {
      for (int i = 0; i < moc3Model_->GetParameterCount(); ++i) {
        const std::string pidStr = moc3Model_->GetParameterId(i);
        float defVal = moc3Model_->GetParameterDefault(i);
        auto restIt = moc3RestingParams_.find(pidStr);
        if (restIt != moc3RestingParams_.end()) defVal = restIt->second;
        uiCustomParams_[pidStr] = defVal;
        if (auto pid = ParamIdFromName(pidStr)) next[*pid] = defVal;
      }
    }
    for (const auto& [k, val] : patch) {
      if (!std::isfinite(val)) continue;
      uiCustomParams_[k] = val;
      if (auto pid = ParamIdFromName(k)) {
        next[*pid] = val;
      }
    }
    uiParams_ = next;
  } else {
    for (const auto& [k, val] : patch) {
      if (!std::isfinite(val)) continue;
      uiCustomParams_[k] = val;
      if (auto pid = ParamIdFromName(k)) {
        uiParams_[*pid] = val;
      }
    }
  }
}

void LangRigEngine::SetVtsParameters(const std::unordered_map<std::string, float>& vtsParams, bool active) {
  vtsActive_ = active;
  vtsUseFastMask_ = false;
  if (!active) {
    vtsRawMap_.clear();
    return;
  }
  vtsRawMap_ = vtsParams;
}

void LangRigEngine::SetVtsParametersFast(
    const ParamValues& vtsParams,
    const std::array<uint8_t, kParamCount>& mask,
    bool active) {
  vtsActive_ = active;
  vtsUseFastMask_ = true;
  if (!active) {
    vtsMask_.fill(0);
    return;
  }
  vtsParams_ = vtsParams;
  vtsMask_ = mask;
}

void LangRigEngine::SetExpression(const std::string& expressionId) {
  activeExpression_ = expressionId;
  activeExpressions_.clear();
  if (!expressionId.empty() && expressionId != "default") {
    activeExpressions_.push_back(expressionId);
  }
  if (moc3Active_) {
    // In native .moc3 mode, UpdateMoc3Deformation applies expression Add/Multiply/Overwrite cleanly
    for (const auto& ep : manifest_.expressions) {
      if (ep.id == expressionId && !ep.partVisibility.empty()) {
        for (const auto& [partId, vis] : ep.partVisibility) {
          auto it = partIndexById_.find(partId);
          if (it != partIndexById_.end()) parts_[it->second].meta.visible = vis;
        }
        break;
      }
    }
    return;
  }
  for (const auto& ep : manifest_.expressions) {
    if (ep.id == expressionId) {
      for (const auto& [pid, val] : ep.params) {
        uiParams_[pid] = val;
      }
      if (!ep.partVisibility.empty()) {
        for (const auto& [partId, vis] : ep.partVisibility) {
          auto it = partIndexById_.find(partId);
          if (it != partIndexById_.end()) {
            parts_[it->second].meta.visible = vis;
            MarkPartBakedStackDirty(it->second);
          }
        }
        InvalidateAllStaticBands(false);
        forceFullDeform_ = true;
      }
      break;
    }
  }
}

void LangRigEngine::ToggleExpression(const std::string& expressionId) {
  if (expressionId.empty() || expressionId == "default") {
    SetExpression("default");
    return;
  }
  if (!moc3Active_) {
    SetExpression(activeExpression_ == expressionId ? "default" : expressionId);
    return;
  }
  auto it = std::find(activeExpressions_.begin(), activeExpressions_.end(), expressionId);
  if (it != activeExpressions_.end()) {
    activeExpressions_.erase(it);
  } else {
    activeExpressions_.push_back(expressionId);
  }
  activeExpression_ = activeExpressions_.empty() ? "default" : activeExpressions_.back();
}

void LangRigEngine::SetActiveExpressions(const std::vector<std::string>& expressionIds) {
  if (!moc3Active_) {
    SetExpression(expressionIds.empty() ? "default" : expressionIds.back());
    return;
  }
  activeExpressions_.clear();
  for (const auto& id : expressionIds) {
    if (!id.empty() && id != "default") {
      activeExpressions_.push_back(id);
    }
  }
  activeExpression_ = activeExpressions_.empty() ? "default" : activeExpressions_.back();
}

nlohmann::json LangRigEngine::GetMotionStatusJson() const {
  if (moc3Active_) {
    nlohmann::json j = moc3Motion_.GetStatusJson();
    j["idleEnabled"] = idleMotionEnabled_;
    j["idleMotion"] = moc3IdleMotionId_;
    j["idleMotionName"] = moc3IdleMotion_.GetActiveMotionName();
    j["idlePlaying"] = idleMotionEnabled_ && !moc3Motion_.IsActive() && moc3IdleMotion_.IsPlaying();
    return j;
  }
  return {
      {"hasMotions", false},
      {"motionCount", 0},
      {"activeMotion", ""},
      {"activeMotionName", ""},
      {"playing", false},
      {"paused", false},
      {"loop", false},
      {"timeSec", 0.0},
      {"duration", 0.0},
      {"speed", 1.0},
      {"idleEnabled", idleMotionEnabled_},
      {"idleMotion", ""},
      {"idleMotionName", ""},
      {"idlePlaying", false},
      {"motions", nlohmann::json::array()},
  };
}

bool LangRigEngine::ControlMotionJson(const nlohmann::json& cmd, std::string* outError) {
  if (!cmd.is_object()) {
    if (outError) *outError = "MOTION_CMD_NOT_OBJECT";
    return false;
  }
  const std::string action = cmd.value("action", "play");
  if (action == "setIdle") {
    if (cmd.contains("enabled") && cmd["enabled"].is_boolean()) {
      idleMotionEnabled_ = cmd["enabled"].get<bool>();
    }
    if (moc3Active_ && cmd.contains("id") && cmd["id"].is_string()) {
      const std::string reqId = cmd["id"].get<std::string>();
      if (reqId.empty()) {
        moc3IdleMotionId_.clear();
        moc3IdleMotion_.Stop(true);
      } else if (moc3IdleMotion_.HasMotionId(reqId)) {
        moc3IdleMotionId_ = reqId;
        moc3IdleMotion_.Play(reqId, true, true);
      } else {
        if (outError) *outError = "IDLE_MOTION_NOT_FOUND:" + reqId;
        return false;
      }
    } else if (moc3Active_ && idleMotionEnabled_ && !moc3IdleMotion_.IsActive() && !moc3IdleMotionId_.empty()) {
      moc3IdleMotion_.Play(moc3IdleMotionId_, true, true);
    }
    forceFullDeform_ = true;
    return true;
  }
  if (!moc3Active_) {
    // Fallback: route to Spine skeleton clip if present
    if (skeleton_.HasSkeleton()) {
      return ControlClipJson(cmd, outError);
    }
    if (outError) *outError = "NO_MOC3_MOTIONS_LOADED";
    return false;
  }
  if (cmd.contains("speed") && cmd["speed"].is_number()) {
    moc3Motion_.SetSpeed(cmd["speed"].get<float>());
  }
  if (cmd.contains("loop") && cmd["loop"].is_boolean()) {
    moc3Motion_.SetLoop(cmd["loop"].get<bool>());
  }
  if (action == "play") {
    const std::string id = cmd.value("id", cmd.value("motion", cmd.value("name", "")));
    const bool hasLoop = cmd.contains("loop") && cmd["loop"].is_boolean();
    const bool loopVal = hasLoop ? cmd["loop"].get<bool>() : false;
    if (!moc3Motion_.Play(id, hasLoop, loopVal)) {
      if (outError) *outError = "MOTION_NOT_FOUND:" + id;
      return false;
    }
    return true;
  }
  if (action == "pause") {
    moc3Motion_.Pause();
    return true;
  }
  if (action == "resume") {
    moc3Motion_.Resume();
    return true;
  }
  if (action == "stop") {
    moc3Motion_.Stop(cmd.value("immediate", false));
    return true;
  }
  if (action == "seek") {
    moc3Motion_.Seek(cmd.value("time", cmd.value("timeSec", 0.0f)));
    return true;
  }
  if (action == "speed" || action == "loop") {
    return true;
  }
  if (outError) *outError = "UNKNOWN_MOTION_ACTION:" + action;
  return false;
}

void LangRigEngine::TriggerEarTwitch(const std::string& side, float strength) {
  physics_.TriggerEarTwitch(side, strength);
}

void LangRigEngine::TriggerTailWag(float strength) {
  physics_.TriggerTailWag(strength);
}

void LangRigEngine::SetPartVisibilityPatch(const std::unordered_map<std::string, std::pair<bool, float>>& patch) {
  std::unordered_map<std::string, PartPatch> full;
  full.reserve(patch.size());
  for (const auto& [id, st] : patch) {
    PartPatch pp;
    pp.visible = st.first;
    pp.opacity = st.second;
    full.emplace(id, pp);
  }
  SetPartPatch(full);
}

void LangRigEngine::SetPartPatch(const std::unordered_map<std::string, PartPatch>& patch) {
  bool anyJsonSync = false;
  for (const auto& [id, st] : patch) {
    auto it = partIndexById_.find(id);
    if (it == partIndexById_.end()) continue;
    auto& pm = parts_[it->second].meta;
    if (st.visible.has_value()) pm.visible = *st.visible;
    if (st.opacity.has_value()) pm.opacity = Clamp01(*st.opacity);
    if (st.blendMode.has_value()) {
      pm.blendMode = *st.blendMode;
      pm.blendModeExplicit = (*st.blendMode != LayerBlendMode::Normal);
      anyJsonSync = true;
    }
    MarkPartBakedStackDirty(it->second);
  }
  if (!patch.empty()) {
    InvalidateAllStaticBands(false);
    forceFullDeform_ = true;
  }
  if (anyJsonSync && rawRigJson_.is_object() && rawRigJson_.contains("parts") && rawRigJson_["parts"].is_array()) {
    for (auto& pj : rawRigJson_["parts"]) {
      if (!pj.is_object()) continue;
      const std::string id = pj.value("id", "");
      auto pit = patch.find(id);
      if (pit == patch.end() || !pit->second.blendMode.has_value()) continue;
      const auto bm = *pit->second.blendMode;
      if (bm == LayerBlendMode::Normal) {
        pj.erase("blendMode");
      } else {
        pj["blendMode"] = LayerBlendModeToString(bm);
      }
    }
  }
}

void LangRigEngine::SetPhysicsConfig(const PhysicsConfig& cfg) {
  physicsCfg_ = cfg;
}

void LangRigEngine::ResetPhysics() {
  physics_.Reset();
  v2Graph_.ResetPhysics();
  moc3Physics_.Reset();
  SnapSmoothedCamera();
}

void LangRigEngine::SnapSmoothedCamera() {
  smoothPanX_ = viewCfg_.panX;
  smoothPanY_ = viewCfg_.panY;
  smoothZoom_ = viewCfg_.zoom;
  smoothPanVx_ = smoothPanVy_ = smoothZoomV_ = 0.0f;
  dragVelX_ = dragVelY_ = dragVelZ_ = 0.0f;
  dragAccX_ = dragAccY_ = 0.0f;
  dragTiltZ_ = dragTiltVZ_ = 0.0f;
  dragTiltY_ = dragTiltVY_ = 0.0f;
  dragMotionActive_ = false;
  smoothCamInitialized_ = true;
}

ViewConfig LangRigEngine::ApplySmoothedCamera(const ViewConfig& base) const {
  if (!smoothCamInitialized_) return base;
  ViewConfig out = base;
  out.panX = smoothPanX_;
  out.panY = smoothPanY_;
  out.zoom = smoothZoom_;
  return out;
}

void LangRigEngine::StepDragCamera(float dt) {
  if (!smoothCamInitialized_) {
    SnapSmoothedCamera();
    return;
  }
  const float dragS = ClampF(physicsCfg_.dragPhysicsStrength, 0.0f, 2.5f);
  if (!physicsCfg_.enabled || dragS <= 0.001f) {
    if (dragMotionActive_ ||
        std::fabs(smoothPanX_ - viewCfg_.panX) > 1e-5f ||
        std::fabs(smoothPanY_ - viewCfg_.panY) > 1e-5f ||
        std::fabs(smoothZoom_ - viewCfg_.zoom) > 1e-5f) {
      SnapSmoothedCamera();
      lastRenderHadDirtyView_ = true;
    }
    return;
  }
  if (dt <= 0.0f) return;

  // Frame-rate-independent 240Hz sub-stepped 2nd-order damped spring (VTS weighty follow + cushion settle)
  const float omegaPan = ClampF(17.5f - (dragS - 1.0f) * 2.6f, 12.0f, 21.0f);
  const float zetaPan = 0.84f;
  const float kPan = omegaPan * omegaPan;
  const float cPan = 2.0f * zetaPan * omegaPan;

  constexpr float omegaZoom = 20.0f;
  constexpr float zetaZoom = 0.96f;
  constexpr float kZoom = omegaZoom * omegaZoom;
  constexpr float cZoom = 2.0f * zetaZoom * omegaZoom;

  constexpr float omegaTilt = 13.5f;
  constexpr float zetaTilt = 0.56f;
  constexpr float kTilt = omegaTilt * omegaTilt;
  constexpr float cTilt = 2.0f * zetaTilt * omegaTilt;

  const int steps = std::max(1, static_cast<int>(std::ceil(dt / (1.0f / 240.0f))));
  const float h = dt / static_cast<float>(steps);
  float lastAx = 0.0f;
  float lastAy = 0.0f;

  for (int i = 0; i < steps; ++i) {
    const float ax = (viewCfg_.panX - smoothPanX_) * kPan - smoothPanVx_ * cPan;
    const float ay = (viewCfg_.panY - smoothPanY_) * kPan - smoothPanVy_ * cPan;
    smoothPanVx_ += ax * h;
    smoothPanVy_ += ay * h;
    smoothPanX_ += smoothPanVx_ * h;
    smoothPanY_ += smoothPanVy_ * h;
    lastAx = ax;
    lastAy = ay;

    const float az = (viewCfg_.zoom - smoothZoom_) * kZoom - smoothZoomV_ * cZoom;
    smoothZoomV_ += az * h;
    smoothZoom_ = ClampF(smoothZoom_ + smoothZoomV_ * h, 0.25f, 6.0f);

    const float invZ = 1.0f / std::max(0.55f, smoothZoom_);
    const float targetTiltZ = SoftClamp(-smoothPanVx_ * invZ * 3.8f * dragS, 6.5f, 0.72f);
    const float targetTiltY = SoftClamp(-smoothPanVy_ * invZ * 2.5f * dragS, 4.5f, 0.72f);
    const float tAz = (targetTiltZ - dragTiltZ_) * kTilt - dragTiltVZ_ * cTilt;
    const float tAy = (targetTiltY - dragTiltY_) * kTilt - dragTiltVY_ * cTilt;
    dragTiltVZ_ += tAz * h;
    dragTiltVY_ += tAy * h;
    dragTiltZ_ += dragTiltVZ_ * h;
    dragTiltY_ += dragTiltVY_ * h;
  }

  const float invZoom = 1.0f / std::max(0.55f, smoothZoom_);
  dragVelX_ = smoothPanVx_ * invZoom;
  dragVelY_ = smoothPanVy_ * invZoom;
  dragVelZ_ = smoothZoomV_ * invZoom;
  const float lp = 1.0f - std::exp(-dt / 0.030f);
  dragAccX_ += (lastAx * invZoom - dragAccX_) * lp;
  dragAccY_ += (lastAy * invZoom - dragAccY_) * lp;

  const bool settled =
      std::fabs(viewCfg_.panX - smoothPanX_) < 1e-4f &&
      std::fabs(viewCfg_.panY - smoothPanY_) < 1e-4f &&
      std::fabs(viewCfg_.zoom - smoothZoom_) < 1e-4f &&
      std::fabs(smoothPanVx_) < 1e-3f &&
      std::fabs(smoothPanVy_) < 1e-3f &&
      std::fabs(smoothZoomV_) < 1e-3f &&
      std::fabs(dragTiltZ_) < 1e-3f &&
      std::fabs(dragTiltVZ_) < 1e-3f &&
      std::fabs(dragTiltY_) < 1e-3f &&
      std::fabs(dragTiltVY_) < 1e-3f &&
      std::fabs(dragAccX_) < 1e-2f &&
      std::fabs(dragAccY_) < 1e-2f;
  if (settled) {
    SnapSmoothedCamera();
  } else {
    dragMotionActive_ = true;
    lastRenderHadDirtyView_ = true;
  }
}

void LangRigEngine::SetViewConfig(const ViewConfig& viewCfg) {
  lastRenderHadDirtyView_ = true;
  const uint32_t prevMaxTex = viewCfg_.maxTextureSize;
  const bool prevBake = viewCfg_.bakeCoMovingStacks;
  const bool prevStaticCache = viewCfg_.staticCacheEnabled;
  const int prevStaticTier = viewCfg_.staticCacheTier;
  const int prevPartialTier = viewCfg_.partialDeformTier;
  const int prevDeformThreads = viewCfg_.deformThreads;
  viewCfg_ = viewCfg;
  viewCfg_.staticCacheTier = std::clamp(viewCfg_.staticCacheTier, 0, 2);
  viewCfg_.partialDeformTier = std::clamp(viewCfg_.partialDeformTier, 0, 2);
  viewCfg_.deformThreads = std::clamp(viewCfg_.deformThreads, 0, 8);
  // Keep legacy bool staticCacheEnabled in sync with staticCacheTier
  if (!viewCfg_.staticCacheEnabled) {
    viewCfg_.staticCacheTier = 0;
  } else if (viewCfg_.staticCacheTier == 0 && !prevStaticCache) {
    viewCfg_.staticCacheTier = 1;
  }
  viewCfg_.staticCacheEnabled = (viewCfg_.staticCacheTier > 0);
  if (viewCfg_.maxTextureSize > 0) {
    viewCfg_.maxTextureSize = std::clamp<uint32_t>(viewCfg_.maxTextureSize, 256u, 16384u);
  }
  if (viewCfg_.maxTextureSize != prevMaxTex && modelLoaded_ && !currentModelPath_.empty()) {
    ReloadCurrentModel(nullptr);
    return;
  }
  if (viewCfg_.bakeCoMovingStacks != prevBake && modelLoaded_) {
    BuildCoMovingBakedStacks();
  }
  if (viewCfg_.deformThreads != prevDeformThreads) {
    StopDeformWorkers();
  }
  if (viewCfg_.staticCacheTier != prevStaticTier || viewCfg_.partialDeformTier != prevPartialTier) {
    InvalidateAllStaticBands(/*releaseGpu=*/viewCfg_.staticCacheTier == 0);
    forceFullDeform_ = true;
    if (viewCfg_.staticCacheTier == 0 && context_) {
      FlushAndSyncGpu(true);
      TrimDxgiDevice();
    }
  }
}

bool LangRigEngine::PatchPostFxJson(const nlohmann::json& patch, std::string* outError) {
  lastRenderHadDirtyView_ = true;
  const uint64_t beforeBytes = postFx_.GetAllocatedVramBytes();
  const bool ok = postFx_.PatchFromJson(patch, outError);
  const uint64_t afterBytes = postFx_.GetAllocatedVramBytes();
  if (beforeBytes > afterBytes && context_) {
    context_->ClearState();
    vsCbValid_ = false;
    psCbValid_ = false;
    lastBoundSrv0_ = nullptr;
    FlushAndSyncGpu(true);
    TrimDxgiDevice();
  }
  InvalidateAllStaticBands(false);
  return ok;
}

bool LangRigEngine::ReloadCustomShader(std::string* outError) {
  return postFx_.ReloadCustomShader(outError);
}

nlohmann::json LangRigEngine::GetPostFxStatusJson() const {
  return postFx_.GetStatusJson();
}

void LangRigEngine::BindSkeletonToParts() {
  for (auto& part : parts_) {
    part.hasLbsSkinning = false;
    part.rigidBoneIndex = -1;
    part.skinHybrid = true;
    part.skinBoneIdx0.clear(); part.skinBoneIdx1.clear(); part.skinBoneIdx2.clear(); part.skinBoneIdx3.clear();
    part.skinLocalX0.clear(); part.skinLocalY0.clear(); part.skinWeight0.clear();
    part.skinLocalX1.clear(); part.skinLocalY1.clear(); part.skinWeight1.clear();
    part.skinLocalX2.clear(); part.skinLocalY2.clear(); part.skinWeight2.clear();
    part.skinLocalX3.clear(); part.skinLocalY3.clear(); part.skinWeight3.clear();

    if (!skeleton_.HasSkeleton()) continue;

    if (part.meta.skinning.has_value()) {
      const auto& sk = *part.meta.skinning;
      part.skinHybrid = sk.hybrid;
      if (sk.mode == "explicit" && !sk.explicitVerts.empty()) {
        const size_t n = part.vertCount;
        const size_t pad = (n + 7u) & ~size_t(7u);
        part.skinBoneIdx0.assign(pad, 0); part.skinBoneIdx1.assign(pad, 0);
        part.skinBoneIdx2.assign(pad, 0); part.skinBoneIdx3.assign(pad, 0);
        part.skinLocalX0.assign(pad, 0.0f); part.skinLocalY0.assign(pad, 0.0f); part.skinWeight0.assign(pad, 0.0f);
        part.skinLocalX1.assign(pad, 0.0f); part.skinLocalY1.assign(pad, 0.0f); part.skinWeight1.assign(pad, 0.0f);
        part.skinLocalX2.assign(pad, 0.0f); part.skinLocalY2.assign(pad, 0.0f); part.skinWeight2.assign(pad, 0.0f);
        part.skinLocalX3.assign(pad, 0.0f); part.skinLocalY3.assign(pad, 0.0f); part.skinWeight3.assign(pad, 0.0f);
        const size_t count = std::min(n, sk.explicitVerts.size());
        auto resolveBoneIdx = [&](uint16_t rawIdx) -> uint16_t {
          if (!sk.bones.empty() && rawIdx < sk.bones.size()) {
            const int mapped = skeleton_.FindBoneIndex(sk.bones[rawIdx]);
            if (mapped >= 0) return static_cast<uint16_t>(mapped);
          }
          if (rawIdx < manifest_.skeleton.bones.size()) {
            const int mapped = skeleton_.FindBoneIndex(manifest_.skeleton.bones[rawIdx].id);
            if (mapped >= 0) return static_cast<uint16_t>(mapped);
          }
          return rawIdx < skeleton_.BoneCount() ? rawIdx : 0;
        };
        for (size_t v = 0; v < count; ++v) {
          const auto& inf = sk.explicitVerts[v];
          part.skinBoneIdx0[v] = resolveBoneIdx(inf.boneIdx[0]); part.skinLocalX0[v] = inf.localX[0]; part.skinLocalY0[v] = inf.localY[0]; part.skinWeight0[v] = inf.weight[0];
          part.skinBoneIdx1[v] = resolveBoneIdx(inf.boneIdx[1]); part.skinLocalX1[v] = inf.localX[1]; part.skinLocalY1[v] = inf.localY[1]; part.skinWeight1[v] = inf.weight[1];
          part.skinBoneIdx2[v] = resolveBoneIdx(inf.boneIdx[2]); part.skinLocalX2[v] = inf.localX[2]; part.skinLocalY2[v] = inf.localY[2]; part.skinWeight2[v] = inf.weight[2];
          part.skinBoneIdx3[v] = resolveBoneIdx(inf.boneIdx[3]); part.skinLocalX3[v] = inf.localX[3]; part.skinLocalY3[v] = inf.localY[3]; part.skinWeight3[v] = inf.weight[3];
        }
        part.hasLbsSkinning = true;
      } else if (sk.mode == "auto-chain" && !sk.bones.empty()) {
        skeleton_.BuildAutoChainSkinning(
            sk.bones, sk.falloff, part.baseX.data(), part.baseY.data(), part.vertCount,
            part.skinBoneIdx0, part.skinBoneIdx1, part.skinBoneIdx2, part.skinBoneIdx3,
            part.skinLocalX0, part.skinLocalY0, part.skinWeight0,
            part.skinLocalX1, part.skinLocalY1, part.skinWeight1,
            part.skinLocalX2, part.skinLocalY2, part.skinWeight2,
            part.skinLocalX3, part.skinLocalY3, part.skinWeight3);
        part.hasLbsSkinning = !part.skinWeight0.empty();
      } else if (sk.mode == "rigid") {
        const std::string& bName = !sk.bone.empty() ? sk.bone : part.meta.bone;
        part.rigidBoneIndex = skeleton_.FindBoneIndex(bName);
      }
    } else if (!part.meta.bone.empty()) {
      part.rigidBoneIndex = skeleton_.FindBoneIndex(part.meta.bone);
      part.skinHybrid = true;
    }

    if (part.hasLbsSkinning || part.rigidBoneIndex >= 0 || !part.meta.slot.empty()) {
      part.motionDomainMask |= (1u << 14);
    }
  }
}

nlohmann::json LangRigEngine::GetSkeletonStatusJson() const {
  nlohmann::json j = skeleton_.GetStatusJson();
  j["showSkeletonOverlay"] = viewCfg_.showSkeletonOverlay;
  return j;
}

bool LangRigEngine::PatchSkeletonJson(const nlohmann::json& patch, std::string* outError) {
  if (patch.is_object() && patch.contains("showSkeletonOverlay") && patch["showSkeletonOverlay"].is_boolean()) {
    viewCfg_.showSkeletonOverlay = patch["showSkeletonOverlay"].get<bool>();
    lastRenderHadDirtyView_ = true;
    if (patch.size() == 1) return true;
  }
  const bool ok = skeleton_.PatchFromJson(patch, outError);
  if (ok) {
    forceFullDeform_ = true;
    lastRenderHadDirtyView_ = true;
  }
  return ok;
}

bool LangRigEngine::ControlClipJson(const nlohmann::json& cmd, std::string* outError) {
  const bool ok = skeleton_.ControlClipFromJson(cmd, outError);
  if (ok) {
    forceFullDeform_ = true;
    lastRenderHadDirtyView_ = true;
  }
  return ok;
}

void LangRigEngine::DrawSkeletonOverlay() {
  if (!device_ || !context_ || !skeleton_.HasSkeleton()) return;
  skeleton_.BuildOverlaySegments(skeletonOverlaySegs_);
  if (skeletonOverlaySegs_.empty()) return;

  const UINT neededVerts = static_cast<UINT>(skeletonOverlaySegs_.size() * 2u);
  if (!skeletonOverlayPosVb_ || !skeletonOverlayUvVb_ || skeletonOverlayVertexCap_ < neededVerts) {
    skeletonOverlayPosVb_.Reset();
    skeletonOverlayUvVb_.Reset();
    const UINT cap = std::max<UINT>(neededVerts + 64u, 256u);
    D3D11_BUFFER_DESC pbd = {};
    pbd.ByteWidth = cap * 2u * sizeof(float);
    pbd.Usage = D3D11_USAGE_DYNAMIC;
    pbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    pbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateBuffer(&pbd, nullptr, &skeletonOverlayPosVb_))) return;

    std::vector<float> dummyUv(static_cast<size_t>(cap) * 2u, 0.5f);
    D3D11_BUFFER_DESC ubd = {};
    ubd.ByteWidth = cap * 2u * sizeof(float);
    ubd.Usage = D3D11_USAGE_IMMUTABLE;
    ubd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA initU = {dummyUv.data(), 0, 0};
    if (FAILED(device_->CreateBuffer(&ubd, &initU, &skeletonOverlayUvVb_))) return;
    skeletonOverlayVertexCap_ = cap;
  }

  D3D11_MAPPED_SUBRESOURCE mapped = {};
  if (FAILED(context_->Map(skeletonOverlayPosVb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
  float* dst = static_cast<float*>(mapped.pData);
  for (const auto& seg : skeletonOverlaySegs_) {
    *dst++ = seg.x0; *dst++ = seg.y0;
    *dst++ = seg.x1; *dst++ = seg.y1;
  }
  context_->Unmap(skeletonOverlayPosVb_.Get(), 0);

  D3D11_MAPPED_SUBRESOURCE vsM = {};
  if (SUCCEEDED(context_->Map(vsCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &vsM))) {
    VSConstants cb = {};
    cb.canvasSize[0] = curCanvasW_;
    cb.canvasSize[1] = curCanvasH_;
    cb.viewportSize[0] = curViewportW_;
    cb.viewportSize[1] = curViewportH_;
    cb.pan[0] = curPanX_;
    cb.pan[1] = curPanY_;
    cb.zoom = curZoom_;
    std::memcpy(vsM.pData, &cb, sizeof(cb));
    context_->Unmap(vsCb_.Get(), 0);
    vsCbValid_ = false;
  }
  D3D11_MAPPED_SUBRESOURCE psM = {};
  if (SUCCEEDED(context_->Map(psCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &psM))) {
    PSConstants cb = {};
    cb.opacity = 0.92f;
    cb.mode = 1;
    std::memcpy(psM.pData, &cb, sizeof(cb));
    context_->Unmap(psCb_.Get(), 0);
    psCbValid_ = false;
  }

  const float bf[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  context_->OMSetBlendState(blendWire_.Get(), bf, 0xFFFFFFFF);
  context_->OMSetDepthStencilState(dsDisabled_.Get(), 0);
  context_->VSSetShader(vs_.Get(), nullptr, 0);
  context_->PSSetShader(ps_.Get(), nullptr, 0);
  ID3D11Buffer* vcb = vsCb_.Get();
  ID3D11Buffer* pcb = psCb_.Get();
  context_->VSSetConstantBuffers(0, 1, &vcb);
  context_->PSSetConstantBuffers(0, 1, &pcb);
  context_->IASetInputLayout(inputLayout_.Get());
  ID3D11Buffer* vbs[2] = {skeletonOverlayPosVb_.Get(), skeletonOverlayUvVb_.Get()};
  const UINT strides[2] = {sizeof(float) * 2u, sizeof(float) * 2u};
  const UINT offsets[2] = {0u, 0u};
  context_->IASetVertexBuffers(0, 2, vbs, strides, offsets);
  context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
  context_->Draw(neededVerts, 0);

  ID3D11Buffer* mainVbs[2] = {sharedPosBuffer_.Get(), sharedUvBuffer_.Get()};
  context_->IASetVertexBuffers(0, 2, mainVbs, strides, offsets);
}

nlohmann::json LangRigEngine::GetStatusJson(float currentFps) const {
  nlohmann::json exprs = nlohmann::json::array();
  for (const auto& e : manifest_.expressions) exprs.push_back(e.id);
  const auto pathU8 = currentModelPath_.u8string();
  const std::string pathStr(pathU8.begin(), pathU8.end());
  const auto psdU8 = currentSourcePsdPath_.u8string();
  const std::string psdStr(psdU8.begin(), psdU8.end());
  const auto cacheU8 = currentPartsCacheDir_.u8string();
  const std::string cacheStr(cacheU8.begin(), cacheU8.end());
  const double vramEstMB = std::round((static_cast<double>(vramEstimateBytes_) / (1024.0 * 1024.0)) * 10.0) / 10.0;
  const double savedCropMB = std::round((static_cast<double>(savedVramCropBytes_) / (1024.0 * 1024.0)) * 10.0) / 10.0;
  const double savedBakeMB = std::round((static_cast<double>(savedVramBakeBytes_) / (1024.0 * 1024.0)) * 10.0) / 10.0;
  const double staticCacheMB = std::round((static_cast<double>(staticCacheVramBytes_) / (1024.0 * 1024.0)) * 10.0) / 10.0;
  return {
      {"renderer", moc3Active_ ? "LangRig Native + Zero-DLL .moc3 D3D11" : "LangRig Native (C++20 / Direct3D 11)"},
      {"engine", moc3Active_ ? "LangRig v1 (Native .moc3 Runtime)" : "LangRig v1"},
      {"moc3RuntimeActive", moc3Active_},
      {"moc3Version", (moc3Active_ && moc3Model_) ? static_cast<int>(moc3Model_->GetMocVersion()) : 0},
      {"moc3PhysicsGroups", static_cast<int>(moc3Physics_.GetGroupCount())},
      {"moc3MotionCount", static_cast<int>(moc3Motion_.GetMotionCount())},
      {"activeExpression", activeExpression_},
      {"activeExpressions", activeExpressions_},
      {"format", manifest_.format},
      {"rigVersion", manifest_.rigVersion},
      {"hotReloadCount", hotReloadCount_},
      {"wasm", false},
      {"coreLoaded", true},
      {"coreStaticLinked", true},
      {"coreVersion", 10000},
      {"coreDllPath", "Native C++20 LangRig D3D11 (Zero Cubism SDK)"},
      {"message", modelLoaded_ ? (moc3Active_ ? "LangRig v1 Native Zero-DLL .moc3 D3D11 Active" : "LangRig v1 Native D3D11 Active") : "No .l2rig.json model loaded"},
      {"modelLoaded", modelLoaded_},
      {"modelPath", pathStr},
      {"sourcePsd", psdStr},
      {"partsCacheDir", cacheStr},
      {"partsCacheHit", lastLoadWasCacheHit_},
      {"modelName", manifest_.modelName},
      {"parameterCount", (moc3Active_ && moc3Model_) ? moc3Model_->GetParameterCount() : static_cast<int>(kParamCount)},
      {"partCount", static_cast<int>(parts_.size())},
      {"drawableCount", static_cast<int>(parts_.size())},
      {"textureCount", moc3Active_ ? static_cast<int>(moc3Textures_.size()) : static_cast<int>(parts_.size())},
      {"maxTextureSize", viewCfg_.maxTextureSize},
      {"vramEstimateMB", vramEstMB},
      {"croppedPartCount", croppedPartCount_},
      {"savedVramCropMB", savedCropMB},
      {"bakeCoMovingStacks", viewCfg_.bakeCoMovingStacks},
      {"bakedStackCount", bakedStackCount_},
      {"bakedPartCount", bakedPartCount_},
      {"savedVramBakeMB", savedBakeMB},
      {"staticCacheEnabled", viewCfg_.staticCacheEnabled},
      {"staticCacheHitBands", lastFrameStaticCacheHitBands_},
      {"staticCacheSkippedDraws", lastFrameStaticCacheSkippedDraws_},
      {"staticCacheSkippedDeforms", lastFrameSkippedDeforms_},
      {"staticCacheVramMB", staticCacheMB},
      {"dualOutputShared", lastFrameSharedDualOutput_},
      {"postFxActive", postFx_.IsActive(false)},
      {"postFxPreset", postFx_.GetConfig().preset},
      {"hasSkeleton", skeleton_.HasSkeleton()},
      {"boneCount", static_cast<int>(skeleton_.BoneCount())},
      {"showSkeletonOverlay", viewCfg_.showSkeletonOverlay},
      {"expressions", exprs},
      {"smoothPanX", smoothCamInitialized_ ? smoothPanX_ : viewCfg_.panX},
      {"smoothPanY", smoothCamInitialized_ ? smoothPanY_ : viewCfg_.panY},
      {"smoothZoom", smoothCamInitialized_ ? smoothZoom_ : viewCfg_.zoom},
      {"dragActive", dragMotionActive_},
      {"fps", std::round(currentFps * 10.0f) / 10.0f},
  };
}

nlohmann::json LangRigEngine::GetVramBreakdownJson() const {
  auto toMB = [](uint64_t b) {
    return std::round((static_cast<double>(b) / (1024.0 * 1024.0)) * 100.0) / 100.0;
  };
  uint64_t partsTexBytes = 0;
  uint32_t livePartTexCount = 0;
  for (const auto& p : parts_) {
    if (p.texture.texture) {
      partsTexBytes += (static_cast<uint64_t>(p.texture.width) * p.texture.height * 4ull * 4ull) / 3ull;
      livePartTexCount++;
    }
  }
  uint64_t bakedBytes = 0;
  for (const auto& st : bakedStacks_) {
    if (st.bakedTex) {
      bakedBytes += (static_cast<uint64_t>(st.texW) * st.texH * 4ull * 4ull) / 3ull;
    }
  }
  uint64_t auxDsvBytes = 0;
  uint64_t auxClipBytes = 0;
  uint64_t auxBackdropBytes = 0;
  uint64_t staticBandBytes = 0;
  nlohmann::json auxSlots = nlohmann::json::array();
  for (const auto& slot : auxTargets_) {
    if (slot.w == 0 || slot.h == 0) continue;
    const uint64_t dB = slot.dsvTex ? (static_cast<uint64_t>(slot.w) * slot.h * 4ull) : 0ull;
    const uint64_t cB = slot.clipTex ? (static_cast<uint64_t>(slot.w) * slot.h * 1ull) : 0ull;  // R8_UNORM
    const uint64_t bdB = slot.backdropTex ? (static_cast<uint64_t>(slot.w) * slot.h * 4ull) : 0ull;
    uint64_t sbB = 0;
    for (const auto& b : slot.staticBands) {
      if (b.tex) sbB += static_cast<uint64_t>(b.texW) * b.texH * 4ull;
    }
    auxDsvBytes += dB;
    auxClipBytes += cB;
    auxBackdropBytes += bdB;
    staticBandBytes += sbB;
    auxSlots.push_back({
        {"width", slot.w},
        {"height", slot.h},
        {"dsvMB", toMB(dB)},
        {"clipMB", toMB(cB)},
        {"backdropMB", toMB(bdB)},
        {"staticBandsMB", toMB(sbB)},
    });
  }
  const uint64_t postFxBytes = postFx_.GetAllocatedVramBytes();
  uint64_t geomBytes = 0;
  if (sharedPosBuffer_) geomBytes += totalVertices_ * sizeof(float) * 2;
  if (sharedUvBuffer_) geomBytes += totalVertices_ * sizeof(float) * 2;
  if (sharedIndexBuffer_) {
    for (const auto& p : parts_) geomBytes += static_cast<uint64_t>(p.indexCount) * sizeof(uint32_t);
  }
  if (sharedWireIndexBuffer_) {
    for (const auto& p : parts_) geomBytes += static_cast<uint64_t>(p.wireIndexCount) * sizeof(uint32_t);
  }
  const uint64_t obsCapBytes =
      (obsCapRtTex_ ? static_cast<uint64_t>(obsCapW_) * obsCapH_ * 4ull : 0ull) +
      (obsCapStagingTex_ ? static_cast<uint64_t>(obsCapW_) * obsCapH_ * 4ull : 0ull);
  const uint64_t engineTotal =
      partsTexBytes + bakedBytes + auxDsvBytes + auxClipBytes + auxBackdropBytes +
      staticBandBytes + postFxBytes + geomBytes + obsCapBytes;
  return {
      {"partsTexturesMB", toMB(partsTexBytes)},
      {"livePartTextureCount", livePartTexCount},
      {"bakedStacksMB", toMB(bakedBytes)},
      {"bakedStackCount", bakedStackCount_},
      {"auxDsvMB", toMB(auxDsvBytes)},
      {"auxClipMB", toMB(auxClipBytes)},
      {"auxBackdropMB", toMB(auxBackdropBytes)},
      {"staticBandCacheMB", toMB(staticBandBytes)},
      {"postFxTargetsMB", toMB(postFxBytes)},
      {"geometryBuffersMB", toMB(geomBytes)},
      {"obsCaptureMB", toMB(obsCapBytes)},
      {"engineOwnedTotalMB", toMB(engineTotal)},
      {"auxSlots", auxSlots},
      {"totalVertices", totalVertices_},
      {"elapsedSec", std::round(elapsedSec_ * 1000.0) / 1000.0},
      {"lastDeformedParts", lastFrameDeformedParts_},
      {"lastDeformedVerts", lastFrameDeformedVerts_},
      {"lastDirtyDomains", lastFrameDirtyDomains_},
      {"totalStepFrames", totalStepFrames_},
      {"zeroSubmitSkipFrames", zeroSubmitSkipFrames_},
      {"physMs", std::round(lastPhysMs_ * 1000.0f) / 1000.0f},
      {"prepKinMs", std::round(lastPrepKinMs_ * 1000.0f) / 1000.0f},
      {"deformLoopMs", std::round(lastDeformLoopMs_ * 1000.0f) / 1000.0f},
      {"postDeformMs", std::round(lastPostDeformMs_ * 1000.0f) / 1000.0f},
  };
}

void LangRigEngine::PatchLivePerfIntoJson(nlohmann::json& j) const {
  if (!j.is_object()) return;
  j["elapsedSec"] = std::round(elapsedSec_ * 1000.0) / 1000.0;
  j["lastDeformedParts"] = lastFrameDeformedParts_;
  j["lastDeformedVerts"] = lastFrameDeformedVerts_;
  j["lastDirtyDomains"] = lastFrameDirtyDomains_;
  j["totalStepFrames"] = totalStepFrames_;
  j["zeroSubmitSkipFrames"] = zeroSubmitSkipFrames_;
  j["physMs"] = std::round(lastPhysMs_ * 1000.0f) / 1000.0f;
  j["prepKinMs"] = std::round(lastPrepKinMs_ * 1000.0f) / 1000.0f;
  j["deformLoopMs"] = std::round(lastDeformLoopMs_ * 1000.0f) / 1000.0f;
  j["postDeformMs"] = std::round(lastPostDeformMs_ * 1000.0f) / 1000.0f;
}

// ---------------------------------------------------------------------------
// Frame Kinematics & Vertex Deformation (1:1 port of webglRenderer.ts)
// ---------------------------------------------------------------------------

void LangRigEngine::DrawCheckerboardBackdrop(
    ID3D11RenderTargetView* targetRtv,
    uint32_t width,
    uint32_t height,
    bool darkTheme) {
  if (!context_ || !targetRtv || !blitVs_ || !blitPs_ || !blitCb_ || width == 0 || height == 0) return;
  ID3D11ShaderResourceView* nullSrvs[3] = {nullptr, nullptr, nullptr};
  context_->PSSetShaderResources(0, 3, nullSrvs);
  context_->OMSetRenderTargets(1, &targetRtv, nullptr);
  context_->OMSetDepthStencilState(dsDisabled_.Get(), 0);
  const float bf[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  context_->OMSetBlendState(blendReplace_.Get(), bf, 0xFFFFFFFF);
  D3D11_VIEWPORT vp = {0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
  context_->RSSetViewports(1, &vp);
  context_->RSSetState(rastState_.Get());
  context_->IASetInputLayout(nullptr);
  context_->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);
  context_->IASetIndexBuffer(nullptr, DXGI_FORMAT_R32_UINT, 0);
  context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

  D3D11_MAPPED_SUBRESOURCE mapped = {};
  if (SUCCEEDED(context_->Map(blitCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
    BlitCBData cb = {};
    cb.blitFlags[2] = 1.0f;   // procedural checkerboard mode
    cb.blitFlags[3] = 16.0f;  // 16 physical px cells (~12-14 logical px)
    if (darkTheme) {
      cb.checkerLight[0] = 0x1F / 255.0f; cb.checkerLight[1] = 0x24 / 255.0f; cb.checkerLight[2] = 0x2D / 255.0f; cb.checkerLight[3] = 1.0f;
      cb.checkerDark[0]  = 0x15 / 255.0f; cb.checkerDark[1]  = 0x19 / 255.0f; cb.checkerDark[2]  = 0x20 / 255.0f; cb.checkerDark[3]  = 1.0f;
    } else {
      cb.checkerLight[0] = 0xEB / 255.0f; cb.checkerLight[1] = 0xEE / 255.0f; cb.checkerLight[2] = 0xF5 / 255.0f; cb.checkerLight[3] = 1.0f;
      cb.checkerDark[0]  = 0xDC / 255.0f; cb.checkerDark[1]  = 0xE1 / 255.0f; cb.checkerDark[2]  = 0xEC / 255.0f; cb.checkerDark[3]  = 1.0f;
    }
    std::memcpy(mapped.pData, &cb, sizeof(cb));
    context_->Unmap(blitCb_.Get(), 0);
  }
  context_->VSSetShader(blitVs_.Get(), nullptr, 0);
  context_->PSSetShader(blitPs_.Get(), nullptr, 0);
  ID3D11Buffer* bcb = blitCb_.Get();
  context_->PSSetConstantBuffers(0, 1, &bcb);
  context_->Draw(3, 0);
  lastBoundSrv0_ = nullptr;
}

void LangRigEngine::Rotate2D(float x, float y, float px, float py, float rad, float& outX, float& outY) const {
  if (std::fabs(rad) < 1e-7f) {
    outX = x;
    outY = y;
    return;
  }
  const float dx = x - px;
  const float dy = y - py;
  float s = 0.0f, c = 1.0f;
  FastSinCos(rad, s, c);
  outX = px + dx * c - dy * s;
  outY = py + dx * s + dy * c;
}

inline void Rotate2DCS(float x, float y, float px, float py, float c, float s, float& outX, float& outY) {
  const float dx = x - px;
  const float dy = y - py;
  outX = px + dx * c - dy * s;
  outY = py + dx * s + dy * c;
}

void LangRigEngine::ApplyBustField(float x, float y, float& outX, float& outY) const {
  if (x <= fBustBoxMinX_ || x >= fBustBoxMaxX_ || y <= fBustBoxMinY_ || y >= fBustBoxMaxY_) {
    outX = x;
    outY = y;
    return;
  }
  float sdx = 0.0f, sdy = 0.0f, wsum = 0.0f;
  for (int side = 0; side < 2; ++side) {
    const float cx = side == 0 ? fBustLX_ : fBustRX_;
    const float cy = side == 0 ? fBustLY_ : fBustRY_;
    const float lx = (x - cx) * fBustInvRx_;
    const float ly = (y - cy) * fBustInvRy_;
    const float d2 = lx * lx + ly * ly;
    if (d2 >= 1.0f) continue;
    const float f = 1.0f - d2;
    const float w = f * f;
    const float t = Clamp01((ly + 1.0f) * 0.625f);
    const float hang = 0.35f + 0.65f * t * t * (3.0f - 2.0f * t);
    const float wh = w * hang;
    sdx += fBustDX_ * wh - lx * fBustRx_ * fBustSquash_ * 0.5f * wh;
    sdy += fBustDY_ * wh + ly * fBustRy_ * fBustSquash_ * wh;
    wsum += w;
  }
  if (wsum > 1.0f) {
    const float invW = 1.0f / wsum;
    sdx *= invW;
    sdy *= invW;
  }
  outX = x + sdx;
  outY = y + sdy;
}

void LangRigEngine::EvalBodyPoint(
    float xIn, float yIn, float depthParallax, bool applyBreathLift, float& outX, float& outY) const {
  const float uw = ClampF((fBodyPivotY_ - yIn) * fInvUpperSpan_, 0.0f, 1.05f);
  float chest = 0.0f;
  float lift = fBy_ * 8.5f * uw;
  if (fInvChestSpan_ > 0.0f) {
    const float tc = Clamp01(1.0f - (yIn - fNeckBase0Y_) * fInvChestSpan_);
    chest = tc * tc * (3.0f - 2.0f * tc);
    const float tu = std::min(1.0f, uw * (1.0f / kBodyUpper));
    const float upper = tu * tu * (3.0f - 2.0f * tu);
    lift = upper * fBodyLiftCoeff_;
  }
  float nx = xIn + fBx_ * 16.0f * uw * depthParallax * (1.0f - chest);
  float ny = yIn - lift * depthParallax - (applyBreathLift ? fBreath_ * 7.2f * uw : 0.0f);
  if (fBodyShrinkX_ > 0.0f) {
    nx = fBodyPivotX_ + (nx - fBodyPivotX_) * (1.0f - fBodyShrinkX_ * uw);
  }
  if (fInvChestSpan_ > 0.0f && chest > 0.0f) {
    const float lateral = xIn - fNeckBase0X_;
    nx += chest * lateral * fBodyShoulderXCoeff_;
    ny += chest * (shoulderSlope_ * lateral - shoulderLift_);
  }
  if (std::fabs(fBodyRollCoeff_) < 1e-7f) {
    outX = nx;
    outY = ny;
    return;
  }
  const float uwRoll = std::min(1.0f, 0.32f + 0.68f * uw);
  Rotate2D(nx, ny, fBodyPivotX_, fBodyPivotY_, fBodyRollCoeff_ * uwRoll, outX, outY);
}

void LangRigEngine::ApplyHeadTransformSkull(
    SkullSurface& sk, PartRole sRole,
    float x, float y, float depthParallaxX, float depthParallaxY, float perspScale,
    bool facialFeature, float& outX, float& outY) const {
  if (sk.active) {
    sk.Project(x, y, sRole, facialFeature);
    const float dx = sk.x - fHeadBase0X_;
    const float dy = sk.y - fHeadBase0Y_;
    outX = fLiveHeadPivotX_ + dx * fCosHeadRoll_ - dy * fSinHeadRoll_;
    outY = fLiveHeadPivotY_ + dx * fSinHeadRoll_ + dy * fCosHeadRoll_;
    return;
  }
  const float ps = fHead9AxisParallaxScale_;
  float rx = x - fHeadBase0X_ + fAx_ * 14.5f * depthParallaxX * ps;
  float ry = y - fHeadBase0Y_ - fAy_ * 10.5f * depthParallaxY * ps;
  const float shrinkX = 1.0f - std::fabs(fAx_) * perspScale * ps;
  const float rxNorm = rx * (1.0f / 180.0f);
  const float symCurveY = -(rxNorm * rxNorm) * fAy_ * 2.2f * depthParallaxX * ps;
  rx *= shrinkX;
  ry += symCurveY;
  outX = fLiveHeadPivotX_ + rx * fCosHeadRoll_ - ry * fSinHeadRoll_;
  outY = fLiveHeadPivotY_ + rx * fSinHeadRoll_ + ry * fCosHeadRoll_;
}

void LangRigEngine::ApplyHeadTransform(
    float x, float y, float depthParallaxX, float depthParallaxY, float perspScale,
    bool facialFeature, float& outX, float& outY) {
  SkullSurface& sk = gTlsSkull ? *gTlsSkull : skull_;
  const PartRole sRole = gTlsSkull ? gTlsSkullRole : skullRole_;
  ApplyHeadTransformSkull(sk, sRole, x, y, depthParallaxX, depthParallaxY, perspScale, facialFeature, outX, outY);
}

void LangRigEngine::ApplyHairTransformSkull(
    SkullSurface& sk, PartRole sRole,
    float x, float y, float rootWeight, float depthX, float depthY, float perspective,
    float& outX, float& outY) const {
  ApplyHeadTransformSkull(
      sk, sRole, x, y,
      depthX + (kCrownDepthX - depthX) * rootWeight,
      depthY + (kCrownDepthY - depthY) * rootWeight,
      perspective + (kCrownPerspective - perspective) * rootWeight,
      false, outX, outY);
}

void LangRigEngine::ApplyHairTransform(
    float x, float y, float rootWeight, float depthX, float depthY, float perspective,
    float& outX, float& outY) {
  SkullSurface& sk = gTlsSkull ? *gTlsSkull : skull_;
  const PartRole sRole = gTlsSkull ? gTlsSkullRole : skullRole_;
  ApplyHairTransformSkull(sk, sRole, x, y, rootWeight, depthX, depthY, perspective, outX, outY);
}

void LangRigEngine::RelaxHair(
    float restY, float relaxFactor, bool isBackHair, float& ioX, float& ioY) const {
  if (fHairSpan_ <= 0.0f || relaxFactor <= 0.0f || std::fabs(fTotalHeadRoll_) < 1e-5f) return;
  // Crown/scalp stays 100% locked to the head; lengths below the jaw/neck smoothly
  // counter-rotate toward vertical gravity in 2D so wide long hair drapes naturally
  // downward instead of swinging out sideways or lifting like a rigid seesaw.
  const float startY = isBackHair ? (fHeadBase0Y_ - 0.10f * fHairSpan_) : (fNeckBase0Y_ - 0.12f * fHairSpan_);
  const float rampSpan = (isBackHair ? 2.8f : 1.55f) * fHairSpan_;
  const float t = Clamp01((restY - startY) / rampSpan);
  if (t <= 0.0f) return;
  const float weight = t * t * (3.0f - 2.0f * t);
  const float counterAngle = -fTotalHeadRoll_ * weight * ClampF(relaxFactor, 0.0f, 1.0f);
  float rx = 0.0f, ry = 0.0f;
  Rotate2D(ioX, ioY, fLiveHeadPivotX_, fLiveHeadPivotY_, counterAngle, rx, ry);
  ioX = rx;
  ioY = ry;
}

void LangRigEngine::ApplyNeckDeform(float xIn, float yIn, float& outX, float& outY) const {
  const float neckT = ClampF((fNeckCollarY_ - yIn) / fNeckSpan_, 0.0f, 1.4f);
  if (neckT <= 0.0001f) {
    EvalBodyPoint(xIn, yIn, 1.0f, true, outX, outY);
    return;
  }
  const float clampedT = std::min(1.0f, neckT);
  const float smoothW = clampedT * clampedT * (3.0f - 2.0f * clampedT);
  const float overTab = neckT > 1.0f ? (neckT - 1.0f) : 0.0f;

  float lx = xIn - fNeckBase0X_;
  float ly = yIn - fNeckBase0Y_;
  lx *= 1.0f - overTab * (0.14f + std::fabs(fAx_) * 0.16f);
  ly *= 1.0f + fAy_ * 0.14f * clampedT;
  lx += fNeckFollowX_ * smoothW;

  const float localBend = fNeckRoll_ * smoothW + fAzRad_ * manifest_.kinematics.neck.overTabRoll * overTab;
  float bxLocal = 0.0f, byLocal = 0.0f;
  Rotate2D(lx, ly, 0.0f, 0.0f, localBend, bxLocal, byLocal);

  float rx = 0.0f, ry = 0.0f;
  Rotate2D(bxLocal, byLocal, 0.0f, 0.0f, fLiveBodyRollAtNeck_ * (1.0f - fNeckUpright_ * smoothW), rx, ry);
  outX = rx + fLiveNeckBaseX_;
  outY = ry + fLiveNeckBaseY_ + fNeckPitchY_ * smoothW;

  const bool hasNeckJoin = manifest_.faceTurn.has_value() && manifest_.faceTurn->hasNeckJoin;
  if (skull_.active && !hasNeckJoin) {
    const float overlap = Clamp01((fNeckCollarY_ - yIn) / (poseSpan_ * 0.72f));
    const float bend = std::fabs(fAx_) * 0.10f + std::max(0.0f, fAy_) * 0.24f + std::fabs(fAzRad_) * 0.09f;
    outX += overlap * fAx_ * poseSpan_ * 0.115f;
    outY -= overlap * bend * poseSpan_;
  }
  if (fCollarPinned_ && smoothW < 1.0f) {
    float bx = 0.0f, by = 0.0f;
    EvalBodyPoint(xIn, yIn, 1.0f, true, bx, by);
    outX = bx + (outX - bx) * smoothW;
    outY = by + (outY - by) * smoothW;
  }
}

float LangRigEngine::JawYAt(float x) const {
  if (!jawCache_.valid) return std::numeric_limits<float>::quiet_NaN();
  const auto& part = parts_[jawCache_.partIdx];
  const auto& b = part.meta.bounds;
  const int n = static_cast<int>(jawCache_.ys.size());
  const float f = ((x - b.x) / b.w) * static_cast<float>(n) - 0.5f;
  const int i0 = static_cast<int>(std::floor(f));
  if (i0 < 0 || i0 + 1 >= n) return std::numeric_limits<float>::quiet_NaN();
  const float t = f - static_cast<float>(i0);
  const float y0 = jawCache_.ys[static_cast<size_t>(i0)];
  const float y1 = jawCache_.ys[static_cast<size_t>(i0 + 1)];
  if (std::isnan(y0) || std::isnan(y1)) return std::numeric_limits<float>::quiet_NaN();
  return b.y + ((y0 * (1.0f - t) + y1 * t) / static_cast<float>(part.alpha.h)) * b.h;
}

float LangRigEngine::LidYAt(bool left, float x, bool bottom) const {
  const auto& c = left ? lidEdgesL_ : lidEdgesR_;
  if (!c.valid) return std::numeric_limits<float>::quiet_NaN();
  const auto& part = parts_[c.partIdx];
  const auto& ys = bottom ? c.bot : c.top;
  const auto& b = part.meta.bounds;
  const int n = static_cast<int>(ys.size());
  const float f = ClampF(((x - b.x) / b.w) * static_cast<float>(n) - 0.5f,
                         static_cast<float>(c.i0), static_cast<float>(c.i1));
  const int k = std::min(c.i1 - 1, static_cast<int>(std::floor(f)));
  const float t = Clamp01(f - static_cast<float>(k));
  const float yy = k < c.i0 ? ys[static_cast<size_t>(c.i0)]
                            : (ys[static_cast<size_t>(k)] * (1.0f - t) + ys[static_cast<size_t>(k + 1)] * t);
  return b.y + (yy / static_cast<float>(part.alpha.h)) * b.h;
}

float LangRigEngine::LidOutside(bool left, float x) const {
  const auto& c = left ? lidEdgesL_ : lidEdgesR_;
  if (!c.valid) return 0.0f;
  const auto& b = parts_[c.partIdx].meta.bounds;
  const float n = static_cast<float>(c.top.size());
  const float xa = b.x + ((static_cast<float>(c.i0) + 0.5f) / n) * b.w;
  const float xb = b.x + ((static_cast<float>(c.i1) + 0.5f) / n) * b.w;
  return std::max({0.0f, xa - x, x - xb});
}

void LangRigEngine::FaceRestToLive(float x, float y, float& outX, float& outY) {
  SkullSurface& sk = gTlsSkull ? *gTlsSkull : skull_;
  float wdx = 0.0f, wdy = 0.0f;
  float chinLock = 1.0f;
  if (fFaceWarpActive_ || !sk.active) {
    const PartRect b = faceBaseIndex_ >= 0 ? parts_[static_cast<size_t>(faceBaseIndex_)].meta.bounds : PartRect{};
    const float u = (x - b.x) / std::max(1e-5f, b.w);
    const float v = (y - b.y) / std::max(1e-5f, b.h);
    if (fFaceWarpActive_) {
      EvalCubicWarpDelta(u, v, faceWarpDx_, faceWarpDy_, wdx, wdy);
    }
    if (!sk.active) {
      const float chinStart = manifest_.kinematics.head.chinLockStartV;
      const float ct = std::max(0.0f, (v - chinStart) / std::max(0.05f, 1.0f - chinStart));
      chinLock = 1.0f - (ct * std::sqrt(ct)) * manifest_.kinematics.head.chinLockStrength;
    }
  }
  ApplyHeadTransformSkull(sk, PartRole::FACE_BASE, x + wdx, y + wdy, 0.42f * chinLock, 0.36f * chinLock, 0.055f, false, outX, outY);
}

void LangRigEngine::MouthShape(
    PartRole role, const PartRect& b, float px, float py, float u, float v, float& outX, float& outY) const {
  const float cx = b.x + b.w * 0.5f;
  if (role == PartRole::MOUTH_POUT) {
    const float sx = std::max(
        0.42f, 0.72f + fMouthFunnel_ * 0.40f - fMouthPucker_ * 0.20f - fMouthPress_ * 0.14f - fMouthShrug_ * 0.08f);
    const float baseSy = 0.52f + fMouthOpen_ * 0.68f + fMouthFunnel_ * 0.16f - fMouthPucker_ * 0.14f;
    const float sy = (baseSy + fMouthUpperUp_ * 0.10f + fMouthLowerDown_ * 0.12f) * (1.0f - fMouthPress_ * 0.30f);
    const float cy = b.y + b.h * 0.5f;
    outX = cx + (px - cx) * sx + fMouthShiftX_ * 0.85f;
    outY = cy + (py - cy) * sy - fMouthShrug_ * 3.0f - fMouthUpperUp_ * 1.6f * (1.0f - v) + fMouthLowerDown_ * 1.8f * v;
    return;
  }
  const float topY = b.y + b.h * 0.24f;
  const float cornerLift = EvalBezierPath1D(u, 1.0f, 0.0f, 0.0f, 1.0f) * (1.0f - v * 0.65f);
  const float fineDeltaY = ComputeFineMouthCavityDeltaY(u, v, fMouthShrug_, fMouthUpperUp_, fMouthLowerDown_);
  outX = cx + (px - cx) * std::max(0.42f, fMouthScaleX_) + fMouthShiftX_;
  outY = topY + (py - topY) * fMouthScaleY_ - fMouthForm_ * 4.2f * cornerLift - fMouthX_ * (u - 0.5f) * 4.8f + fineDeltaY;
}

void LangRigEngine::KeepMouthLine(
    const LoadedPart& part, size_t vertIdx, PartRole role, const PartRect& b,
    float px, float py, float& ioX, float& ioY) const {
  if (part.lineDist.empty()) return;
  const size_t k = vertIdx * 3;
  const float d = part.lineDist[k], nx = part.lineDist[k + 1], ny = part.lineDist[k + 2];
  const float ad = std::fabs(d);
  const float w = ad < 1.5f ? 1.0f : std::max(0.0f, (3.0f - ad) / 1.5f);
  if (w <= 0.0f) return;
  const float mx = ioX, my = ioY;
  const float qx = px - d * nx, qy = py - d * ny, e = 0.5f;
  float ox = 0.0f, oy = 0.0f, ex = 0.0f, ey = 0.0f, fx = 0.0f, fy = 0.0f;
  MouthShape(role, b, qx, qy, (qx - b.x) / b.w, (qy - b.y) / b.h, ox, oy);
  MouthShape(role, b, qx + e, qy, (qx + e - b.x) / b.w, (qy - b.y) / b.h, ex, ey);
  MouthShape(role, b, qx, qy + e, (qx - b.x) / b.w, (qy + e - b.y) / b.h, fx, fy);
  const float a = (ex - ox) / e, c = (ey - oy) / e;
  const float bb = (fx - ox) / e, dd = (fy - oy) / e;
  float tx = dd * nx - c * ny, ty = -bb * nx + a * ny;
  const float tl = std::hypot(tx, ty);
  if (tl > 1e-6f) { tx /= tl; ty /= tl; }
  ioX = mx + w * (ox + d * tx - mx);
  ioY = my + w * (oy + d * ty - my);
}

void LangRigEngine::PrepareFrameKinematics(
    const ParamValues& p, float timeSec, bool active9Axis,
    float shoulderAngleYDeg, float shoulderAngleZDeg) {
  const float W = manifest_.canvasWidth;
  const float H = manifest_.canvasHeight;
  const auto& kin = manifest_.kinematics;

  fHead9AxisActive_ = active9Axis;
  fHead9AxisParallaxScale_ = (active9Axis && manifest_.head9Axis.present && hasBoundHead9AxisGrids_)
                                 ? manifest_.head9Axis.parallaxScale
                                 : 1.0f;
  fTimeSec_ = timeSec;
  fAx_ = p[ParamId::ParamAngleX] / 30.0f;
  fAy_ = p[ParamId::ParamAngleY] / 30.0f;

  for (auto& grp : head9AxisGroups_) {
    grp.active = active9Axis && InterpolateHead9AxisGrid(grp.gridSet, fAx_, fAy_, grp.liveDx, grp.liveDy);
  }

  fAzRad_ = p[ParamId::ParamAngleZ] * kPi / 180.0f;
  fBx_ = p[ParamId::ParamBodyAngleX] / 15.0f;
  fBy_ = p[ParamId::ParamBodyAngleY] / 10.0f;
  fBzRad_ = p[ParamId::ParamBodyAngleZ] * kPi / 180.0f;
  fBreath_ = p[ParamId::ParamBreath];

  fBodyPivotX_ = W * 0.5f;
  fBodyPivotY_ = H * 0.88f;
  fNeckBase0X_ = anchors_.neckBase0X;
  fNeckBase0Y_ = anchors_.neckBase0Y;
  fCollarPinned_ = manifest_.render.collarTop.has_value() && kin.neck.collarPinned;
  fLashBend_ = manifest_.render.lashBend && kin.eyes.lashBend;
  fMouthLine_ = manifest_.render.mouthLine;
  fMouthBend_ = manifest_.render.mouthBend && kin.mouth.continuousBend;
  fChestTopY_ = anchors_.neckBase0Y + 8.0f;
  fNeckCollarY_ = manifest_.render.collarTop.has_value() ? (*manifest_.render.collarTop * H) : fChestTopY_;
  fHeadBase0X_ = anchors_.headBase0X;
  fHeadBase0Y_ = anchors_.headBase0Y;
  fNeckSpan_ = std::max(24.0f, fNeckCollarY_ - fHeadBase0Y_);
  fUpperSpan_ = std::max(1.0f, fBodyPivotY_ - fHeadBase0Y_);
  fInvUpperSpan_ = 1.0f / fUpperSpan_;
  fBodyShrinkX_ = std::fabs(fBx_) * 0.05f;

  PrepareBody6DofFrame(
      body6Dof_,
      p[ParamId::ParamBodyPosX], p[ParamId::ParamBodyPosY], p[ParamId::ParamBodyPosZ],
      W, H, fBodyPivotX_, fBodyPivotY_, fNeckBase0Y_, fUpperSpan_);

  const float eyeSpan = ClampF(
      std::hypot(manifest_.eyeLCenterX - manifest_.eyeRCenterX,
                 manifest_.eyeLCenterY - manifest_.eyeRCenterY),
      40.0f, 120.0f);
  poseSpan_ = (manifest_.faceTurn.has_value() && kin.head.skull3D) ? eyeSpan : 0.0f;
  fHairSpan_ = eyeSpan;

  const float skullAx = fAx_ * fHead9AxisParallaxScale_;
  const float skullAy = fAy_ * fHead9AxisParallaxScale_;
  skull_.Prepare(manifest_, poseSpan_, skullAx, skullAy, kin.head.turnRad, kin.head.turnSqueeze);
  skull_.crownSeal = !active9Axis;
  skull_.profile = faceProfile_.valid ? &faceProfile_ : nullptr;
  const float shAy = shoulderAngleYDeg / 30.0f;
  const float shAzRad = shoulderAngleZDeg * kPi / 180.0f;
  shoulderLift_ = poseSpan_ * 0.06f * shAy * (1.0f - 0.65f * std::min(1.0f, std::fabs(fBy_)));
  skull_.pivotU = poseSpan_ > 0.0f ? (0.075f * skullAx) : 0.0f;
  shoulderSlope_ = shAzRad * 0.135f * (1.0f - std::min(1.0f, std::fabs(fBzRad_) * 4.0f));
  fInvChestSpan_ = poseSpan_ > 0.0f ? (1.0f / (4.6f * poseSpan_)) : 0.0f;
  fBodyLiftCoeff_ = poseSpan_ > 0.0f
                        ? (poseSpan_ * (kBodyBackRise * std::max(0.0f, fBy_) -
                                        kBodyBowSink * std::max(0.0f, -fBy_) -
                                        kBodyRollSink * std::fabs(fBzRad_) * (180.0f / kPi)))
                        : 0.0f;
  fBodyShoulderXCoeff_ = poseSpan_ > 0.0f ? (shoulderLift_ * 0.14f / poseSpan_) : 0.0f;
  fBodyRollCoeff_ = fBzRad_ * 0.52f * (poseSpan_ > 0.0f ? kBodyRollSwing : 1.0f);

  // 1. Live Neck Base & Body Roll
  EvalBodyPoint(fNeckBase0X_, fNeckBase0Y_, 1.0f, true, fLiveNeckBaseX_, fLiveNeckBaseY_);
  const float neckBaseUW = ClampF((fBodyPivotY_ - fNeckBase0Y_) / fUpperSpan_, 0.0f, 1.05f);
  const float neckRollW = std::min(1.0f, 0.32f + 0.68f * neckBaseUW);
  fLiveBodyRollAtNeck_ = fBzRad_ * 0.52f * neckRollW * (poseSpan_ > 0.0f ? kBodyRollSwing : 1.0f);
  fNeckUpright_ = poseSpan_ > 0.0f ? kin.neck.uprightOnBodyRoll : 0.0f;
  const float bodyRollAtHead = fLiveBodyRollAtNeck_ * (1.0f - fNeckUpright_);

  // 2. Live Head Joint at top of neck (uses configurable neck.rollFollow / followX / pitchLengthScale!)
  fNeckRoll_ = fAzRad_ * kin.neck.rollFollow;
  fNeckFollowX_ = fAx_ * (skull_.active ? poseSpan_ * kin.neck.followX : 6.5f);
  skull_.neckU = poseSpan_ > 0.0f ? (fNeckFollowX_ / poseSpan_) : 0.0f;
  const float neckLenScale = 1.0f + fAy_ * (skull_.active ? kin.neck.pitchLengthScale : 0.14f);
  const float neckVecX = fHeadBase0X_ - fNeckBase0X_ + fNeckFollowX_;
  const float neckVecY = (fHeadBase0Y_ - fNeckBase0Y_) * neckLenScale;
  skull_.neckV = poseSpan_ > 0.0f
                     ? (((fHeadBase0Y_ - fNeckBase0Y_) * (neckLenScale - 1.0f) - shoulderLift_) / poseSpan_)
                     : 0.0f;
  skull_.PrepareFrameCache(skullFrameCache_, hasDedicatedBlush_, hasEarRole_);
  Rotate2D(
      fLiveNeckBaseX_ + neckVecX, fLiveNeckBaseY_ + neckVecY,
      fLiveNeckBaseX_, fLiveNeckBaseY_,
      bodyRollAtHead + fNeckRoll_, fLiveHeadPivotX_, fLiveHeadPivotY_);
  fNeckPitchY_ = poseSpan_ * kBodyPitchNeck * fBy_;
  fLiveHeadPivotY_ += fNeckPitchY_;

  fTotalHeadRoll_ = bodyRollAtHead + fAzRad_ * (poseSpan_ > 0.0f ? kin.head.rollScale : 0.78f);
  fCosHeadRoll_ = std::cos(fTotalHeadRoll_);
  fSinHeadRoll_ = std::sin(fTotalHeadRoll_);

  // 3. Expression scalars
  fOpenL_ = ClampF(p[ParamId::ParamEyeLOpen], 0.0f, 1.25f);
  fOpenR_ = ClampF(p[ParamId::ParamEyeROpen], 0.0f, 1.25f);
  fSmileL_ = Clamp01(p[ParamId::ParamEyeLSmile]);
  fSmileR_ = Clamp01(p[ParamId::ParamEyeRSmile]);
  fEyeGazeLX_ = ResolveSideEyeGaze(p[ParamId::ParamEyeBallX], p[ParamId::ParamEyeBallDiffX], true);
  fEyeGazeLY_ = ResolveSideEyeGaze(p[ParamId::ParamEyeBallY], p[ParamId::ParamEyeBallDiffY], true);
  fEyeGazeRX_ = ResolveSideEyeGaze(p[ParamId::ParamEyeBallX], p[ParamId::ParamEyeBallDiffX], false);
  fEyeGazeRY_ = ResolveSideEyeGaze(p[ParamId::ParamEyeBallY], p[ParamId::ParamEyeBallDiffY], false);
  fStarry_ = Clamp01(p[ParamId::ParamEyeStarry]);
  fMouthTongueOut_ = Clamp01(p[ParamId::ParamMouthTongueOut]);
  const float tongueFloor = ComputeTongueMouthOpenFloor(fMouthTongueOut_, kin.mouth.tongueOutMinOpen);
  fMouthOpen_ = std::max(Clamp01(p[ParamId::ParamMouthOpenY]), tongueFloor);
  fMouthForm_ = ClampF(p[ParamId::ParamMouthForm], -1.0f, 1.0f);
  fMouthFunnel_ = Clamp01(p[ParamId::ParamMouthFunnel]);
  fMouthPucker_ = Clamp01(p[ParamId::ParamMouthPucker]);
  fMouthX_ = ClampF(p[ParamId::ParamMouthX], -1.0f, 1.0f);
  fMouthPress_ = Clamp01(p[ParamId::ParamMouthPress]);
  fMouthShrug_ = Clamp01(p[ParamId::ParamMouthShrug]);
  fMouthUpperUp_ = Clamp01(p[ParamId::ParamMouthUpperUp]);
  fMouthLowerDown_ = Clamp01(p[ParamId::ParamMouthLowerDown]);
  fNoseSneer_ = Clamp01(p[ParamId::ParamNoseSneer]);
  fCheekPuff_ = Clamp01(p[ParamId::ParamCheekPuff]);

  fHasVisibleDedicatedTongueOut_ = false;
  for (size_t idx : mouthTongueOutIndices_) {
    if (parts_[idx].meta.visible && parts_[idx].meta.opacity > kMainPassMinOpacity) {
      fHasVisibleDedicatedTongueOut_ = true;
      break;
    }
  }

  fSmileClosedL_ = (fSmileL_ > 0.76f && fOpenL_ < 0.45f) ? ((fSmileL_ - 0.76f) / 0.24f) : 0.0f;
  fSmileClosedR_ = (fSmileR_ > 0.76f && fOpenR_ < 0.45f) ? ((fSmileR_ - 0.76f) / 0.24f) : 0.0f;
  fClosedFactorL_ = std::max(fOpenL_ < 0.32f ? ((0.32f - fOpenL_) / 0.32f) : 0.0f, fSmileClosedL_);
  fClosedFactorR_ = std::max(fOpenR_ < 0.32f ? ((0.32f - fOpenR_) / 0.32f) : 0.0f, fSmileClosedR_);

  if (fMouthBend_ && mouthEdges_.valid) {
    ComputeMouthBendKinematics(
        fMouthOpen_, fMouthForm_, fMouthFunnel_, fMouthPucker_, fMouthX_,
        fMouthPress_, fMouthShrug_, fMouthUpperUp_, fMouthLowerDown_, fMouthBendKin_);
    fOpenAlpha_ = fMouthBendKin_.openAlpha;
    fClosedMouthAlpha_ = 1.0f;
    fPoutBlend_ = 0.0f;
    fMouthScaleX_ = fMouthBendKin_.scaleX;
    fMouthScaleY_ = fMouthBendKin_.sBot;
    fMouthShiftX_ = fMouthBendKin_.shiftX;
  } else {
    const float openT = SmoothStep01(0.08f, 0.28f, fMouthOpen_);
    fOpenAlpha_ = openT;
    fClosedMouthAlpha_ = 1.0f - openT;
    fPoutBlend_ = SmoothStep01(0.28f, 0.55f, std::max(fMouthPucker_, fMouthFunnel_)) *
                  ComputeTonguePoutDamping(fMouthTongueOut_);
    fMouthScaleX_ = 0.86f + fMouthForm_ * 0.28f - fMouthFunnel_ * 0.32f - fMouthPucker_ * 0.38f -
                    fMouthPress_ * 0.14f - fMouthShrug_ * 0.10f + fMouthUpperUp_ * 0.08f + fMouthLowerDown_ * 0.06f;
    fMouthScaleY_ = ComputeFineMouthScaleY(
        fMouthOpen_, fMouthFunnel_, fMouthPucker_, fMouthPress_, fMouthUpperUp_, fMouthLowerDown_);
    fMouthShiftX_ = fMouthX_ * 7.5f;
  }

  fHasDrawnMouthCavity_ = false;
  const float cavScale = fOpenAlpha_ * (1.0f - fPoutBlend_);
  if (cavScale > 0.0f) {
    for (size_t idx : mouthCavityIndices_) {
      if (parts_[idx].meta.visible && parts_[idx].meta.opacity * cavScale > kMainPassMinOpacity) {
        fHasDrawnMouthCavity_ = true;
        break;
      }
    }
  }
  fTailTravelActive_ = std::fabs(p[ParamId::ParamTailSway]) > 0.002f || p[ParamId::ParamTailWag] > 0.002f;

  const float bustX = p[ParamId::ParamBustX];
  const float bustY = p[ParamId::ParamBustY];
  if (manifest_.bust.has_value() && manifest_.bust->amount > 0.0f &&
      std::fabs(bustX) + std::fabs(bustY) > 1e-4f) {
    const auto& bc = *manifest_.bust;
    const float amt = std::min(1.5f, bc.amount);
    fBustActive_ = true;
    fBustLX_ = bc.leftX; fBustLY_ = bc.leftY;
    fBustRX_ = bc.rightX; fBustRY_ = bc.rightY;
    fBustRx_ = bc.radiusX; fBustRy_ = bc.radiusY;
    fBustInvRx_ = 1.0f / std::max(1.0f, bc.radiusX);
    fBustInvRy_ = 1.0f / std::max(1.0f, bc.radiusY);
    fBustBoxMinX_ = std::min(bc.leftX, bc.rightX) - bc.radiusX;
    fBustBoxMaxX_ = std::max(bc.leftX, bc.rightX) + bc.radiusX;
    fBustBoxMinY_ = std::min(bc.leftY, bc.rightY) - bc.radiusY;
    fBustBoxMaxY_ = std::max(bc.leftY, bc.rightY) + bc.radiusY;
    fBustDX_ = bustX * bc.radiusX * 0.20f * amt;
    fBustDY_ = bustY * bc.radiusY * 0.26f * amt;
    fBustSquash_ = bustY * 0.09f * amt;
  } else {
    fBustActive_ = false;
  }

  // 4. Shared 4x4 Bezier Warp Grids
  faceWarpDx_.fill(0.0f);
  faceWarpDy_.fill(0.0f);
  const float puffX = fCheekPuff_ * 12.0f;
  const float jawDrop = fMouthOpen_ * 5.8f + fMouthLowerDown_ * 2.4f - fMouthShrug_ * 2.2f;
  const float midFaceLift = (fNoseSneer_ > 0.0f || fMouthUpperUp_ > 0.0f)
                                ? -(fNoseSneer_ * 2.0f + fMouthUpperUp_ * 1.1f)
                                : 0.0f;
  const float turnCheek = skull_.active ? 0.0f : (fAx_ * 6.2f * fHead9AxisParallaxScale_);
  faceWarpDx_[8] = -puffX + turnCheek * 0.65f;
  faceWarpDx_[9] = -puffX * 0.3f + turnCheek;
  faceWarpDx_[10] = puffX * 0.3f + turnCheek;
  faceWarpDx_[11] = puffX + turnCheek * 0.65f;
  faceWarpDy_[8] = fCheekPuff_ * 2.5f;
  faceWarpDy_[9] = midFaceLift;
  faceWarpDy_[10] = midFaceLift;
  faceWarpDy_[11] = fCheekPuff_ * 2.5f;
  faceWarpDx_[12] = -puffX * 0.4f + turnCheek * 0.22f;
  faceWarpDx_[13] = turnCheek * 0.18f;
  faceWarpDx_[14] = turnCheek * 0.18f;
  faceWarpDx_[15] = puffX * 0.4f + turnCheek * 0.22f;
  faceWarpDy_[13] = jawDrop;
  faceWarpDy_[14] = jawDrop;
  fFaceWarpActive_ = (puffX != 0.0f) || (jawDrop != 0.0f) || (midFaceLift != 0.0f) || (turnCheek != 0.0f);

  backHairWarpDx_.fill(0.0f);
  backHairWarpDy_.fill(0.0f);
  const float s1 = p[ParamId::ParamHairBack1] * 19.0f;
  const float s2 = p[ParamId::ParamHairBack2] * 36.0f;
  const float breathSpread = fBreath_ * 5.2f;
  for (int c = 0; c < 4; ++c) {
    const float side = (static_cast<float>(c) - 1.5f) / 1.5f;
    backHairWarpDx_[static_cast<size_t>(4 + c)] = s1 * 0.5f;
    backHairWarpDx_[static_cast<size_t>(8 + c)] = s1 * 0.95f + side * breathSpread * 0.5f;
    backHairWarpDx_[static_cast<size_t>(12 + c)] = s2 + side * breathSpread;
    backHairWarpDy_[static_cast<size_t>(8 + c)] = -std::fabs(s1) * 0.14f;
    backHairWarpDy_[static_cast<size_t>(12 + c)] = -std::fabs(s2) * 0.19f;
  }

  skirtWarpDx_.fill(0.0f);
  skirtWarpDy_.fill(0.0f);
  const float sway1 = p[ParamId::ParamSkirtSway] * 16.0f;
  const float sway2 = p[ParamId::ParamSkirtSway] * 34.0f;
  const float flare = std::fabs(p[ParamId::ParamSkirtSway]) * 15.0f + fBreath_ * 4.0f;
  for (int c = 0; c < 4; ++c) {
    const float side = (static_cast<float>(c) - 1.5f) / 1.5f;
    skirtWarpDx_[static_cast<size_t>(4 + c)] = sway1 * 0.45f + side * flare * 0.25f;
    skirtWarpDx_[static_cast<size_t>(8 + c)] = sway1 * 0.95f + side * flare * 0.65f;
    skirtWarpDx_[static_cast<size_t>(12 + c)] = sway2 + side * flare;
    skirtWarpDy_[static_cast<size_t>(8 + c)] = -std::fabs(sway1) * 0.12f - side * p[ParamId::ParamSkirtSway] * 3.5f;
    skirtWarpDy_[static_cast<size_t>(12 + c)] = -std::fabs(sway2) * 0.18f - side * p[ParamId::ParamSkirtSway] * 6.0f;
  }
}

void LangRigEngine::DeformPart(LoadedPart& part, const ParamValues& p, bool neckOnly) {
  const PartRole role = part.role;
  const auto& base = part.basePositions;
  auto& dst = part.deformedPositions;
  const auto& uvs = part.uvs;
  const auto& b = part.meta.bounds;

  if (gTlsSkull) {
    gTlsSkullRole = role;
  } else {
    skullRole_ = role;
  }
  const float ax = skull_.active ? 0.0f : fAx_;
  const float axParallax = ax * fHead9AxisParallaxScale_;
  const float ay = fAy_;
  const float bx = fBx_;
  const float bzRad = fBzRad_;
  const float breath = fBreath_;

  float opacity = part.meta.opacity;
  float ledGlow = 0.0f;
  float cheekBlush = 0.0f;
  float sparkleBoost = 0.0f;

  const bool isLeftPart = part.sideSign >= 0.0f;
  const float eyeBallX = isLeftPart ? fEyeGazeLX_ : fEyeGazeRX_;
  const float eyeBallY = isLeftPart ? fEyeGazeLY_ : fEyeGazeRY_;
  const bool hasLidEdge = isLeftPart ? lidEdgesL_.valid : lidEdgesR_.valid;
  const bool lashBends = fLashBend_ && hasLidEdge;
  const float eyeClosedF = lashBends
                               ? (isLeftPart ? fSmileClosedL_ : fSmileClosedR_)
                               : (isLeftPart ? fClosedFactorL_ : fClosedFactorR_);
  const bool useMouthEdges = fMouthBend_ && mouthEdges_.valid;
  const bool mouthLayer = IsExpressionMouthRole(role) && !useMouthEdges;
  const bool lidLayer = IsExpressionLidRole(role, lashBends);
  const bool isFallbackTongue =
      !fHasVisibleDedicatedTongueOut_ &&
      (role == PartRole::MOUTH_TONGUE ||
       (role == PartRole::MOUTH_CAVITY && IsCavityTonguePartId(part.meta.id)));

  // Opacity & shader flags
  if (role == PartRole::EYE_CLOSED) {
    opacity = ComputeClosedEyeOpacity(part.meta.opacity, eyeClosedF);
  } else if (role == PartRole::EYE_SCLERA || role == PartRole::EYE_IRIS || role == PartRole::EYE_PUPIL ||
             role == PartRole::EYE_HIGHLIGHT_MAIN || role == PartRole::EYE_HIGHLIGHT_SUB ||
             role == PartRole::EYE_LASHES_UPPER || role == PartRole::EYE_LASHES_LOWER ||
             role == PartRole::EYE_GENERIC) {
    const float eyeOpenVal = isLeftPart ? fOpenL_ : fOpenR_;
    const bool bentUpper = lashBends && role == PartRole::EYE_LASHES_UPPER;
    const float closedF = (lashBends && role == PartRole::EYE_LASHES_LOWER)
                              ? (isLeftPart ? fClosedFactorL_ : fClosedFactorR_)
                              : eyeClosedF;
    const float closeFade = (eyeOpenVal < 0.16f && !bentUpper) ? std::max(0.0f, (eyeOpenVal - 0.04f) / 0.12f) : 1.0f;
    opacity *= std::max(0.0f, 1.0f - closedF * 1.15f) * closeFade;
  } else if (role == PartRole::EYE_STARRY) {
    opacity = ComputeStarryEyeOpacity(part.meta.opacity, fStarry_, eyeClosedF, isLeftPart ? fOpenL_ : fOpenR_);
  } else if (role == PartRole::EYE_CREASE) {
    opacity *= std::max(0.28f, 1.0f - eyeClosedF * 0.7f);
  }

  if (role == PartRole::MOUTH_CLOSED) {
    opacity *= fClosedMouthAlpha_;
  } else if (role == PartRole::MOUTH_POUT) {
    opacity *= fOpenAlpha_ * fPoutBlend_;
  } else if (role == PartRole::MOUTH_CAVITY) {
    if (IsCavityTonguePartId(part.meta.id)) {
      opacity = ComputeInnerTongueOpacity(
          part.meta.opacity * ComputeMouthPressOpacityScale(fMouthPress_),
          fOpenAlpha_, fPoutBlend_, fMouthTongueOut_,
          fHasVisibleDedicatedTongueOut_, !part.meta.clipBy.empty(), fHasDrawnMouthCavity_);
    } else {
      const bool isLowerLip = StartsWithStr(part.meta.id, "mouth_lip_open");
      if (useMouthEdges && isLowerLip) {
        opacity *= fMouthBendKin_.lowerLipAlpha;
      } else {
        const float pressAlpha = isLowerLip ? 1.0f : ComputeMouthPressOpacityScale(fMouthPress_);
        opacity *= fOpenAlpha_ * (1.0f - fPoutBlend_) * pressAlpha;
      }
    }
  } else if (role == PartRole::MOUTH_TONGUE) {
    opacity = ComputeInnerTongueOpacity(
        part.meta.opacity * ComputeMouthPressOpacityScale(fMouthPress_),
        fOpenAlpha_, fPoutBlend_, fMouthTongueOut_,
        fHasVisibleDedicatedTongueOut_, !part.meta.clipBy.empty(), fHasDrawnMouthCavity_);
  } else if (role == PartRole::MOUTH_TONGUE_OUT) {
    opacity = ComputeTongueOutPartOpacity(part.meta.opacity, fMouthTongueOut_, fOpenAlpha_);
  } else if (role == PartRole::MOUTH_TEETH) {
    opacity = manifest_.kinematics.mouth.noTeeth
                  ? 0.0f
                  : opacity * fOpenAlpha_ * (1.0f - fPoutBlend_) *
                        ComputeMouthTeethOpacityFactor(fMouthPucker_, fMouthFunnel_, fMouthPress_, fMouthUpperUp_);
  } else if (role == PartRole::MOUTH_GENERIC) {
    opacity *= std::max(0.15f, fOpenAlpha_) * ComputeMouthPressOpacityScale(fMouthPress_);
  }

  if (part.isGlowOverlay) {
    const float g = std::max(0.0f, p[ParamId::ParamCatEarGlow]);
    const float shimmer = g > 0.12f ? 0.07f * std::sin(fTimeSec_ * 3.1f + part.glowPhase) : 0.0f;
    opacity *= Clamp01(g + shimmer * 0.5f);
    ledGlow = std::max(0.0f, (g - 0.35f) * 1.1f + shimmer);
  } else if (role == PartRole::CAT_EAR) {
    ledGlow = part.hasPairedGlowOverlay ? 0.0f : std::max(0.0f, (p[ParamId::ParamCatEarGlow] - 0.45f) * 0.95f);
  }
  if (role == PartRole::BUTTERFLY) {
    sparkleBoost = 0.25f + (fSmileL_ + fSmileR_) * 0.2f + std::fabs(p[ParamId::ParamCatEarBounce]) * 0.35f;
  }
  if (role == PartRole::FACE_BASE) {
    cheekBlush = hasDedicatedBlush_ ? 0.0f : std::max(0.0f, p[ParamId::ParamCheek]);
  }
  if (role == PartRole::BLUSH) {
    opacity *= ClampF(0.2f + p[ParamId::ParamCheek] * 0.68f, 0.15f, 0.88f);
  }
  if (role == PartRole::EYE_HIGHLIGHT_MAIN || role == PartRole::EYE_HIGHLIGHT_SUB || role == PartRole::EYE_STARRY) {
    sparkleBoost = 0.7f + (fSmileL_ + fSmileR_) * 0.35f + fStarry_ * 0.45f;
  } else if (part.isIrisGlow) {
    sparkleBoost = 0.42f + (fSmileL_ + fSmileR_) * 0.25f + fStarry_ * 0.35f;
  } else if (part.isTailGlow) {
    sparkleBoost = 0.22f + std::fabs(p[ParamId::ParamTailSway]) * 0.25f;
  }
  if (role == PartRole::NECK_SHADOW && !fCollarPinned_) {
    opacity *= ClampF(0.72f - ay * 0.35f, 0.35f, 1.0f);
  }
  if (part.meta.angleOpacity.has_value()) {
    // Evaluate angle-driven layering (e.g., face passing in front of far-side cheek hair)
    // in both 9-axis and pure 3D skull turn modes so head turns always respect depth occlusion.
    opacity *= EvaluateAngleOpacity(*part.meta.angleOpacity, p[ParamId::ParamAngleX], p[ParamId::ParamAngleY], true);
  }
  if (!part.meta.slot.empty() && !skeleton_.IsPartAttachmentVisible(part.meta.slot, part.meta.attachment)) {
    opacity = 0.0f;
  }

  // Pure Spine-mode direct skeletal fast path (skips Live2D skull/body heuristics, runs direct AVX2 LBS/FK!)
  if (skeleton_.HasSkeleton() && !part.skinHybrid && (part.hasLbsSkinning || part.rigidBoneIndex >= 0)) {
    const size_t nVerts = part.vertCount;
    if (!forceDeformZeroOpacity_ && opacity <= kMainPassMinOpacity && !part.isReferencedByOther && part.hasValidDeform) {
      part.liveOpacity = opacity;
      part.liveLedGlow = ledGlow;
      part.liveCheekBlush = cheekBlush;
      part.liveSparkleBoost = sparkleBoost;
      return;
    }
    const size_t padVerts = ((nVerts + 7u) & ~size_t(7u)) + 8u;
    static thread_local std::vector<float> tlsSpineTmpX;
    static thread_local std::vector<float> tlsSpineTmpY;
    if (tlsSpineTmpX.size() < padVerts) {
      tlsSpineTmpX.resize(padVerts);
      tlsSpineTmpY.resize(padVerts);
    }
    float* tmpX = tlsSpineTmpX.data();
    float* tmpY = tlsSpineTmpY.data();
    if (part.hasLbsSkinning) {
      SkinVerticesLbs4Batch(
          skeleton_.WorldMatrices(), skeleton_.BoneCount(),
          part.skinBoneIdx0.data(), part.skinBoneIdx1.data(), part.skinBoneIdx2.data(), part.skinBoneIdx3.data(),
          part.skinLocalX0.data(), part.skinLocalY0.data(), part.skinWeight0.data(),
          part.skinLocalX1.data(), part.skinLocalY1.data(), part.skinWeight1.data(),
          part.skinLocalX2.data(), part.skinLocalY2.data(), part.skinWeight2.data(),
          part.skinLocalX3.data(), part.skinLocalY3.data(), part.skinWeight3.data(),
          nullptr, nullptr, tmpX, tmpY, nVerts);
    } else {
      std::memcpy(tmpX, part.baseX.data(), nVerts * sizeof(float));
      std::memcpy(tmpY, part.baseY.data(), nVerts * sizeof(float));
      TransformRigidBone2DBatch(
          skeleton_.DeltaMatrices()[static_cast<size_t>(part.rigidBoneIndex)],
          nullptr, nullptr, tmpX, tmpY, nVerts);
    }
    ScatterDeformedPosBatch(
        tmpX, tmpY, dst.data(),
        sharedStagingPos_.data() + static_cast<size_t>(part.baseVertexLocation) * 2,
        nVerts);
    part.liveOpacity = opacity;
    part.liveLedGlow = ledGlow;
    part.liveCheekBlush = cheekBlush;
    part.liveSparkleBoost = sparkleBoost;
    return;
  }

  // Zero-opacity unreferenced part skip: skips vertex math on ~15-20 hidden layers once initialized
  // Disabled during exact pose export sampling (forceDeformZeroOpacity_) so hidden-at-rest parts
  // like mouth_lip_open, mouth_tongue, closed eyelids, and far-side hair receive full Head/Body warps!
  if (!forceDeformZeroOpacity_ && opacity <= kMainPassMinOpacity && !part.isReferencedByOther && part.hasValidDeform) {
    part.liveOpacity = opacity;
    part.liveLedGlow = ledGlow;
    part.liveCheekBlush = cheekBlush;
    part.liveSparkleBoost = sparkleBoost;
    return;
  }

  const float rootX = part.rootX;
  const float rootY = part.rootY;
  const float boxCx = b.x + b.w * 0.5f;
  const float boxCy = b.y + b.h * 0.5f;
  const float strandLag = part.hashPhase * 0.14f;
  const float pScale = part.meta.physicsScale;
  const auto& tailSpine = anchors_.tailSpine;

  const bool isLeftArm = part.sideSign >= 0.0f;
  const float armShX = isLeftArm ? (anchors_.hasArmL ? anchors_.armLRootX : rootX) : (anchors_.hasArmR ? anchors_.armRRootX : rootX);
  const float armShY = isLeftArm ? (anchors_.hasArmL ? anchors_.armLRootY : rootY) : (anchors_.hasArmR ? anchors_.armRRootY : rootY);
  const float armTopY = isLeftArm ? (anchors_.hasArmL ? anchors_.armLTopY : b.y) : (anchors_.hasArmR ? anchors_.armRTopY : b.y);
  const float armH = isLeftArm ? (anchors_.hasArmL ? anchors_.armLH : std::max(1.0f, b.h)) : (anchors_.hasArmR ? anchors_.armRH : std::max(1.0f, b.h));

  const float sideParentRootX = isLeftPart ? (anchors_.hasSideHairL ? anchors_.sideHairLRootX : rootX) : (anchors_.hasSideHairR ? anchors_.sideHairRRootX : rootX);
  const float sideParentRootY = isLeftPart ? (anchors_.hasSideHairL ? anchors_.sideHairLRootY : rootY) : (anchors_.hasSideHairR ? anchors_.sideHairRRootY : rootY);
  const bool hasSideParent = isLeftPart ? anchors_.hasSideHairL : anchors_.hasSideHairR;
  const float sideParentTopY = isLeftPart ? (anchors_.hasSideHairL ? anchors_.sideHairLTopY : b.y) : (anchors_.hasSideHairR ? anchors_.sideHairRTopY : b.y);
  const float sideParentH = isLeftPart ? (anchors_.hasSideHairL ? anchors_.sideHairLH : std::max(1.0f, b.h)) : (anchors_.hasSideHairR ? anchors_.sideHairRH : std::max(1.0f, b.h));

  const float finRootX = role == PartRole::HEAD_FIN
                             ? (isLeftPart ? (anchors_.hasHeadFinL ? anchors_.headFinLRootX : rootX) : (anchors_.hasHeadFinR ? anchors_.headFinRRootX : rootX))
                             : rootX;
  const float finRootY = role == PartRole::HEAD_FIN
                             ? (isLeftPart ? (anchors_.hasHeadFinL ? anchors_.headFinLRootY : rootY) : (anchors_.hasHeadFinR ? anchors_.headFinRRootY : rootY))
                             : rootY;
  const float hdRootX = (!part.isBowHead && anchors_.hasHeaddressBase) ? anchors_.headdressRootX : rootX;
  const float hdRootY = (!part.isBowHead && anchors_.hasHeaddressBase) ? anchors_.headdressRootY : rootY;

  const bool bustSoft = fBustActive_ && part.bustMode == BustMode::SOFT;
  float bustRigidDx = 0.0f, bustRigidDy = 0.0f;
  if (fBustActive_ && part.bustMode == BustMode::RIGID) {
    float tx = 0.0f, ty = 0.0f;
    ApplyBustField(part.bustAnchorX, part.bustAnchorY, tx, ty);
    bustRigidDx = (tx - part.bustAnchorX) * 0.8f;
    bustRigidDy = (ty - part.bustAnchorY) * 0.8f;
  }

  const LoadedHead9AxisGroup* h9Group =
      (fHead9AxisActive_ && part.head9AxisGroupIndex >= 0) ? &head9AxisGroups_[static_cast<size_t>(part.head9AxisGroupIndex)] : nullptr;
  const bool h9GroupActive = h9Group && h9Group->active;
  std::array<float, 16> h9PartDx{}, h9PartDy{};
  const bool h9PartActive =
      fHead9AxisActive_ && part.head9AxisPartGrid != nullptr &&
      InterpolateHead9AxisGrid(*part.head9AxisPartGrid, fAx_, fAy_, h9PartDx, h9PartDy);
  const bool hasH9Warp = h9GroupActive || h9PartActive;

  const auto eg = ResolveEyeGazeConfig(manifest_.render.eyeGaze, isLeftPart ? hasIndependentPupilsL_ : hasIndependentPupilsR_);
  const bool hasIndepPupil = isLeftPart ? hasIndependentPupilsL_ : hasIndependentPupilsR_;
  const int scleraIdx = isLeftPart ? eyeLScleraIndex_ : eyeRScleraIndex_;
  const LoadedPart* scleraPart = scleraIdx >= 0 ? &parts_[static_cast<size_t>(scleraIdx)] : nullptr;

  const float chinStart = manifest_.kinematics.head.chinLockStartV;
  const float chinStr = manifest_.kinematics.head.chinLockStrength;
  const float backRelax = manifest_.kinematics.hair.backGravityRelax;
  const float sideRelax = manifest_.kinematics.hair.sideGravityRelax;

  // Hoist loop-invariant per-part trig, anchors, and kinematics OUTSIDE the per-vertex loop!
  const float sideSign = isLeftPart ? 1.0f : -1.0f;
  const bool usePrecomp = (part.precompVerts.size() == (base.size() >> 1));
  const LoadedPart::PrecompVert* precomp = usePrecomp ? part.precompVerts.data() : nullptr;

  // Hoist part-constant rotations & values by role
  float partRotC = 1.0f, partRotS = 0.0f;
  float armLiveShX = 0.0f, armLiveShY = 0.0f, armRollC = 1.0f, armRollS = 0.0f;
  float propBob = 0.0f, propDrift = 0.0f;
  float hairEffSide1 = 0.0f, hairEffSide2 = 0.0f, hairSideAsym = 1.0f, hairSideParallaxX = 0.76f;
  float hairEffFront = 0.0f, hairBangsPhaseScale = 1.0f;
  float hairBackFreeMix = 0.0f, hairBackSway1 = 0.0f, hairBackSway2 = 0.0f;
  float twSway1 = 0.0f, twSway2 = 0.0f, twOutBreath = 0.0f;
  float tailPos = 0.0f, tailHeight = 0.0f, tailWag = 0.0f, tailSideSign = 1.0f;
  float tailFlipProg = 0.0f, tailFlipScaleX = 1.0f, tailFlipSin = 0.0f;
  float tailEffSway = 0.0f, tailEffBx = 0.0f, tailLocalPos = 0.0f, tailRotBase = 0.0f;
  float tailTravelCos = 1.0f, tailTravelSin = 0.0f, tailTravelAmp = 0.0f;
  float earDroopAmt = 0.0f, earPerkAmt = 0.0f, earPerk = 0.0f, earTwitch = 0.0f, earNearScale = 0.0f;
  float starTwinkle = 1.0f;

  switch (role) {
    case PartRole::STRAP: {
      const float r = -p[ParamId::ParamRibbonSway] * 0.05f * pScale;
      partRotC = std::cos(r); partRotS = std::sin(r);
      break;
    }
    case PartRole::HIP_POUCH: {
      const float r = -(p[ParamId::ParamSkirtSway] * 0.03f + p[ParamId::ParamRibbonSway] * 0.04f);
      partRotC = std::cos(r); partRotS = std::sin(r);
      break;
    }
    case PartRole::WAIST_RIBBON: {
      const float r = -(p[ParamId::ParamSkirtSway] * 0.03f + p[ParamId::ParamRibbonSway] * 0.05f);
      partRotC = std::cos(r); partRotS = std::sin(r);
      break;
    }
    case PartRole::RIBBON: {
      const float r = -p[ParamId::ParamRibbonSway] * 0.06f * pScale;
      partRotC = std::cos(r); partRotS = std::sin(r);
      break;
    }
    case PartRole::TAIL: {
      tailPos = ClampF(p[ParamId::ParamTailPos], -1.0f, 1.0f);
      tailHeight = ClampF(p[ParamId::ParamTailHeight], -1.0f, 1.0f);
      tailWag = Clamp01(p[ParamId::ParamTailWag]);
      const float tailSide = ClampF(p[ParamId::ParamTailSide], -1.0f, 1.0f);
      tailSideSign = tailSpine.dirX >= 0.0f ? 1.0f : -1.0f;
      tailFlipProg = Clamp01(-tailSide * tailSideSign);
      tailFlipScaleX = tailFlipProg <= 0.0f ? 1.0f : (tailFlipProg >= 1.0f ? -1.0f : std::cos(tailFlipProg * kPi));
      tailFlipSin = (tailFlipProg > 0.0f && tailFlipProg < 1.0f) ? std::sin(tailFlipProg * kPi) : 0.0f;
      const float worldXParity = tailFlipScaleX >= 0.0f ? 1.0f : -1.0f;
      tailEffSway = p[ParamId::ParamTailSway] * worldXParity;
      tailEffBx = bx * worldXParity;
      tailLocalPos = tailPos * tailSideSign;
      tailRotBase = -tailEffSway * 0.14f - tailLocalPos * 0.24f - tailHeight * 0.42f * tailSideSign + tailEffBx * 0.06f;
      if (fTailTravelActive_) {
        const float phase = fTimeSec_ * (2.1f + tailWag * 4.2f);
        tailTravelCos = std::cos(phase);
        tailTravelSin = std::sin(phase);
        tailTravelAmp = 2.6f + std::fabs(p[ParamId::ParamTailSway]) * 5.5f + tailWag * 7.5f;
      }
      break;
    }
    case PartRole::ARM_LIMB: {
      const float armParam = isLeftArm ? p[ParamId::ParamArmL] : p[ParamId::ParamArmR];
      const float breathSwing = (breath - 0.5f) * 0.048f * (isLeftArm ? -1.0f : 1.0f);
      const float physicsSwing = -p[ParamId::ParamSkirtSway] * 0.058f;
      const float manualSwing = armParam * 0.25f * (isLeftArm ? -1.0f : 1.0f);
      const float armRot = breathSwing + physicsSwing + manualSwing;
      partRotC = std::cos(armRot); partRotS = std::sin(armRot);
      EvalBodyPoint(armShX, armShY, 1.0f, true, armLiveShX, armLiveShY);
      const float shUw = ClampF((fBodyPivotY_ - armShY) / fUpperSpan_, 0.0f, 1.05f);
      const float shRollW = std::min(1.0f, 0.32f + 0.68f * shUw);
      const float shRoll = bzRad * 0.52f * shRollW * (poseSpan_ > 0.0f ? kBodyRollSwing : 1.0f);
      armRollC = std::cos(shRoll); armRollS = std::sin(shRoll);
      break;
    }
    case PartRole::TWINTAIL: {
      const float asym = (isLeftPart ? 1.06f : 0.94f) * (1.0f + strandLag * 0.25f);
      twSway1 = (p[ParamId::ParamHairBack1] * 22.0f + p[ParamId::ParamHairSide1] * 10.0f) * asym * pScale;
      twSway2 = (p[ParamId::ParamHairBack2] * 48.0f + p[ParamId::ParamHairSide2] * 18.0f) * asym * pScale;
      twOutBreath = sideSign * (breath * 5.5f + std::fabs(p[ParamId::ParamHairBack2]) * 8.0f) * pScale;
      const float r = -p[ParamId::ParamHairBack1] * 0.11f * pScale;
      partRotC = std::cos(r); partRotS = std::sin(r);
      break;
    }
    case PartRole::BUTTERFLY: {
      const float flutter = ((fSmileL_ + fSmileR_) * 0.5f * 0.1f + p[ParamId::ParamCatEarBounce] * 0.19f) * sideSign;
      partRotC = std::cos(flutter); partRotS = std::sin(flutter);
      break;
    }
    case PartRole::BACK_HAIR_WARP:
      hairBackFreeMix = std::min(1.0f, 4.0f * (std::fabs(p[ParamId::ParamHairBack1]) + std::fabs(p[ParamId::ParamHairBack2])));
      break;
    case PartRole::HAIR_BACK_STRAND: {
      const float phaseScale = 1.0f + strandLag * 0.55f;
      hairBackSway1 = p[ParamId::ParamHairBack1] * 18.0f * phaseScale * pScale;
      hairBackSway2 = p[ParamId::ParamHairBack2] * 36.0f * phaseScale * pScale;
      hairBackFreeMix = std::min(1.0f, 4.0f * (std::fabs(p[ParamId::ParamHairBack1]) + std::fabs(p[ParamId::ParamHairBack2])));
      break;
    }
    case PartRole::HAIR_SIDE: {
      const bool hasSplitSide = isLeftPart
                                    ? (p[ParamId::ParamHairSideL1] != 0.0f || p[ParamId::ParamHairSideL2] != 0.0f)
                                    : (p[ParamId::ParamHairSideR1] != 0.0f || p[ParamId::ParamHairSideR2] != 0.0f);
      hairEffSide1 = hasSplitSide
                         ? (isLeftPart ? p[ParamId::ParamHairSideL1] : p[ParamId::ParamHairSideR1])
                         : DampInwardHairSway(p[ParamId::ParamHairSide1], sideSign, 0.22f);
      hairEffSide2 = hasSplitSide
                         ? (isLeftPart ? p[ParamId::ParamHairSideL2] : p[ParamId::ParamHairSideR2])
                         : DampInwardHairSway(p[ParamId::ParamHairSide2], sideSign, 0.22f);
      hairSideAsym = (isLeftPart ? 1.05f : 0.95f) * (1.0f + strandLag * 0.35f);
      hairSideParallaxX = 0.76f + axParallax * sideSign * 0.12f;
      if (!skull_.active) {
        const float r = -hairEffSide1 * 0.05f * pScale;
        partRotC = std::cos(r); partRotS = std::sin(r);
      }
      break;
    }
    case PartRole::HAIR_BANGS:
      hairBangsPhaseScale = 1.0f + strandLag * 0.4f;
      hairEffFront = DampInwardHairSway(p[ParamId::ParamHairFront], part.sideSign, 0.24f);
      break;
    case PartRole::CAT_EAR:
    case PartRole::HEAD_FIN: {
      const float earPose = ClampF(isLeftPart ? p[ParamId::ParamEarL] : p[ParamId::ParamEarR], -1.0f, 1.0f);
      earTwitch = ClampF(isLeftPart ? p[ParamId::ParamEarTwitchL] : p[ParamId::ParamEarTwitchR], -1.2f, 1.2f);
      earDroopAmt = earPose < 0.0f ? -earPose : 0.0f;
      earPerkAmt = earPose > 0.0f ? earPose : 0.0f;
      earPerk = ((fSmileL_ + fSmileR_) * 0.5f * 0.12f + p[ParamId::ParamCatEarBounce] * 0.17f) * sideSign;
      earNearScale = -fAx_ * fHead9AxisParallaxScale_ * sideSign;
      if (skull_.active && role == PartRole::CAT_EAR) {
        SkullSurface& sk = gTlsSkull ? *gTlsSkull : skull_;
        sk.AnchorAt(finRootX, finRootY, kCatEarSeat);
      }
      break;
    }
    case PartRole::MAID_HEADDRESS: {
      if (!part.isBowHead) {
        const float r = p[ParamId::ParamCatEarBounce] * 0.025f;
        partRotC = std::cos(r); partRotS = std::sin(r);
      } else if (part.sideSign != 0.0f) {
        const float r = p[ParamId::ParamCatEarBounce] * 0.08f * part.sideSign;
        partRotC = std::cos(r); partRotS = std::sin(r);
      }
      break;
    }
    case PartRole::EYE_STARRY: {
      starTwinkle = 0.62f + 0.08f * std::sin(fTimeSec_ * 5.2f + (isLeftPart ? 0.8f : 0.0f));
      const float starRot = std::sin(fTimeSec_ * 2.4f + (isLeftPart ? 0.5f : 0.0f)) * 0.07f;
      partRotC = std::cos(starRot); partRotS = std::sin(starRot);
      break;
    }
    case PartRole::BROW: {
      const float browAngle = isLeftPart ? p[ParamId::ParamBrowLAngle] : p[ParamId::ParamBrowRAngle];
      const float r = browAngle * 0.22f * (isLeftPart ? -1.0f : 1.0f);
      partRotC = std::cos(r); partRotS = std::sin(r);
      break;
    }
    case PartRole::AHOGE: {
      const float r = p[ParamId::ParamAhoge] * 0.36f * pScale;
      partRotC = std::cos(r); partRotS = std::sin(r);
      break;
    }
    case PartRole::PROP_HEAD: {
      const float r = p[ParamId::ParamAhoge] * 0.045f;
      partRotC = std::cos(r); partRotS = std::sin(r);
      break;
    }
    case PartRole::PROP_SHOULDER: {
      propBob = std::sin(fTimeSec_ * 2.0f + part.hashPhase * 3.1f) * 2.2f - fBreath_ * 2.4f;
      const float tilt = std::sin(fTimeSec_ * 1.6f + part.hashPhase * 2.6f) * 0.024f * (part.sideSign != 0.0f ? part.sideSign : 1.0f);
      partRotC = std::cos(tilt); partRotS = std::sin(tilt);
      break;
    }
    case PartRole::PROP_HAND: {
      const bool isRightHand = rootX < fHeadBase0X_;
      const float armSwing = isRightHand ? p[ParamId::ParamArmR] : p[ParamId::ParamArmL];
      propBob = std::sin(fTimeSec_ * 2.2f + part.hashPhase * 3.1f) * 3.4f - fBreath_ * 3.2f - std::fabs(armSwing) * 4.0f;
      propDrift = std::cos(fTimeSec_ * 1.5f + part.hashPhase * 2.4f) * 2.2f + p[ParamId::ParamRibbonSway] * 5.0f + armSwing * 10.0f;
      const float tilt = armSwing * 0.14f + std::sin(fTimeSec_ * 1.8f + part.hashPhase * 3.0f) * 0.028f;
      partRotC = std::cos(tilt); partRotS = std::sin(tilt);
      break;
    }
    case PartRole::PROP_FLOAT: {
      propBob = std::sin(fTimeSec_ * 2.4f + part.hashPhase * 4.2f) * 5.2f;
      propDrift = std::cos(fTimeSec_ * 1.6f + part.hashPhase * 2.8f) * 2.4f;
      const float tilt = std::sin(fTimeSec_ * 1.9f + part.hashPhase * 3.5f) * 0.042f + fAzRad_ * 0.25f;
      partRotC = std::cos(tilt); partRotS = std::sin(tilt);
      break;
    }
    default:
      break;
  }

  const float neckJoinGain =
      (manifest_.faceTurn.has_value() && manifest_.faceTurn->hasNeckJoin && poseSpan_ > 0.0f &&
       (role == PartRole::BODY_INNER || role == PartRole::NECK_SHADOW || role == PartRole::FACE_BASE))
          ? std::min(1.0f, 6.0f * (std::fabs(fAx_) + std::fabs(fAy_) + std::fabs(fAzRad_)))
          : 0.0f;
  const bool applyNeckJoin = (neckJoinGain > 1e-6f);
  const bool bodyOuterNeckActive = (role == PartRole::BODY_INNER && manifest_.faceTurn.has_value() &&
                                    manifest_.faceTurn->hasNeckJoin && poseSpan_ > 0.0f && std::fabs(fAzRad_) > 1e-6f);
  const float bodyOuterAz = bodyOuterNeckActive ? std::min(1.0f, std::fabs(fAzRad_) * 4.0f) : 0.0f;
  const bool hasBustOffset = bustSoft || (bustRigidDx != 0.0f) || (bustRigidDy != 0.0f);
  const float bodyBreathMul = breath * 4.8f;
  const float bodyGenericBreathMul = breath * 3.8f;
  SkullSurface& activeSkull = gTlsSkull ? *gTlsSkull : skull_;
  const size_t nVerts = base.size() >> 1;
  if (nVerts == 0) {
    part.liveOpacity = opacity;
    part.liveLedGlow = ledGlow;
    part.liveCheekBlush = cheekBlush;
    part.liveSparkleBoost = sparkleBoost;
    return;
  }

  // Fast partial-mesh path for BODY_INNER on head-only updates (touches only ~12% neck vertices)
  if (neckOnly) {
    const size_t prefixN = std::min(nVerts, part.neckPrefixVerts);
    auto processNeckVert = [&](size_t vi) {
      const size_t i = vi << 1;
      const float bx0 = base[i];
      const float by0 = base[i + 1];
      float x = bx0, y = by0;
      if (bustSoft) {
        ApplyBustField(bx0, by0, x, y);
      } else {
        x += bustRigidDx;
        y += bustRigidDy;
      }
      if (by0 < fNeckCollarY_) {
        ApplyNeckDeform(x, y, x, y);
        if (bodyOuterNeckActive) {
          const float outer = bodyOuterAz * (precomp ? precomp[vi].w2
                                                     : Clamp01((std::fabs(bx0 - fNeckBase0X_) / poseSpan_ - 0.65f) / 1.15f));
          if (outer > 0.0f) {
            float tx = 0.0f, ty = 0.0f;
            EvalBodyPoint(bx0, by0, 1.0f, true, tx, ty);
            x += (tx - x) * outer;
            y += (ty - y) * outer;
          }
        }
      } else {
        const float chestBell = precomp ? precomp[vi].w1 : std::sin(Clamp01((by0 - fChestTopY_) / 240.0f) * kPi);
        x += (uvs[i] - 0.5f) * chestBell * bodyBreathMul;
        EvalBodyPoint(x, y, 1.0f, true, x, y);
      }
      if (applyNeckJoin) {
        const float w = precomp ? precomp[vi].neckJoinW : 0.0f;
        if (w > 0.0f) {
          activeSkull.Project(bx0, by0, PartRole::FACE_BASE, false);
          const float dx = activeSkull.x - fHeadBase0X_, dy = activeSkull.y - fHeadBase0Y_;
          const float hx = fLiveHeadPivotX_ + dx * fCosHeadRoll_ - dy * fSinHeadRoll_;
          const float hy = fLiveHeadPivotY_ + dx * fSinHeadRoll_ + dy * fCosHeadRoll_;
          float tx = 0.0f, ty = 0.0f;
          EvalBodyPoint(bx0, by0, 1.0f, true, tx, ty);
          const float blend = w * neckJoinGain;
          x += (hx * 0.68f + tx * 0.32f - x) * blend;
          y += (hy * 0.68f + ty * 0.32f - y) * blend;
          y -= blend * poseSpan_ * (0.095f * std::fabs(fAy_) + 0.03f * std::fabs(fAx_));
        }
      }
      dst[i] = x;
      dst[i + 1] = y;
      const size_t spOff = (static_cast<size_t>(part.baseVertexLocation) + vi) * 2;
      sharedStagingPos_[spOff] = x;
      sharedStagingPos_[spOff + 1] = y;
    };
    for (size_t vi = 0; vi < prefixN; ++vi) processNeckVert(vi);
    for (uint32_t idx : part.neckJoinIndices) {
      if (idx >= prefixN && idx < nVerts) processNeckVert(idx);
    }
    part.liveOpacity = opacity;
    part.liveLedGlow = ledGlow;
    part.liveCheekBlush = cheekBlush;
    part.liveSparkleBoost = sparkleBoost;
    return;
  }

  // Thread-local 8-padded SoA scratch buffers (zero heap allocation after warmup, L1-cache resident)
  static thread_local std::vector<float> tlsTmpX;
  static thread_local std::vector<float> tlsTmpY;
  const size_t padN = ((nVerts + 7u) & ~size_t(7u)) + 8u;
  if (tlsTmpX.size() < padN) {
    tlsTmpX.resize(padN);
    tlsTmpY.resize(padN);
  }
  float* tmpX = tlsTmpX.data();
  float* tmpY = tlsTmpY.data();
  const float* baseX = part.baseX.data();
  const float* baseY = part.baseY.data();
  const float* uvU = part.uvU.data();
  const float* uvV = part.uvV.data();

  // Pass 0: Optional bust displacement into tmpX/tmpY (8-wide AVX2, skipped completely when outside bust AABB)
  bool inTmp = false;
  if (bustSoft) {
    const bool overlap =
        !(part.texRect.x + part.texRect.w <= fBustBoxMinX_ || part.texRect.x >= fBustBoxMaxX_ ||
          part.texRect.y + part.texRect.h <= fBustBoxMinY_ || part.texRect.y >= fBustBoxMaxY_);
    if (overlap) {
      SimdBustParams bsp;
      bsp.lx = fBustLX_;
      bsp.ly = fBustLY_;
      bsp.rx = fBustRX_;
      bsp.ry = fBustRY_;
      bsp.radiusX = fBustRx_;
      bsp.radiusY = fBustRy_;
      bsp.invRx = fBustInvRx_;
      bsp.invRy = fBustInvRy_;
      bsp.dx = fBustDX_;
      bsp.dy = fBustDY_;
      bsp.squash = fBustSquash_;
      ApplyBustSoftBatch(bsp, baseX, baseY, tmpX, tmpY, nVerts);
      inTmp = true;
    }
  } else if (bustRigidDx != 0.0f || bustRigidDy != 0.0f) {
    for (size_t vi = 0; vi < nVerts; ++vi) {
      tmpX[vi] = baseX[vi] + bustRigidDx;
      tmpY[vi] = baseY[vi] + bustRigidDy;
    }
    inTmp = true;
  }

  auto ensureInTmp = [&]() {
    if (!inTmp) {
      std::memcpy(tmpX, baseX, nVerts * sizeof(float));
      std::memcpy(tmpY, baseY, nVerts * sizeof(float));
      inTmp = true;
    }
  };
  const float* srcX = inTmp ? tmpX : baseX;
  const float* srcY = inTmp ? tmpY : baseY;

  enum class Pass2Kind : uint8_t {
    NONE = 0,
    BODY,
    HEAD_FEATURE,
    HEAD_FACE,
    HEAD_HAIR,
    HEAD_GENERIC,
  };
  Pass2Kind pass2 = Pass2Kind::NONE;
  float bodyDepthParallax = 1.0f;
  bool bodyApplyBreathLift = true;
  float headDepthX = 0.0f, headDepthY = 0.0f, headPersp = 0.05f;
  bool headIsFeature = false;
  bool headUseRootW = false;
  float hairRelaxFactor = 0.0f;
  bool hairRelaxIsBack = false;

  // Helper to build SimdBodyParams once per part
  auto makeBodyParams = [&](float dp, bool breathLift) -> SimdBodyParams {
    SimdBodyParams bp;
    bp.bodyPivotX = fBodyPivotX_;
    bp.bodyPivotY = fBodyPivotY_;
    bp.invUpperSpan = fInvUpperSpan_;
    bp.invChestSpan = fInvChestSpan_;
    bp.neckBase0X = fNeckBase0X_;
    bp.neckBase0Y = fNeckBase0Y_;
    bp.bx = bx;
    bp.by = fBy_;
    bp.breath = breath;
    bp.bodyLiftCoeff = fBodyLiftCoeff_;
    bp.bodyShrinkX = fBodyShrinkX_;
    bp.bodyShoulderXCoeff = fBodyShoulderXCoeff_;
    bp.shoulderSlope = shoulderSlope_;
    bp.shoulderLift = shoulderLift_;
    bp.bodyRollCoeff = fBodyRollCoeff_;
    bp.depthParallax = dp;
    bp.applyBreathLift = breathLift;
    bp.invBodyUpper = 1.0f / kBodyUpper;
    return bp;
  };

  // Pass 1: Role-specialized local rest-space deformation (switch hoisted OUTSIDE vertex loop!)
  if (expressionFrame_.valid && mouthLayer) {
    for (size_t vi = 0; vi < nVerts; ++vi) {
      DeformExpressionMouthPoint(
          expressionFrame_, role, srcX[vi], srcY[vi], uvU[vi], uvV[vi], b.h,
          fMouthOpen_, fMouthForm_, fMouthFunnel_, fMouthPucker_, fMouthX_, fMouthPress_,
          fMouthScaleX_, fMouthScaleY_, fMouthShiftX_, fMouthTongueOut_, isFallbackTongue, tmpX[vi], tmpY[vi]);
    }
    inTmp = true;
    pass2 = Pass2Kind::HEAD_FEATURE;
    headDepthX = 0.76f; headDepthY = 0.70f; headPersp = 0.05f; headIsFeature = true;
  } else if (expressionFrame_.valid && lidLayer) {
    const float open = isLeftPart ? fOpenL_ : fOpenR_;
    const float smile = isLeftPart ? fSmileL_ : fSmileR_;
    const float lashW = p[ParamId::ParamLashWiggle];
    for (size_t vi = 0; vi < nVerts; ++vi) {
      DeformExpressionLidPoint(
          expressionFrame_, role, isLeftPart, srcX[vi], srcY[vi], uvU[vi],
          open, smile, axParallax, anchors_.eyeBlinkScale, lashW, tmpX[vi], tmpY[vi]);
    }
    inTmp = true;
    pass2 = Pass2Kind::HEAD_FEATURE;
    headDepthX = 0.73f; headDepthY = 0.69f; headPersp = 0.05f; headIsFeature = true;
  } else {
    switch (role) {
      case PartRole::BODY_INNER: {
        const size_t prefixN = std::min(nVerts, part.neckPrefixVerts);
        for (size_t vi = 0; vi < prefixN; ++vi) {
          float x = srcX[vi], y = srcY[vi];
          ApplyNeckDeform(x, y, x, y);
          if (bodyOuterNeckActive) {
            const float outer = bodyOuterAz * (precomp ? precomp[vi].w2
                                                       : Clamp01((std::fabs(baseX[vi] - fNeckBase0X_) / poseSpan_ - 0.65f) / 1.15f));
            if (outer > 0.0f) {
              float tx = 0.0f, ty = 0.0f;
              EvalBodyPoint(baseX[vi], baseY[vi], 1.0f, true, tx, ty);
              x += (tx - x) * outer;
              y += (ty - y) * outer;
            }
          }
          tmpX[vi] = x;
          tmpY[vi] = y;
        }
        for (size_t vi = prefixN; vi < nVerts; ++vi) {
          const float chestBell = precomp ? precomp[vi].w1 : std::sin(Clamp01((baseY[vi] - fChestTopY_) / 240.0f) * kPi);
          tmpX[vi] = srcX[vi] + (uvU[vi] - 0.5f) * chestBell * bodyBreathMul;
          tmpY[vi] = srcY[vi];
        }
        inTmp = true;
        if (prefixN < nVerts) {
          const auto bp = makeBodyParams(1.0f, true);
          EvalBodyPointsBatch(bp, tmpX + prefixN, tmpY + prefixN, tmpX + prefixN, tmpY + prefixN, nVerts - prefixN);
        }
        pass2 = Pass2Kind::NONE;
        break;
      }
      case PartRole::BODY_GENERIC: {
        const size_t prefixN = part.isNeckSubPart ? std::min(nVerts, part.neckPrefixVerts) : 0;
        for (size_t vi = 0; vi < prefixN; ++vi) {
          ApplyNeckDeform(srcX[vi], srcY[vi], tmpX[vi], tmpY[vi]);
        }
        for (size_t vi = prefixN; vi < nVerts; ++vi) {
          const float chestBell = precomp ? precomp[vi].w1 : std::sin(Clamp01(uvV[vi]) * kPi);
          tmpX[vi] = srcX[vi] + (uvU[vi] - 0.5f) * chestBell * bodyGenericBreathMul;
          tmpY[vi] = srcY[vi];
        }
        inTmp = true;
        if (prefixN < nVerts) {
          const auto bp = makeBodyParams(1.0f, true);
          EvalBodyPointsBatch(bp, tmpX + prefixN, tmpY + prefixN, tmpX + prefixN, tmpY + prefixN, nVerts - prefixN);
        }
        pass2 = Pass2Kind::NONE;
        break;
      }
      case PartRole::JACKET_TORSO: {
        const float lapelK = breath * 7.8f + std::fabs(bx) * 3.5f;
        const float hemK = p[ParamId::ParamSkirtSway] * 7.0f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          const float v = uvV[vi];
          const float w1 = precomp ? precomp[vi].w1 : (v * std::sqrt(std::max(0.0f, v)));
          tmpX[vi] = srcX[vi] + (uvU[vi] - 0.5f) * lapelK * (0.35f + v * 0.65f) + hemK * w1;
          tmpY[vi] = srcY[vi];
        }
        inTmp = true;
        pass2 = Pass2Kind::BODY;
        bodyDepthParallax = 1.1f; bodyApplyBreathLift = true;
        break;
      }
      case PartRole::SKIRT_PLEATED: {
        if (!part.isCustomMesh && !part.rowBv4.empty()) {
          ensureInTmp();
          ApplyRowCubicWarpBatch(
              part.cols, part.rows,
              part.colBu0.data(), part.colBu1.data(), part.colBu2.data(), part.colBu3.data(),
              part.rowBv4.data(), skirtWarpDx_.data(), skirtWarpDy_.data(), tmpX, tmpY);
        }
        pass2 = Pass2Kind::BODY;
        bodyDepthParallax = 1.05f; bodyApplyBreathLift = true;
        break;
      }
      case PartRole::CLOTH_SWAY: {
        const float skirtSway = p[ParamId::ParamSkirtSway];
        const float ribSway = p[ParamId::ParamRibbonSway];
        const float absSkirt = std::fabs(skirtSway);
        const float absRib = std::fabs(ribSway);
        if (anchors_.hasSkirtBounds) {
          const float invSkW = 1.0f / anchors_.skirtW;
          const float invSkH = 1.0f / anchors_.skirtH;
          const float panelMult = (part.isSkirtPanel ? (1.0f + strandLag * 0.35f) : 1.0f) * pScale;
          const float tailSpanInv = 1.0f / std::max(1.0f, b.y + b.h - (anchors_.skirtY + anchors_.skirtH));
          const float skirtBotY = anchors_.skirtY + anchors_.skirtH;
          for (size_t vi = 0; vi < nVerts; ++vi) {
            const float su = Clamp01((baseX[vi] - anchors_.skirtX) * invSkW);
            const float sv = Clamp01((baseY[vi] - anchors_.skirtY) * invSkH);
            float wdx = 0.0f, wdy = 0.0f;
            EvalCubicWarpDelta(su, sv, skirtWarpDx_, skirtWarpDy_, wdx, wdy);
            float x = srcX[vi] + wdx * panelMult;
            float y = srcY[vi] + wdy * pScale;
            if (part.isBackLayer) {
              const float extraV = std::max(0.0f, (baseY[vi] - skirtBotY) * tailSpanInv);
              x += skirtSway * 14.0f * extraV * pScale;
              y -= absSkirt * 3.5f * extraV * pScale;
            }
            if (part.isSkirtRibbon) {
              const float tipPow = precomp ? precomp[vi].w2 : (uvV[vi] * std::sqrt(std::max(0.0f, uvV[vi])));
              x += ribSway * 10.0f * tipPow * pScale;
              y -= absRib * 2.5f * tipPow * pScale;
            }
            tmpX[vi] = x;
            tmpY[vi] = y;
          }
        } else {
          const float k1 = skirtSway * 18.0f * pScale;
          const float k2 = (skirtSway * 26.0f + ribSway * 8.0f) * pScale;
          const float ky = -absSkirt * 5.2f * pScale;
          for (size_t vi = 0; vi < nVerts; ++vi) {
            const float midW = precomp ? precomp[vi].w1 : std::sin(uvV[vi] * kPi * 0.85f);
            const float tipPow = precomp ? precomp[vi].w2 : (uvV[vi] * std::sqrt(std::max(0.0f, uvV[vi])));
            tmpX[vi] = srcX[vi] + k1 * midW + k2 * tipPow;
            tmpY[vi] = srcY[vi] + ky * tipPow;
          }
        }
        inTmp = true;
        pass2 = Pass2Kind::BODY;
        bodyDepthParallax = part.isBackLayer ? 0.94f : 1.05f; bodyApplyBreathLift = true;
        break;
      }
      case PartRole::STRAP: {
        const float kx = (p[ParamId::ParamRibbonSway] * 22.0f + sideSign * breath * 2.2f) * pScale;
        const float ky = -std::fabs(p[ParamId::ParamRibbonSway]) * 4.5f * pScale;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          const float tipPow = precomp ? precomp[vi].w1 : std::pow(std::max(0.0f, uvV[vi]), 1.55f);
          Rotate2DCS(srcX[vi] + kx * tipPow, srcY[vi] + ky * tipPow, rootX, rootY, partRotC, partRotS, tmpX[vi], tmpY[vi]);
        }
        inTmp = true;
        pass2 = Pass2Kind::BODY;
        bodyDepthParallax = 1.14f; bodyApplyBreathLift = true;
        break;
      }
      case PartRole::HIP_POUCH: {
        const float k1 = p[ParamId::ParamSkirtSway] * 14.0f;
        const float k2 = p[ParamId::ParamRibbonSway] * 32.0f;
        const float ky = -std::fabs(p[ParamId::ParamRibbonSway]) * 5.5f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          const float pouchW = precomp ? precomp[vi].w1 : std::min(1.0f, uvV[vi] / 0.42f);
          const float ribEx = precomp ? precomp[vi].w2 : std::pow(std::max(0.0f, (uvV[vi] - 0.32f) / 0.68f), 1.45f);
          Rotate2DCS(srcX[vi] + k1 * pouchW + k2 * ribEx, srcY[vi] + ky * ribEx, rootX, rootY, partRotC, partRotS, tmpX[vi], tmpY[vi]);
        }
        inTmp = true;
        pass2 = Pass2Kind::BODY;
        bodyDepthParallax = 1.12f; bodyApplyBreathLift = true;
        break;
      }
      case PartRole::WAIST_RIBBON: {
        const float lagS = 1.0f + strandLag * 0.25f;
        const float k1 = p[ParamId::ParamSkirtSway] * 16.0f * lagS;
        const float k2 = (p[ParamId::ParamRibbonSway] * 38.0f + breath * 3.0f) * lagS;
        const float ky = -std::fabs(p[ParamId::ParamRibbonSway]) * 7.5f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          const float midW = precomp ? precomp[vi].w1 : std::sin(uvV[vi] * kPi * 0.85f);
          const float tipPow = precomp ? precomp[vi].w2 : std::pow(std::max(0.0f, (uvV[vi] - 0.16f) / 0.84f), 1.45f);
          Rotate2DCS(srcX[vi] + k1 * midW + k2 * tipPow, srcY[vi] + ky * tipPow, rootX, rootY, partRotC, partRotS, tmpX[vi], tmpY[vi]);
        }
        inTmp = true;
        pass2 = Pass2Kind::BODY;
        bodyDepthParallax = 1.09f; bodyApplyBreathLift = true;
        break;
      }
      case PartRole::RIBBON: {
        const float sc = pScale * (1.0f + strandLag * 0.25f);
        const float k1 = p[ParamId::ParamSkirtSway] * 10.0f * sc;
        const float k2 = p[ParamId::ParamRibbonSway] * 34.0f * sc;
        const float ky = -std::fabs(p[ParamId::ParamRibbonSway]) * 6.5f * pScale;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          const float sinV = precomp ? precomp[vi].w1 : std::sin(uvV[vi] * kPi);
          const float tipPow = precomp ? precomp[vi].w2 : std::pow(std::max(0.0f, uvV[vi]), 1.35f);
          Rotate2DCS(srcX[vi] + k1 * sinV + k2 * tipPow, srcY[vi] + ky * tipPow, rootX, rootY, partRotC, partRotS, tmpX[vi], tmpY[vi]);
        }
        inTmp = true;
        pass2 = Pass2Kind::BODY;
        bodyDepthParallax = 0.96f; bodyApplyBreathLift = true;
        break;
      }
      case PartRole::TAIL: {
        const float kAmp1 = tailEffSway * 22.0f + tailLocalPos * 18.0f + tailEffBx * 8.0f;
        const float kAmp2 = tailEffSway * 40.0f + tailLocalPos * 46.0f - tailEffBx * 10.0f;
        const float kSpineTip = -std::fabs(p[ParamId::ParamTailSway]) * 6.5f - std::fabs(tailPos) * 4.0f;
        const float kSpineBreath = (breath - 0.5f) * 3.5f;
        const float tailLocalPos20 = tailLocalPos * 20.0f;
        const float tailHeight12 = tailHeight * 12.0f;
        const float tailHeight24 = tailHeight * 24.0f;
        const bool useFastPre = (precomp && !hasBustOffset);
        for (size_t vi = 0; vi < nVerts; ++vi) {
          float x = srcX[vi], y = srcY[vi];
          float s, wave1, sTip, travelingWave;
          if (useFastPre) {
            const auto& pv = precomp[vi];
            s = pv.extra;
            wave1 = pv.w1;
            sTip = pv.w2;
            travelingWave = fTailTravelActive_ ? ((pv.extra2 * tailTravelCos - pv.extra3 * tailTravelSin) * tailTravelAmp * s) : 0.0f;
          } else {
            const float proj = (x - tailSpine.rootX) * tailSpine.dirX + (y - tailSpine.rootY) * tailSpine.dirY;
            s = Clamp01(proj / tailSpine.maxProj);
            wave1 = std::sin(s * kPi * 1.15f);
            sTip = std::pow(s, 1.55f);
            travelingWave = fTailTravelActive_ ? std::sin(s * kPi * 1.75f - fTimeSec_ * (2.1f + tailWag * 4.2f)) * tailTravelAmp * s : 0.0f;
          }
          const float dispPerp = kAmp1 * wave1 + kAmp2 * sTip + travelingWave;
          const float dispSpine = kSpineTip * sTip + kSpineBreath * s;
          x += tailSpine.perpX * dispPerp + tailSpine.dirX * dispSpine + tailLocalPos20;
          y += tailSpine.perpY * dispPerp + tailSpine.dirY * dispSpine - (tailHeight12 + tailHeight24 * sTip);
          float rx = 0.0f, ry = 0.0f;
          Rotate2D(x, y, tailSpine.rootX, tailSpine.rootY, tailRotBase * std::min(1.0f, s * 1.35f), rx, ry);
          if (tailFlipProg > 0.0f) {
            rx = tailSpine.centerX + (rx - tailSpine.centerX) * tailFlipScaleX;
            if (tailFlipProg < 1.0f) ry += tailFlipSin * 14.0f * std::min(1.0f, s * 1.25f);
          }
          tmpX[vi] = rx;
          tmpY[vi] = ry;
        }
        inTmp = true;
        pass2 = Pass2Kind::BODY;
        bodyDepthParallax = 0.92f; bodyApplyBreathLift = true;
        break;
      }
      case PartRole::ARM_LIMB: {
        // Fuse partRot + armRoll into a single 2D rotation!
        const float combC = partRotC * armRollC - partRotS * armRollS;
        const float combS = partRotS * armRollC + partRotC * armRollS;
        const float rib95 = p[ParamId::ParamRibbonSway] * 9.5f;
        const float invArmH = 1.0f / armH;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          const float w1 = precomp ? precomp[vi].w1 : std::pow(Clamp01((baseY[vi] - armTopY) * invArmH), 1.65f);
          const float lx = (srcX[vi] + rib95 * w1) - armShX;
          const float ly = srcY[vi] - armShY;
          tmpX[vi] = armLiveShX + lx * combC - ly * combS;
          tmpY[vi] = armLiveShY + lx * combS + ly * combC;
        }
        inTmp = true;
        pass2 = Pass2Kind::NONE;
        break;
      }
      case PartRole::LOWER_BODY: {
        pass2 = Pass2Kind::BODY;
        bodyDepthParallax = 0.98f; bodyApplyBreathLift = false;
        break;
      }
      case PartRole::CHEST_ACCESSORY: {
        const float br28 = breath * 2.8f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          tmpX[vi] = srcX[vi] + (uvU[vi] - 0.5f) * br28;
          tmpY[vi] = srcY[vi];
        }
        inTmp = true;
        pass2 = Pass2Kind::BODY;
        bodyDepthParallax = part.isBackLayer ? 0.94f : 1.04f; bodyApplyBreathLift = true;
        break;
      }
      case PartRole::NECK_SHADOW: {
        if (fCollarPinned_) {
          const bool usePre = (precomp && !hasBustOffset);
          for (size_t vi = 0; vi < nVerts; ++vi) {
            const float x = srcX[vi], y = srcY[vi];
            const float jawY = usePre ? precomp[vi].extra : JawYAt(x);
            if (!std::isnan(jawY)) {
              const float anchorY = jawY - 2.0f;
              float fx = 0.0f, fy = 0.0f;
              FaceRestToLive(x, anchorY, fx, fy);
              const float below = y - anchorY;
              tmpX[vi] = fx - below * fSinHeadRoll_;
              tmpY[vi] = fy + below * fCosHeadRoll_;
            } else {
              ApplyNeckDeform(x + ax * 4.5f, y - ay * 4.5f, tmpX[vi], tmpY[vi]);
            }
          }
        } else {
          const float ax45 = ax * 4.5f, ay45 = -ay * 4.5f;
          for (size_t vi = 0; vi < nVerts; ++vi) {
            ApplyNeckDeform(srcX[vi] + ax45, srcY[vi] + ay45, tmpX[vi], tmpY[vi]);
          }
        }
        inTmp = true;
        pass2 = Pass2Kind::NONE;
        break;
      }
      case PartRole::TWINTAIL: {
        const float twSway2Lift = -std::fabs(twSway2) * 0.14f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          const float midW = precomp ? precomp[vi].w1 : std::sin(uvV[vi] * kPi * 0.9f);
          const float tipW = precomp ? precomp[vi].w2 : std::pow(std::max(0.0f, uvV[vi]), 1.65f);
          const float x = srcX[vi] + twSway1 * midW + (twSway2 + twOutBreath) * tipW;
          const float y = srcY[vi] + twSway2Lift * tipW;
          Rotate2DCS(x, y, rootX, rootY, partRotC, partRotS, tmpX[vi], tmpY[vi]);
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_GENERIC;
        headDepthX = -0.34f + axParallax * sideSign * 0.08f + part.hashPhase * 0.03f;
        headDepthY = -0.22f; headPersp = 0.045f; headIsFeature = false;
        break;
      }
      case PartRole::BUTTERFLY: {
        const float sx = 1.0f + p[ParamId::ParamCatEarBounce] * 0.06f;
        const float sy = 1.0f + std::fabs(p[ParamId::ParamCatEarBounce]) * 0.04f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          Rotate2DCS(rootX + (srcX[vi] - rootX) * sx, rootY + (srcY[vi] - rootY) * sy,
                     rootX, rootY, partRotC, partRotS, tmpX[vi], tmpY[vi]);
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_GENERIC;
        headDepthX = -0.22f; headDepthY = 0.06f; headPersp = 0.05f; headIsFeature = false;
        break;
      }
      case PartRole::BACK_HAIR_WARP: {
        ensureInTmp();
        if (pScale > 0.0f && !part.isCustomMesh && !part.rowBv4.empty()) {
          if (pScale == 1.0f && !(skull_.active && hairBackFreeMix > 0.0f)) {
            ApplyRowCubicWarpBatch(
                part.cols, part.rows,
                part.colBu0.data(), part.colBu1.data(), part.colBu2.data(), part.colBu3.data(),
                part.rowBv4.data(), backHairWarpDx_.data(), backHairWarpDy_.data(), tmpX, tmpY);
          } else {
            float scaledDx[16], scaledDy[16];
            for (int k = 0; k < 16; ++k) {
              scaledDx[k] = backHairWarpDx_[k] * pScale;
              scaledDy[k] = backHairWarpDy_[k] * pScale;
            }
            ApplyRowCubicWarpBatch(
                part.cols, part.rows,
                part.colBu0.data(), part.colBu1.data(), part.colBu2.data(), part.colBu3.data(),
                part.rowBv4.data(), scaledDx, scaledDy, tmpX, tmpY);
            if (skull_.active && hairBackFreeMix > 0.0f) {
              const float* sw = part.preStrandW.data();
              for (size_t vi = 0; vi < nVerts; ++vi) {
                const float free = 1.0f - (1.0f - sw[vi]) * hairBackFreeMix;
                tmpX[vi] = baseX[vi] + (tmpX[vi] - baseX[vi]) * free;
                tmpY[vi] = baseY[vi] + (tmpY[vi] - baseY[vi]) * free;
              }
            }
          }
        }
        pass2 = Pass2Kind::HEAD_HAIR;
        headDepthX = -0.45f; headDepthY = -0.32f; headPersp = 0.04f; headUseRootW = true;
        hairRelaxFactor = backRelax; hairRelaxIsBack = true;
        break;
      }
      case PartRole::HAIR_BACK_STRAND: {
        SimdHairBackStrandParams hbp;
        hbp.hairBackSway1 = hairBackSway1;
        hbp.hairBackSway2 = hairBackSway2;
        hbp.spreadK = (1.0f / 220.0f) * breath * 5.0f * pScale;
        hbp.headBase0X = fHeadBase0X_;
        hbp.liftK = -std::fabs(hairBackSway2) * 0.15f;
        hbp.freeMix = (skull_.active && hairBackFreeMix > 0.0f) ? hairBackFreeMix : 0.0f;
        DeformHairBackStrandPass1Batch(
            hbp, srcX, srcY, baseX, baseY, part.preW1.data(), part.preW2.data(), part.preStrandW.data(),
            tmpX, tmpY, nVerts);
        inTmp = true;
        pass2 = Pass2Kind::HEAD_HAIR;
        headDepthX = -0.45f; headDepthY = -0.32f; headPersp = 0.04f; headUseRootW = true;
        hairRelaxFactor = backRelax; hairRelaxIsBack = true;
        break;
      }
      case PartRole::HAIR_SIDE: {
        SimdHairSideParams hsp;
        hsp.kSway1 = hairEffSide1 * 15.0f * hairSideAsym * pScale;
        hsp.kSway2 = hairEffSide2 * 30.0f * hairSideAsym * pScale;
        hsp.kLift = -std::fabs(hairEffSide2) * 6.0f * pScale;
        hsp.sideRotK = -hairEffSide1 * 0.05f * pScale;
        hsp.pivotX = sideParentRootX;
        hsp.pivotY = sideParentRootY;
        hsp.partRotC = partRotC;
        hsp.partRotS = partRotS;
        hsp.skullActive = skull_.active;
        DeformHairSidePass1Batch(
            hsp, srcX, srcY, part.preW1.data(), part.preW2.data(), part.preStrandW.data(),
            tmpX, tmpY, nVerts);
        inTmp = true;
        pass2 = Pass2Kind::HEAD_HAIR;
        headDepthX = hairSideParallaxX; headDepthY = 0.76f; headPersp = 0.05f; headUseRootW = true;
        hairRelaxFactor = sideRelax; hairRelaxIsBack = false;
        break;
      }
      case PartRole::HAIR_BANGS: {
        const float kx = hairEffFront * 15.0f * hairBangsPhaseScale * pScale;
        const float ky = -std::fabs(hairEffFront) * 2.8f * pScale;
        DeformHairBangsPass1Batch(
            kx, ky, skull_.active, srcX, srcY, part.preW2.data(), part.preStrandW.data(),
            tmpX, tmpY, nVerts);
        inTmp = true;
        pass2 = Pass2Kind::HEAD_HAIR;
        headDepthX = 0.88f; headDepthY = 0.82f; headPersp = 0.05f; headUseRootW = true;
        break;
      }
      case PartRole::CAT_EAR:
      case PartRole::HEAD_FIN: {
        const bool usePre = (precomp != nullptr && !hasBustOffset);
        const bool isSkCatEar = (skull_.active && role == PartRole::CAT_EAR);
        const float invEarSpan = 1.0f / std::max(48.0f, poseSpan_ > 0.0f ? poseSpan_ * 1.45f : 92.0f);
        const float invPose = poseSpan_ > 0.0f ? (1.0f / poseSpan_) : 1.0f;
        const float bounceBase = 1.0f + p[ParamId::ParamCatEarBounce] * 0.055f - earTwitch * 0.045f;
        const float earXScale = 1.0f + axParallax * sideSign * 0.09f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          float x = srcX[vi], y = srcY[vi];
          const float by0 = baseY[vi];
          const float tipT = usePre ? precomp[vi].w2 : std::min(1.25f, std::hypot(x - finRootX, y - finRootY) * invEarSpan);
          const float tipT2 = tipT * tipT;
          const float manualEarRot =
              (earDroopAmt * (0.46f + 0.34f * tipT2) - earPerkAmt * 0.24f +
               earTwitch * 0.36f * (0.52f + 0.58f * tipT)) * sideSign;
          const float squash = bounceBase + earPerkAmt * 0.065f * tipT;
          y = finRootY + (y - finRootY) * squash;
          const float flex = isSkCatEar ? Clamp01((finRootY - by0) * invPose) : 1.0f;
          y = by0 + (y - by0) * flex;
          if (isSkCatEar) {
            const float nearFactor = earNearScale * flex;
            x += (x - finRootX) * nearFactor * 0.14f;
            y += (y - finRootY) * nearFactor * 0.085f;
          }
          float rx = 0.0f, ry = 0.0f;
          Rotate2D(x, y, finRootX, finRootY, (earPerk + manualEarRot) * flex, rx, ry);
          tmpX[vi] = finRootX + (rx - finRootX) * earXScale;
          tmpY[vi] = ry + earDroopAmt * 7.5f * tipT2 * flex;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_HAIR;
        headDepthX = -0.14f; headDepthY = 0.1f; headPersp = 0.05f;
        break;
      }
      case PartRole::MAID_HEADDRESS: {
        const float earB = p[ParamId::ParamCatEarBounce];
        if (part.isBowHead) {
          const float sx = 1.0f + earB * 0.045f;
          const float ky = earB * 2.6f;
          if (part.sideSign != 0.0f) {
            for (size_t vi = 0; vi < nVerts; ++vi) {
              const float ef = precomp ? precomp[vi].w1 : std::pow(std::fabs(uvU[vi] - 0.5f) * 2.0f, 1.4f);
              Rotate2DCS(rootX + (srcX[vi] - rootX) * sx, srcY[vi] + ky * ef, rootX, rootY, partRotC, partRotS, tmpX[vi], tmpY[vi]);
            }
          } else {
            float sL, cL, sR, cR;
            FastSinCos(-earB * 0.08f, sL, cL);
            FastSinCos(earB * 0.08f, sR, cR);
            for (size_t vi = 0; vi < nVerts; ++vi) {
              const float ef = precomp ? precomp[vi].w1 : std::pow(std::fabs(uvU[vi] - 0.5f) * 2.0f, 1.4f);
              const bool leftWing = uvU[vi] < 0.5f;
              Rotate2DCS(rootX + (srcX[vi] - rootX) * sx, srcY[vi] + ky * ef,
                         rootX, rootY, leftWing ? cL : cR, leftWing ? sL : sR, tmpX[vi], tmpY[vi]);
            }
          }
        } else {
          const float ky = earB * 2.0f;
          for (size_t vi = 0; vi < nVerts; ++vi) {
            const float ef = precomp ? precomp[vi].w1 : std::pow(std::fabs(uvU[vi] - 0.5f) * 2.0f, 1.4f);
            Rotate2DCS(srcX[vi], srcY[vi] + ky * ef - breath * (1.0f - uvV[vi]),
                       hdRootX, hdRootY, partRotC, partRotS, tmpX[vi], tmpY[vi]);
          }
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_HAIR;
        headDepthX = kCrownDepthX; headDepthY = kCrownDepthY; headPersp = kCrownPerspective;
        break;
      }
      case PartRole::EAR: {
        const float sx = std::max(0.62f, 1.0f + axParallax * sideSign * 0.2f);
        for (size_t vi = 0; vi < nVerts; ++vi) {
          tmpX[vi] = rootX + (srcX[vi] - rootX) * sx;
          tmpY[vi] = srcY[vi];
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FACE;
        headDepthX = -0.32f; headDepthY = -0.18f; headPersp = 0.04f;
        break;
      }
      case PartRole::FACE_BASE: {
        if (fFaceWarpActive_ && !part.isCustomMesh && !part.rowBv4.empty()) {
          ensureInTmp();
          ApplyRowCubicWarpBatch(
              part.cols, part.rows,
              part.colBu0.data(), part.colBu1.data(), part.colBu2.data(), part.colBu3.data(),
              part.rowBv4.data(), faceWarpDx_.data(), faceWarpDy_.data(), tmpX, tmpY);
        }
        pass2 = Pass2Kind::HEAD_FACE;
        headDepthX = 0.42f; headDepthY = 0.36f; headPersp = 0.055f;
        break;
      }
      case PartRole::FACE_EXTRA: {
        pass2 = Pass2Kind::HEAD_FACE;
        headDepthX = 0.45f; headDepthY = 0.38f; headPersp = 0.05f;
        break;
      }
      case PartRole::BLUSH: {
        const float puff45 = fCheekPuff_ * 4.5f;
        const float sneerY = -fNoseSneer_ * 2.4f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          tmpX[vi] = srcX[vi] + (uvU[vi] - 0.5f) * puff45;
          tmpY[vi] = srcY[vi] + sneerY;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.58f; headDepthY = 0.52f; headPersp = 0.052f; headIsFeature = false;
        break;
      }
      case PartRole::NOSE: {
        for (size_t vi = 0; vi < nVerts; ++vi) {
          ComputeNoseSneerLocal(srcX[vi], srcY[vi], boxCx, boxCy, fNoseSneer_, tmpX[vi], tmpY[vi]);
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.88f; headDepthY = 0.78f; headPersp = 0.04f; headIsFeature = true;
        break;
      }
      case PartRole::GLASSES: {
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.84f; headDepthY = 0.76f; headPersp = 0.045f; headIsFeature = true;
        break;
      }
      case PartRole::EYE_SCLERA: {
        const float open = isLeftPart ? fOpenL_ : fOpenR_;
        const float smile = isLeftPart ? fSmileL_ : fSmileR_;
        const float eyeCy = b.y + b.h * 0.58f;
        const float lidScaleY = 0.05f + std::max(0.04f, open) * 0.95f;
        const float sx = 1.0f - std::max(0.0f, -axParallax * sideSign) * 0.10f;
        const bool doSmile = smile > 0.01f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          float y = eyeCy + (srcY[vi] - eyeCy) * lidScaleY;
          if (doSmile && uvV[vi] > 0.50f) {
            y -= smile * 4.2f * EvalBezierPath1D(uvU[vi], 0.0f, 1.0f, 1.0f, 0.0f) * ((uvV[vi] - 0.50f) * 2.0f);
          }
          tmpX[vi] = boxCx + (srcX[vi] - boxCx) * sx;
          tmpY[vi] = y;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.72f; headDepthY = 0.68f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::EYE_IRIS: {
        const float open = isLeftPart ? fOpenL_ : fOpenR_;
        const float irisScaleY = eyeBallY >= 0.0f ? eg.irisUpY : eg.irisDownY;
        const float jX = hasIndepPupil ? 0.9f : 1.2f;
        const float jY = hasIndepPupil ? 0.8f : 1.0f;
        const float gX = eyeBallX * eg.irisX * anchors_.eyeGazeScaleX +
                         p[ParamId::ParamEyeJellyX] * jX * std::max(0.55f, anchors_.eyeGazeScaleX);
        const float gY = -eyeBallY * irisScaleY * anchors_.eyeGazeScaleY +
                         p[ParamId::ParamEyeJellyY] * jY * std::max(0.55f, anchors_.eyeGazeScaleY);
        const float pupilScale = open > 1.02f ? (1.0f - (open - 1.02f) * 0.44f) : 1.0f;
        const float jSqX = hasIndepPupil ? (1.0f + p[ParamId::ParamEyeJellyX] * 0.032f - p[ParamId::ParamEyeJellyY] * 0.024f)
                                         : (1.0f + p[ParamId::ParamEyeJellyX] * 0.038f - p[ParamId::ParamEyeJellyY] * 0.028f);
        const float jSqY = hasIndepPupil ? (1.0f - p[ParamId::ParamEyeJellyX] * 0.024f + p[ParamId::ParamEyeJellyY] * 0.036f)
                                         : (1.0f - p[ParamId::ParamEyeJellyX] * 0.028f + p[ParamId::ParamEyeJellyY] * 0.042f);
        const float axSq = 1.0f - std::max(0.0f, -axParallax * sideSign) * 0.09f;
        const float sx = pupilScale * jSqX * axSq;
        const float sy = pupilScale * jSqY;
        const float offX = boxCx + gX * axSq;
        const float offY = boxCy + gY;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          tmpX[vi] = offX + (srcX[vi] - boxCx) * sx;
          tmpY[vi] = offY + (srcY[vi] - boxCy) * sy;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.74f; headDepthY = 0.69f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::EYE_PUPIL: {
        const float open = isLeftPart ? fOpenL_ : fOpenR_;
        const float pScaleY = eyeBallY >= 0.0f ? eg.pupilUpY : eg.pupilDownY;
        const float gX = eyeBallX * eg.pupilX * anchors_.eyeGazeScaleX +
                         p[ParamId::ParamEyeJellyX] * 1.5f * std::max(0.55f, anchors_.eyeGazeScaleX);
        const float gY = -eyeBallY * pScaleY * anchors_.eyeGazeScaleY +
                         p[ParamId::ParamEyeJellyY] * 1.25f * std::max(0.55f, anchors_.eyeGazeScaleY);
        const float bScale = open > 1.02f ? (1.0f - (open - 1.02f) * 0.52f) : 1.0f;
        const float jSqX = 1.0f + p[ParamId::ParamEyeJellyX] * 0.042f - p[ParamId::ParamEyeJellyY] * 0.030f;
        const float jSqY = 1.0f - p[ParamId::ParamEyeJellyX] * 0.030f + p[ParamId::ParamEyeJellyY] * 0.046f;
        const float axSq = 1.0f - std::max(0.0f, -axParallax * sideSign) * 0.09f;
        const float sx = bScale * (1.0f - std::fabs(eyeBallX) * 0.08f) * jSqX * axSq;
        const float sy = bScale * (1.0f - std::fabs(eyeBallY) * 0.06f) * jSqY;
        const float offX = boxCx + gX * axSq;
        const float offY = boxCy + gY;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          tmpX[vi] = offX + (srcX[vi] - boxCx) * sx;
          tmpY[vi] = offY + (srcY[vi] - boxCy) * sy;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.74f; headDepthY = 0.69f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::EYE_HIGHLIGHT_MAIN: {
        const float open = isLeftPart ? fOpenL_ : fOpenR_;
        const float gX = eyeBallX * eg.highlightMainX * anchors_.eyeGazeScaleX +
                         p[ParamId::ParamEyeJellyX] * 3.6f * std::max(0.55f, anchors_.eyeGazeScaleX);
        const float gY = -eyeBallY * eg.highlightMainY * anchors_.eyeGazeScaleY +
                         p[ParamId::ParamEyeJellyY] * 3.0f * std::max(0.55f, anchors_.eyeGazeScaleY);
        const float axSq = 1.0f - std::max(0.0f, -axParallax * sideSign) * 0.09f;
        const float sx = (1.0f + (1.0f - std::min(1.0f, open)) * 0.18f) * axSq;
        const float sy = 0.68f + std::min(1.0f, open) * 0.32f;
        const float offX = boxCx + gX * axSq;
        const float offY = boxCy + gY;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          tmpX[vi] = offX + (srcX[vi] - boxCx) * sx;
          tmpY[vi] = offY + (srcY[vi] - boxCy) * sy;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.76f; headDepthY = 0.70f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::EYE_HIGHLIGHT_SUB: {
        const float gX = eyeBallX * eg.highlightSubX * anchors_.eyeGazeScaleX -
                         p[ParamId::ParamEyeJellyX] * 1.8f * std::max(0.55f, anchors_.eyeGazeScaleX);
        const float gY = -eyeBallY * eg.highlightSubY * anchors_.eyeGazeScaleY +
                         p[ParamId::ParamEyeJellyY] * 2.2f * std::max(0.55f, anchors_.eyeGazeScaleY);
        const float axSq = 1.0f - std::max(0.0f, -axParallax * sideSign) * 0.09f;
        const float offX = boxCx + gX * axSq;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          tmpX[vi] = offX + (srcX[vi] - boxCx) * axSq;
          tmpY[vi] = srcY[vi] + gY;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.75f; headDepthY = 0.70f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::EYE_STARRY: {
        const float gX = eyeBallX * ResolveStarryEyeGazeX(manifest_.render.eyeGaze, hasIndepPupil) * anchors_.eyeGazeScaleX +
                         p[ParamId::ParamEyeJellyX] * 3.0f * std::max(0.55f, anchors_.eyeGazeScaleX);
        const float gY = -eyeBallY * ResolveStarryEyeGazeY(manifest_.render.eyeGaze, hasIndepPupil) * anchors_.eyeGazeScaleY +
                         p[ParamId::ParamEyeJellyY] * 2.6f * std::max(0.55f, anchors_.eyeGazeScaleY);
        const float axSq = 1.0f - std::max(0.0f, -axParallax * sideSign) * 0.09f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          float rx = 0.0f, ry = 0.0f;
          Rotate2DCS(boxCx + (srcX[vi] - boxCx) * starTwinkle, boxCy + (srcY[vi] - boxCy) * starTwinkle,
                     boxCx, boxCy, partRotC, partRotS, rx, ry);
          tmpX[vi] = boxCx + (rx + gX - boxCx) * axSq;
          tmpY[vi] = ry + gY;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.76f; headDepthY = 0.70f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::EYE_LASHES_UPPER: {
        const float open = isLeftPart ? fOpenL_ : fOpenR_;
        const float smile = isLeftPart ? fSmileL_ : fSmileR_;
        const float closeAmt = std::max(0.0f, 1.0f - open);
        const float wideAmt = std::max(0.0f, open - 1.0f);
        const bool usePreLid = (precomp != nullptr && !hasBustOffset);
        const float axSq = 1.0f - std::max(0.0f, -axParallax * sideSign) * 0.10f;
        const float lashW = p[ParamId::ParamLashWiggle];
        const float lashY = lashW * 3.0f;
        const float lashX = lashW * 1.1f * sideSign;
        const float dropScale = (closeAmt * 18.0f - wideAmt * 4.5f) * anchors_.eyeBlinkScale;
        const float eyeCy = scleraPart ? (scleraPart->meta.bounds.y + scleraPart->meta.bounds.h * 0.58f) : 0.0f;
        const float lidScaleY = 0.05f + std::max(0.04f, open) * 0.95f;
        const bool doSmile = smile > 0.01f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          float x = srcX[vi], y = srcY[vi];
          const float lid0 = fLashBend_ ? (usePreLid ? precomp[vi].hairRootW : LidYAt(isLeftPart, x, false))
                                        : std::numeric_limits<float>::quiet_NaN();
          if (!std::isnan(lid0) && scleraPart) {
            const float reach = usePreLid ? precomp[vi].extra3 : std::max(0.0f, 1.0f - LidOutside(isLeftPart, x) * 0.1f);
            const float c = std::min(1.0f, closeAmt) * reach;
            const float thin = y < lid0 ? (1.0f - 0.4f * c) : (1.0f - 0.62f * c);
            const float lidBot = usePreLid ? precomp[vi].extra2 : LidYAt(isLeftPart, x, true);
            const float cover = (lidBot - lid0) * lidScaleY * SmoothStep01(0.6f, 1.0f, c);
            y = lid0 + ((lid0 - eyeCy) * (lidScaleY - 1.0f) + cover) * reach + (y - lid0) * thin;
          } else {
            const float dropCurve = precomp ? precomp[vi].w2 : EvalBezierPath1D(uvU[vi], 0.55f, 1.12f, 1.12f, 0.55f);
            y += dropScale * dropCurve;
          }
          if (doSmile) {
            y += smile * 3.2f * (precomp ? precomp[vi].extra : EvalBezierPath1D(uvU[vi], 0.15f, -0.45f, -0.45f, 0.15f));
          }
          const float wingW = precomp ? precomp[vi].w1 : (isLeftPart ? std::pow(uvU[vi], 2.2f) : std::pow(1.0f - uvU[vi], 2.2f));
          y += lashY * wingW;
          x += lashX * wingW;
          tmpX[vi] = boxCx + (x - boxCx) * axSq;
          tmpY[vi] = y;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.73f; headDepthY = 0.69f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::EYE_LASHES_LOWER: {
        const float open = isLeftPart ? fOpenL_ : fOpenR_;
        const float smile = isLeftPart ? fSmileL_ : fSmileR_;
        const bool usePreLid = (precomp != nullptr && !hasBustOffset);
        const float axSq = 1.0f - std::max(0.0f, -axParallax * sideSign) * 0.10f;
        const float eyeCy = scleraPart ? (scleraPart->meta.bounds.y + scleraPart->meta.bounds.h * 0.58f) : 0.0f;
        const float lidScaleY = 0.05f + std::max(0.04f, open) * 0.95f;
        const bool doSmile = smile > 0.01f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          const float x = srcX[vi];
          float y = srcY[vi];
          const float arch = precomp ? precomp[vi].w1 : EvalBezierPath1D(uvU[vi], 0.1f, 1.0f, 1.0f, 0.1f);
          const float bot0 = fLashBend_ ? (usePreLid ? precomp[vi].hairRootW : LidYAt(isLeftPart, x, true))
                                        : std::numeric_limits<float>::quiet_NaN();
          if (!std::isnan(bot0) && scleraPart) {
            const auto& sc = scleraPart->meta.bounds;
            float dy = (bot0 - eyeCy) * (lidScaleY - 1.0f);
            const float vs = (bot0 - sc.y) / sc.h;
            if (doSmile && vs > 0.5f) {
              const float us = Clamp01((x - sc.x) / sc.w);
              dy -= smile * 4.2f * EvalBezierPath1D(us, 0.0f, 1.0f, 1.0f, 0.0f) * ((vs - 0.5f) * 2.0f);
            }
            const float reach = usePreLid ? precomp[vi].extra3 : std::max(0.0f, 1.0f - LidOutside(isLeftPart, x) * 0.1f);
            y += dy * reach - smile * 4.2f * arch * (1.0f - reach);
          } else {
            y -= smile * 4.2f * arch;
          }
          tmpX[vi] = boxCx + (x - boxCx) * axSq;
          tmpY[vi] = y;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.72f; headDepthY = 0.68f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::EYE_CREASE: {
        const float open = isLeftPart ? fOpenL_ : fOpenR_;
        const float smile = isLeftPart ? fSmileL_ : fSmileR_;
        const float yGain = (std::max(0.0f, 1.0f - open) * 11.0f - std::max(0.0f, open - 1.0f) * 5.0f) * anchors_.eyeBlinkScale - smile * 1.8f;
        const float axSq = 1.0f - std::max(0.0f, -axParallax * sideSign) * 0.10f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          const float curve = precomp ? precomp[vi].w1 : EvalBezierPath1D(uvU[vi], 0.5f, 1.08f, 1.08f, 0.5f);
          tmpX[vi] = boxCx + (srcX[vi] - boxCx) * axSq;
          tmpY[vi] = srcY[vi] + yGain * curve;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.74f; headDepthY = 0.70f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::EYE_CLOSED: {
        const float yGain = (0.55f - (isLeftPart ? fSmileL_ : fSmileR_)) * 6.0f;
        const float axSq = 1.0f - std::max(0.0f, -axParallax * sideSign) * 0.10f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          const float curve = precomp ? precomp[vi].w1 : EvalBezierPath1D(uvU[vi], 0.1f, 1.1f, 1.1f, 0.1f);
          tmpX[vi] = boxCx + (srcX[vi] - boxCx) * axSq;
          tmpY[vi] = srcY[vi] + yGain * curve;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.73f; headDepthY = 0.69f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::EYE_GENERIC: {
        const float open = isLeftPart ? fOpenL_ : fOpenR_;
        const float sy = 0.25f + std::max(0.05f, open) * 0.75f;
        const float axSq = 1.0f - std::max(0.0f, -axParallax * sideSign) * 0.10f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          tmpX[vi] = boxCx + (srcX[vi] - boxCx) * axSq;
          tmpY[vi] = boxCy + (srcY[vi] - boxCy) * sy;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.73f; headDepthY = 0.69f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::BROW: {
        const float browYOff = -(isLeftPart ? p[ParamId::ParamBrowLY] : p[ParamId::ParamBrowRY]) * 10.5f;
        const float browForm38 = -(isLeftPart ? p[ParamId::ParamBrowLForm] : p[ParamId::ParamBrowRForm]) * 3.8f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          const float c = precomp ? precomp[vi].w1 : EvalBezierPath1D(uvU[vi], -0.3f, 1.0f, 1.0f, -0.3f);
          float rx = 0.0f, ry = 0.0f;
          Rotate2DCS(srcX[vi], srcY[vi] + browForm38 * c, boxCx, boxCy, partRotC, partRotS, rx, ry);
          tmpX[vi] = rx;
          tmpY[vi] = ry + browYOff;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.76f; headDepthY = 0.74f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::MOUTH_CLOSED: {
        if (useMouthEdges) {
          const float invHw = 0.5f / mouthEdges_.hw;
          for (size_t vi = 0; vi < nVerts; ++vi) {
            const float x = srcX[vi], y = srcY[vi];
            const float uM = Clamp01(0.5f + (x - mouthEdges_.cx) * invHw);
            const float top0 = SampleMouthEdgeY(mouthEdges_, x, false);
            const float seamDy = ComputeMouthBendSeamDy(uM, fMouthBendKin_);
            const float upperY = mouthEdges_.seamY + (top0 - mouthEdges_.seamY) * fMouthBendKin_.sTop + seamDy;
            tmpX[vi] = mouthEdges_.cx + (x - mouthEdges_.cx) * fMouthBendKin_.scaleX + fMouthBendKin_.shiftX;
            tmpY[vi] = upperY + (y - mouthEdges_.closedCenterY) * fMouthBendKin_.pressScale;
          }
        } else {
          const float widthFactor = std::max(
              0.45f, 0.92f + fMouthForm_ * 0.22f - fMouthPucker_ * 0.36f - fMouthPress_ * 0.14f - fMouthShrug_ * 0.10f + fMouthUpperUp_ * 0.06f);
          const float pressY = fMouthPress_ > 0.0f ? (1.0f - fMouthPress_ * 0.42f) : 1.0f;
          const float form5 = fMouthForm_ * 5.0f * (1.0f - fMouthPress_ * 0.35f);
          for (size_t vi = 0; vi < nVerts; ++vi) {
            const float u = uvU[vi], v = uvV[vi];
            const float cornerCurve = EvalBezierPath1D(u, 1.0f, -0.15f, -0.15f, 1.0f);
            float y = boxCy + (srcY[vi] - boxCy) * pressY - form5 * cornerCurve - fMouthX_ * (u - 0.5f) * 6.0f;
            if (fMouthShrug_ > 0.0f) y -= fMouthShrug_ * 4.4f * EvalBezierPath1D(u, -0.35f, 1.0f, 1.0f, -0.35f);
            y += -fMouthUpperUp_ * 1.8f * (1.0f - v) + fMouthLowerDown_ * 1.8f * v;
            tmpX[vi] = boxCx + (srcX[vi] - boxCx) * widthFactor + fMouthShiftX_;
            tmpY[vi] = y;
          }
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.76f; headDepthY = 0.70f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::MOUTH_POUT: {
        for (size_t vi = 0; vi < nVerts; ++vi) {
          float x = srcX[vi], y = srcY[vi];
          MouthShape(role, b, x, y, uvU[vi], uvV[vi], x, y);
          if (fMouthLine_) KeepMouthLine(part, vi, role, b, baseX[vi], baseY[vi], x, y);
          tmpX[vi] = x;
          tmpY[vi] = y;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.77f; headDepthY = 0.71f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::MOUTH_CAVITY: {
        const bool isLowerLip = StartsWithStr(part.meta.id, "mouth_lip_open");
        const bool doCavTongue = IsCavityTonguePartId(part.meta.id) && !fHasVisibleDedicatedTongueOut_ && fMouthTongueOut_ > 0.0f;
        if (useMouthEdges) {
          const float invHw = 0.5f / mouthEdges_.hw;
          if (isLowerLip) {
            for (size_t vi = 0; vi < nVerts; ++vi) {
              const float x = srcX[vi], y = srcY[vi];
              const float uM = Clamp01(0.5f + (x - mouthEdges_.cx) * invHw);
              const float seamDy = ComputeMouthBendSeamDy(uM, fMouthBendKin_);
              const float bot0 = SampleMouthEdgeY(mouthEdges_, x, true);
              const float lowerY = mouthEdges_.seamY + (bot0 - mouthEdges_.seamY) * fMouthBendKin_.sBot + seamDy;
              tmpX[vi] = mouthEdges_.cx + (x - mouthEdges_.cx) * fMouthBendKin_.scaleX + fMouthBendKin_.shiftX;
              tmpY[vi] = lowerY + (y - bot0);
            }
          } else {
            for (size_t vi = 0; vi < nVerts; ++vi) {
              const float x = srcX[vi], y = srcY[vi];
              const float uM = Clamp01(0.5f + (x - mouthEdges_.cx) * invHw);
              const float seamDy = ComputeMouthBendSeamDy(uM, fMouthBendKin_);
              const float dyFromSeam = y - mouthEdges_.seamY;
              tmpX[vi] = mouthEdges_.cx + (x - mouthEdges_.cx) * fMouthBendKin_.scaleX + fMouthBendKin_.shiftX;
              tmpY[vi] = mouthEdges_.seamY + dyFromSeam * (dyFromSeam < 0.0f ? fMouthBendKin_.sTop : fMouthBendKin_.sBot) + seamDy;
            }
          }
        } else {
          for (size_t vi = 0; vi < nVerts; ++vi) {
            float x = srcX[vi], y = srcY[vi];
            MouthShape(role, b, x, y, uvU[vi], uvV[vi], x, y);
            if (fMouthLine_) KeepMouthLine(part, vi, role, b, baseX[vi], baseY[vi], x, y);
            tmpX[vi] = x;
            tmpY[vi] = y;
          }
        }
        if (doCavTongue) {
          for (size_t vi = 0; vi < nVerts; ++vi) {
            ApplyTongueProtrusionDelta(tmpX[vi], tmpY[vi], uvV[vi], b, fMouthShiftX_, fMouthX_, fMouthTongueOut_, tmpX[vi], tmpY[vi]);
          }
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.76f; headDepthY = 0.70f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::MOUTH_TEETH: {
        const float topY = b.y + b.h * 0.22f;
        const float teethScaleY = (0.55f + fMouthOpen_ * 0.45f + fMouthUpperUp_ * 0.18f) * (1.0f - fMouthPress_ * 0.26f);
        const float sx = std::max(0.55f, fMouthScaleX_ * 0.94f);
        const float shX = fMouthShiftX_ * 0.96f;
        const float yConst = -fMouthForm_ * 1.5f - fMouthUpperUp_ * 2.2f - fMouthShrug_ * 2.2f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          tmpX[vi] = boxCx + (srcX[vi] - boxCx) * sx + shX;
          tmpY[vi] = topY + (srcY[vi] - topY) * teethScaleY + yConst - fMouthX_ * (uvU[vi] - 0.5f) * 3.6f;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.76f; headDepthY = 0.70f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::MOUTH_TONGUE: {
        const float effTongue = fHasVisibleDedicatedTongueOut_ ? 0.0f : fMouthTongueOut_;
        if (useMouthEdges) {
          for (size_t vi = 0; vi < nVerts; ++vi) {
            DeformMouthBendFallbackTongue(srcX[vi], srcY[vi], uvV[vi], b, mouthEdges_, fMouthBendKin_, effTongue, tmpX[vi], tmpY[vi]);
          }
        } else {
          for (size_t vi = 0; vi < nVerts; ++vi) {
            DeformTongueVertex(srcX[vi], srcY[vi], uvU[vi], uvV[vi], b, fMouthScaleX_, fMouthShiftX_, fMouthOpen_, fMouthPucker_, fMouthX_, effTongue, false, tmpX[vi], tmpY[vi]);
          }
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.76f; headDepthY = 0.70f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::MOUTH_TONGUE_OUT: {
        if (useMouthEdges) {
          for (size_t vi = 0; vi < nVerts; ++vi) {
            DeformMouthBendTongueOut(srcX[vi], srcY[vi], uvV[vi], mouthEdges_, fMouthBendKin_, fMouthTongueOut_, &b, tmpX[vi], tmpY[vi]);
          }
        } else {
          for (size_t vi = 0; vi < nVerts; ++vi) {
            DeformTongueVertex(srcX[vi], srcY[vi], uvU[vi], uvV[vi], b, fMouthScaleX_, fMouthShiftX_, fMouthOpen_, fMouthPucker_, fMouthX_, fMouthTongueOut_, true, tmpX[vi], tmpY[vi]);
          }
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.77f; headDepthY = 0.71f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::MOUTH_GENERIC: {
        const float gSy = (0.4f + fMouthOpen_ * 0.65f + fMouthUpperUp_ * 0.1f + fMouthLowerDown_ * 0.12f) * (1.0f - fMouthPress_ * 0.30f);
        const float sx = std::max(0.5f, fMouthScaleX_);
        const float shY = -fMouthShrug_ * 2.4f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          const float v = uvV[vi];
          tmpX[vi] = boxCx + (srcX[vi] - boxCx) * sx + fMouthShiftX_;
          tmpY[vi] = boxCy + (srcY[vi] - boxCy) * gSy + shY - fMouthUpperUp_ * 1.4f * (1.0f - v) + fMouthLowerDown_ * 1.6f * v;
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_FEATURE;
        headDepthX = 0.76f; headDepthY = 0.70f; headPersp = 0.05f; headIsFeature = true;
        break;
      }
      case PartRole::AHOGE: {
        const float sy = 1.0f + p[ParamId::ParamCatEarBounce] * 0.085f * pScale;
        const float ah11 = p[ParamId::ParamAhoge] * 11.0f * pScale;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          const float tipFlex = 1.0f - uvV[vi];
          Rotate2DCS(srcX[vi] + ah11 * tipFlex * tipFlex, rootY + (srcY[vi] - rootY) * sy,
                     rootX, rootY, partRotC, partRotS, tmpX[vi], tmpY[vi]);
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_HAIR;
        headDepthX = 0.72f; headDepthY = 0.88f; headPersp = 0.04f;
        break;
      }
      case PartRole::PROP_HEAD: {
        const float dy = -p[ParamId::ParamCatEarBounce] * 5.2f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          Rotate2DCS(srcX[vi], srcY[vi] + dy, rootX, rootY, partRotC, partRotS, tmpX[vi], tmpY[vi]);
        }
        inTmp = true;
        pass2 = Pass2Kind::HEAD_HAIR;
        headDepthX = 0.92f; headDepthY = 0.94f; headPersp = 0.06f;
        break;
      }
      case PartRole::PROP_SHOULDER: {
        for (size_t vi = 0; vi < nVerts; ++vi) {
          float rx = 0.0f, ry = 0.0f;
          Rotate2DCS(srcX[vi], srcY[vi], rootX, rootY, partRotC, partRotS, rx, ry);
          tmpX[vi] = rx;
          tmpY[vi] = ry + propBob;
        }
        inTmp = true;
        pass2 = Pass2Kind::BODY;
        bodyDepthParallax = 1.02f; bodyApplyBreathLift = true;
        break;
      }
      case PartRole::PROP_HAND: {
        for (size_t vi = 0; vi < nVerts; ++vi) {
          float rx = 0.0f, ry = 0.0f;
          Rotate2DCS(srcX[vi], srcY[vi], rootX, rootY, partRotC, partRotS, rx, ry);
          tmpX[vi] = rx + propDrift;
          tmpY[vi] = ry + propBob;
        }
        inTmp = true;
        pass2 = Pass2Kind::BODY;
        bodyDepthParallax = 0.45f; bodyApplyBreathLift = true;
        break;
      }
      case PartRole::PROP_FLOAT: {
        const float ox = propDrift + fAx_ * 0.26f;
        const float oy = propBob + fAy_ * 0.16f;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          float rx = 0.0f, ry = 0.0f;
          Rotate2DCS(srcX[vi], srcY[vi], rootX, rootY, partRotC, partRotS, rx, ry);
          tmpX[vi] = rx + ox;
          tmpY[vi] = ry + oy;
        }
        inTmp = true;
        pass2 = Pass2Kind::NONE;
        break;
      }
      case PartRole::FALLBACK_HEAD: {
        pass2 = Pass2Kind::HEAD_GENERIC;
        headDepthX = 0.35f; headDepthY = 0.35f; headPersp = 0.05f;
        break;
      }
      case PartRole::FALLBACK_BODY:
      default: {
        pass2 = Pass2Kind::BODY;
        bodyDepthParallax = 1.0f; bodyApplyBreathLift = true;
        break;
      }
    }
  }

  // Pass 2: Vectorized 8-wide AVX2/SSE2 global transform (Body / SkullHair+Relax / SkullFeature / SkullFace / FallbackHead)
  srcX = inTmp ? tmpX : baseX;
  srcY = inTmp ? tmpY : baseY;

  auto fillSkullCommon = [&]() -> SimdSkullCommon {
    SimdSkullCommon sc;
    sc.cx = activeSkull.Cx();
    sc.cy = activeSkull.Cy();
    sc.c = activeSkull.C();
    sc.s = activeSkull.S();
    sc.size = activeSkull.Size();
    sc.cInvSize = activeSkull.CInvSize();
    sc.sInvSize = activeSkull.SInvSize();
    sc.yaw = activeSkull.Yaw();
    sc.pitch = activeSkull.Pitch();
    sc.neckU = activeSkull.neckU;
    sc.neckV = activeSkull.neckV;
    sc.headBase0X = fHeadBase0X_;
    sc.headBase0Y = fHeadBase0Y_;
    sc.liveHeadPivotX = fLiveHeadPivotX_;
    sc.liveHeadPivotY = fLiveHeadPivotY_;
    sc.cosHeadRoll = fCosHeadRoll_;
    sc.sinHeadRoll = fSinHeadRoll_;
    return sc;
  };

  auto runHeadFallback = [&]() {
    SimdHeadFallbackParams hp;
    hp.headBase0X = fHeadBase0X_;
    hp.headBase0Y = fHeadBase0Y_;
    hp.liveHeadPivotX = fLiveHeadPivotX_;
    hp.liveHeadPivotY = fLiveHeadPivotY_;
    hp.cosHeadRoll = fCosHeadRoll_;
    hp.sinHeadRoll = fSinHeadRoll_;
    const float ps = fHead9AxisParallaxScale_;
    hp.axPs = fAx_ * ps;
    hp.ayPs = fAy_ * ps;
    hp.absAxPs = std::fabs(fAx_) * ps;
    hp.depthX = headDepthX;
    hp.depthY = headDepthY;
    hp.perspScale = headPersp;
    hp.useRootWeight = headUseRootW;
    ApplyHeadTransformFallbackBatch(
        hp, srcX, srcY, headUseRootW ? part.preHairRootW.data() : nullptr, tmpX, tmpY, nVerts);
    inTmp = true;
    if (hairRelaxFactor > 0.0f && fHairSpan_ > 0.0f && std::fabs(fTotalHeadRoll_) >= 1e-5f) {
      for (size_t vi = 0; vi < nVerts; ++vi) {
        RelaxHair(baseY[vi], hairRelaxFactor, hairRelaxIsBack, tmpX[vi], tmpY[vi]);
      }
    }
  };

  if (pass2 == Pass2Kind::BODY) {
    const auto bp = makeBodyParams(bodyDepthParallax, bodyApplyBreathLift);
    EvalBodyPointsBatch(bp, srcX, srcY, tmpX, tmpY, nVerts);
    inTmp = true;
  } else if (pass2 == Pass2Kind::HEAD_HAIR) {
    if (activeSkull.active && activeSkull.frameCache && activeSkull.frameCache->hairValid) {
      SimdSkullHairParams sp;
      sp.sk = fillSkullCommon();
      const HairKind hk = HairKindOf(role);
      const auto* fc = activeSkull.frameCache;
      if (activeSkull.HasAnchor()) {
        sp.hasAnchor = true;
        float hdu = 0.0f, hdv = 0.0f;
        const int idx = static_cast<int>(hk) - 1;
        if (idx >= 0 && idx < 4) {
          SampleBlendedHairGrid(hk, fc->hairGrids[idx], activeSkull.AnchorU(), activeSkull.AnchorV(), hdu, hdv, true);
        }
        sp.anchorDu = hdu - activeSkull.neckU;
        sp.anchorDv = hdv - activeSkull.neckV;
      } else if (activeSkull.crownSeal) {
        if (role == PartRole::MAID_HEADDRESS) {
          sp.primaryGrid = &fc->hairGrids[1];    // SIDE
          sp.secondaryGrid = &fc->hairGrids[3];  // HEADWEAR
          sp.crownSealMode = 1;
        } else if (role == PartRole::AHOGE) {
          sp.primaryGrid = &fc->hairGrids[1];    // SIDE
        } else if (role == PartRole::HAIR_BANGS) {
          sp.primaryGrid = &fc->hairGrids[0];    // BANGS
          sp.primaryDome = &hair_detail::GetHairKeyforms(HairKind::BANGS).dome;
          sp.secondaryGrid = &fc->hairGrids[1];  // SIDE
          sp.crownSealMode = 2;
        } else {
          const int idx = static_cast<int>(hk) - 1;
          sp.primaryGrid = (idx >= 0 && idx < 4) ? &fc->hairGrids[idx] : nullptr;
          if (hk == HairKind::BANGS) sp.primaryDome = &hair_detail::GetHairKeyforms(HairKind::BANGS).dome;
        }
      } else {
        const int idx = static_cast<int>(hk) - 1;
        sp.primaryGrid = (idx >= 0 && idx < 4) ? &fc->hairGrids[idx] : nullptr;
        if (hk == HairKind::BANGS) sp.primaryDome = &hair_detail::GetHairKeyforms(HairKind::BANGS).dome;
      }
      if (hairRelaxFactor > 0.0f && fHairSpan_ > 0.0f && std::fabs(fTotalHeadRoll_) >= 1e-5f) {
        sp.totalHeadRoll = fTotalHeadRoll_;
        sp.relaxFactor = hairRelaxFactor;
        sp.relaxStartY = hairRelaxIsBack ? (fHeadBase0Y_ - 0.10f * fHairSpan_) : (fNeckBase0Y_ - 0.12f * fHairSpan_);
        sp.relaxInvRamp = 1.0f / ((hairRelaxIsBack ? 2.8f : 1.55f) * fHairSpan_);
      }
      ProjectSkullHairBatch(sp, srcX, srcY, hairRelaxFactor > 0.0f ? baseY : nullptr, tmpX, tmpY, nVerts);
      inTmp = true;
    } else if (activeSkull.active) {
      // Zero-yaw/pitch frame (frameCache.hairValid == false): pure head-roll transform + optional RelaxHair
      SimdSkullHairParams sp;
      sp.sk = fillSkullCommon();
      if (hairRelaxFactor > 0.0f && fHairSpan_ > 0.0f && std::fabs(fTotalHeadRoll_) >= 1e-5f) {
        sp.totalHeadRoll = fTotalHeadRoll_;
        sp.relaxFactor = hairRelaxFactor;
        sp.relaxStartY = hairRelaxIsBack ? (fHeadBase0Y_ - 0.10f * fHairSpan_) : (fNeckBase0Y_ - 0.12f * fHairSpan_);
        sp.relaxInvRamp = 1.0f / ((hairRelaxIsBack ? 2.8f : 1.55f) * fHairSpan_);
      }
      ProjectSkullHairBatch(sp, srcX, srcY, hairRelaxFactor > 0.0f ? baseY : nullptr, tmpX, tmpY, nVerts);
      inTmp = true;
    } else {
      runHeadFallback();
    }
  } else if (pass2 == Pass2Kind::HEAD_FEATURE) {
    if (activeSkull.active) {
      SimdSkullFeatureParams sp;
      sp.sk = fillSkullCommon();
      sp.sinX = activeSkull.SinX();
      sp.cosXm1 = activeSkull.CosXm1();
      sp.sinY = activeSkull.SinY();
      sp.cosY = activeSkull.CosY();
      sp.cosYm1 = activeSkull.CosYm1();
      sp.pivotU = activeSkull.pivotU;
      sp.tilt = activeSkull.Tilt();
      sp.chin = activeSkull.chin;
      sp.invChin = activeSkull.InvChin();
      sp.up = activeSkull.Up();
      sp.down = activeSkull.Down();
      sp.turnAbs = activeSkull.TurnAbs();
      sp.turnSign = activeSkull.TurnSign();
      sp.chinLiftCoeff = activeSkull.ChinLiftCoeff();
      sp.foreshortenNonEye = activeSkull.ForeshortenNonEye();
      sp.duPinchCoeff = activeSkull.DuPinchCoeff();
      const bool lipsRole =
          (static_cast<int>(role) >= static_cast<int>(PartRole::MOUTH_CLOSED) &&
           static_cast<int>(role) <= static_cast<int>(PartRole::MOUTH_GENERIC)) ||
          role == PartRole::MOUTH_TONGUE_OUT;
      const bool nose = (role == PartRole::NOSE);
      sp.zRoleBias = nose ? 0.12f : (lipsRole ? 0.07f : 0.0f);
      sp.swayM1 = headIsFeature ? (nose ? activeSkull.NoseSwayM1() : (lipsRole ? activeSkull.MouthSwayM1() : activeSkull.EyeSwayM1())) : 0.0f;
      sp.center = lipsRole ? activeSkull.mouth : (nose ? activeSkull.mouth * 0.5f : 0.0f);
      sp.isEye = static_cast<int>(role) >= static_cast<int>(PartRole::EYE_SCLERA) &&
                 static_cast<int>(role) <= static_cast<int>(PartRole::EYE_GENERIC);
      sp.rise = nose ? 0.16f : (lipsRole ? 0.145f : 0.125f);
      sp.fall = nose ? 0.23f : (lipsRole ? 0.20f : 0.225f);
      if (static_cast<int>(role) >= static_cast<int>(PartRole::EYE_IRIS) &&
          static_cast<int>(role) <= static_cast<int>(PartRole::EYE_STARRY)) {
        sp.irisDvAdd = sp.chin * (0.022f * sp.down - 0.012f * sp.up);
      }
      sp.turnDuAdd = sp.sk.yaw * (nose ? 0.058f : (lipsRole ? 0.04f : 0.01f));
      if (role == PartRole::BLUSH && activeSkull.profile && activeSkull.profile->valid &&
          sp.sk.yaw != 0.0f && activeSkull.frameCache && activeSkull.frameCache->faceCorrValid[1] &&
          !activeSkull.frameCache->faceCorrRows[1].empty()) {
        sp.hasFaceCorr = true;
        sp.corrRows = activeSkull.frameCache->faceCorrRows[1].data();
        sp.corrRowCount = static_cast<int>(activeSkull.frameCache->faceCorrRows[1].size());
        sp.corrV0 = activeSkull.frameCache->faceCorrV0;
        sp.corrInvStep = activeSkull.frameCache->faceCorrInvStep;
        sp.profileWidth = activeSkull.profile->width;
        sp.invProfileWidth = 1.0f / std::max(1e-5f, activeSkull.profile->width);
      }
      ProjectSkullFeatureBatch(sp, srcX, srcY, tmpX, tmpY, nVerts);
      inTmp = true;
    } else {
      runHeadFallback();
    }
  } else if (pass2 == Pass2Kind::HEAD_FACE) {
    if (activeSkull.active) {
      SimdSkullFaceParams sp;
      sp.sk = fillSkullCommon();
      sp.sinX = activeSkull.SinX();
      sp.cosXm1 = activeSkull.CosXm1();
      sp.sinY = activeSkull.SinY();
      sp.cosY = activeSkull.CosY();
      sp.cosYm1 = activeSkull.CosYm1();
      sp.pivotU = activeSkull.pivotU;
      sp.tilt = activeSkull.Tilt();
      sp.chin = activeSkull.chin;
      sp.invChin = activeSkull.InvChin();
      sp.up = activeSkull.Up();
      sp.down = activeSkull.Down();
      sp.turnAbs = activeSkull.TurnAbs();
      sp.turnSign = activeSkull.TurnSign();
      sp.chinLiftCoeff = activeSkull.ChinLiftCoeff();
      sp.isFaceBaseOrExtra = (role == PartRole::FACE_BASE || role == PartRole::FACE_EXTRA);
      sp.curvature = sp.isFaceBaseOrExtra ? 0.6f : 0.0f;
      sp.crownSeal = activeSkull.crownSeal;
      const int grp = (role == PartRole::EAR) ? 2 : 0;
      if (activeSkull.profile && activeSkull.profile->valid && sp.sk.yaw != 0.0f &&
          activeSkull.frameCache && activeSkull.frameCache->faceCorrValid[grp] &&
          !activeSkull.frameCache->faceCorrRows[grp].empty()) {
        sp.hasFaceCorr = true;
        sp.corrRows = activeSkull.frameCache->faceCorrRows[grp].data();
        sp.corrRowCount = static_cast<int>(activeSkull.frameCache->faceCorrRows[grp].size());
        sp.corrV0 = activeSkull.frameCache->faceCorrV0;
        sp.corrInvStep = activeSkull.frameCache->faceCorrInvStep;
        sp.profileWidth = activeSkull.profile->width;
        sp.invProfileWidth = 1.0f / std::max(1e-5f, activeSkull.profile->width);
        sp.profileBot = activeSkull.profile->bot;
      }
      if (sp.isFaceBaseOrExtra && activeSkull.frameCache && activeSkull.frameCache->hairValid) {
        sp.bangsGrid = &activeSkull.frameCache->hairGrids[0];
        sp.bangsDome = &hair_detail::GetHairKeyforms(HairKind::BANGS).dome;
        sp.sideGrid = &activeSkull.frameCache->hairGrids[1];
      }
      ProjectSkullFaceBatch(sp, srcX, srcY, tmpX, tmpY, nVerts);
      inTmp = true;
    } else if (role == PartRole::FACE_BASE) {
      const float chinDenom = std::max(0.05f, 1.0f - chinStart);
      for (size_t vi = 0; vi < nVerts; ++vi) {
        const float chinLock = precomp ? precomp[vi].w1
                                       : (1.0f - std::pow(std::max(0.0f, (uvV[vi] - chinStart) / chinDenom), 1.5f) * chinStr);
        ApplyHeadTransformSkull(activeSkull, role, srcX[vi], srcY[vi], 0.42f * chinLock, 0.36f * chinLock, 0.055f, false, tmpX[vi], tmpY[vi]);
      }
      inTmp = true;
    } else {
      runHeadFallback();
    }
  } else if (pass2 == Pass2Kind::HEAD_GENERIC) {
    if (activeSkull.active) {
      for (size_t vi = 0; vi < nVerts; ++vi) {
        ApplyHeadTransformSkull(activeSkull, role, srcX[vi], srcY[vi], headDepthX, headDepthY, headPersp, headIsFeature, tmpX[vi], tmpY[vi]);
      }
      inTmp = true;
    } else {
      runHeadFallback();
    }
  }

  ensureInTmp();

  // Pass 3A: Sparse neck-join blend (only ~20-40 vertices instead of testing all 3,300+!)
  if (applyNeckJoin && !part.neckJoinIndices.empty()) {
    const float bodyInnerSub = (role == PartRole::BODY_INNER)
                                   ? (poseSpan_ * (0.095f * std::fabs(fAy_) + 0.03f * std::fabs(fAx_)))
                                   : 0.0f;
    const size_t nNj = part.neckJoinIndices.size();
    for (size_t k = 0; k < nNj; ++k) {
      const uint32_t vi = part.neckJoinIndices[k];
      const float bx0 = baseX[vi], by0 = baseY[vi];
      activeSkull.Project(bx0, by0, PartRole::FACE_BASE, false);
      const float dx = activeSkull.x - fHeadBase0X_, dy = activeSkull.y - fHeadBase0Y_;
      const float hx = fLiveHeadPivotX_ + dx * fCosHeadRoll_ - dy * fSinHeadRoll_;
      const float hy = fLiveHeadPivotY_ + dx * fSinHeadRoll_ + dy * fCosHeadRoll_;
      float tx = 0.0f, ty = 0.0f;
      EvalBodyPoint(bx0, by0, 1.0f, true, tx, ty);
      const float blend = part.neckJoinWeights[k] * neckJoinGain;
      tmpX[vi] += (hx * 0.68f + tx * 0.32f - tmpX[vi]) * blend;
      tmpY[vi] += (hy * 0.68f + ty * 0.32f - tmpY[vi]) * blend - blend * bodyInnerSub;
    }
  }

  // Pass 3B: Pre-rotated row-collapsed Head9Axis cubic warps (8-wide AVX2 FMA, 9x fewer FLOPs!)
  if (hasH9Warp && !part.isCustomMesh) {
    if (h9GroupActive && !part.h9GrpRowBv4.empty()) {
      float rotDx[16], rotDy[16];
      for (int k = 0; k < 16; ++k) {
        const float dx = h9Group->liveDx[k];
        const float dy = h9Group->liveDy[k];
        rotDx[k] = dx * fCosHeadRoll_ - dy * fSinHeadRoll_;
        rotDy[k] = dx * fSinHeadRoll_ + dy * fCosHeadRoll_;
      }
      ApplyRowCubicWarpBatch(
          part.cols, part.rows,
          part.h9GrpColBu0.data(), part.h9GrpColBu1.data(), part.h9GrpColBu2.data(), part.h9GrpColBu3.data(),
          part.h9GrpRowBv4.data(), rotDx, rotDy, tmpX, tmpY);
    }
    if (h9PartActive && !part.rowBv4.empty()) {
      float rotDx[16], rotDy[16];
      for (int k = 0; k < 16; ++k) {
        const float dx = h9PartDx[k];
        const float dy = h9PartDy[k];
        rotDx[k] = dx * fCosHeadRoll_ - dy * fSinHeadRoll_;
        rotDy[k] = dx * fSinHeadRoll_ + dy * fCosHeadRoll_;
      }
      ApplyRowCubicWarpBatch(
          part.cols, part.rows,
          part.colBu0.data(), part.colBu1.data(), part.colBu2.data(), part.colBu3.data(),
          part.rowBv4.data(), rotDx, rotDy, tmpX, tmpY);
    }
  }

  // Pass 3C: Vectorized 8-wide Body 6DoF projection
  if (body6Dof_.active) {
    const float w = role == PartRole::PROP_FLOAT ? 0.45f : 1.0f;
    SimdBody6DofParams d;
    d.px = body6Dof_.posX * w;
    d.py = body6Dof_.posY * w;
    d.pz = body6Dof_.posZ * w;
    d.pivotX = body6Dof_.pivotX;
    d.pivotY = body6Dof_.pivotY;
    d.focusY = body6Dof_.focusY;
    d.invSpan115 = 1.0f / (body6Dof_.upperSpan * 1.15f);
    const float vertRef = std::min(body6Dof_.canvasH, body6Dof_.upperSpan * 2.2f);
    const float dyK = (d.py >= 0.0f ? -d.py * 0.042f : -d.py * 0.068f) * vertRef;
    d.dxBase = d.px * body6Dof_.canvasW * 0.032f;
    d.dxSpan = d.px * body6Dof_.canvasW * 0.058f;
    d.dyPosBase = dyK * 0.45f;
    d.dyPosSpan = dyK * 0.55f;
    d.dyLeanSpan = d.pz * 0.022f * vertRef;
    d.sxBase = 1.0f + d.pz * 0.055f;
    d.sxSpan = d.pz * 0.085f;
    d.syBase = 1.0f + d.pz * 0.055f;
    d.sySpan = d.pz * 0.075f;
    ApplyBody6DofBatch(d, tmpX, tmpY, nVerts);
  }

  // Pass 3C-bis: Hybrid Spine Skeletal Composition (AVX2 4-bone LBS or Rigid Bone additive delta!)
  if (skeleton_.HasSkeleton() && part.skinHybrid && (part.hasLbsSkinning || part.rigidBoneIndex >= 0)) {
    if (part.hasLbsSkinning) {
      SkinVerticesLbs4Batch(
          skeleton_.WorldMatrices(), skeleton_.BoneCount(),
          part.skinBoneIdx0.data(), part.skinBoneIdx1.data(), part.skinBoneIdx2.data(), part.skinBoneIdx3.data(),
          part.skinLocalX0.data(), part.skinLocalY0.data(), part.skinWeight0.data(),
          part.skinLocalX1.data(), part.skinLocalY1.data(), part.skinWeight1.data(),
          part.skinLocalX2.data(), part.skinLocalY2.data(), part.skinWeight2.data(),
          part.skinLocalX3.data(), part.skinLocalY3.data(), part.skinWeight3.data(),
          part.baseX.data(), part.baseY.data(), tmpX, tmpY, nVerts);
    } else if (part.rigidBoneIndex >= 0 && static_cast<size_t>(part.rigidBoneIndex) < skeleton_.BoneCount()) {
      TransformRigidBone2DBatch(
          skeleton_.DeltaMatrices()[static_cast<size_t>(part.rigidBoneIndex)],
          part.baseX.data(), part.baseY.data(), tmpX, tmpY, nVerts);
    }
  }

  // Pass 3D: Pure write-only AVX2 scatter into deformedPositions & stream-0 sharedStagingPos_
  ScatterDeformedPosBatch(
      tmpX, tmpY,
      dst.data(),
      sharedStagingPos_.data() + static_cast<size_t>(part.baseVertexLocation) * 2,
      nVerts);

  if (skull_.active && role == PartRole::CAT_EAR) {
    SkullSurface& sk = gTlsSkull ? *gTlsSkull : skull_;
    sk.ClearAnchor();
  }

  part.liveOpacity = opacity;
  part.liveLedGlow = ledGlow;
  part.liveCheekBlush = cheekBlush;
  part.liveSparkleBoost = sparkleBoost;
}

void LangRigEngine::EnsureDeformWorkers() {
  if (!deformWorkers_.empty()) return;
  const unsigned int hw = std::thread::hardware_concurrency();
  const size_t autoCores = std::clamp<size_t>(hw == 0 ? 4u : hw, 2u, 8u);
  const size_t totalCores =
      viewCfg_.deformThreads > 0
          ? std::clamp<size_t>(static_cast<size_t>(viewCfg_.deformThreads), 1u, 8u)
          : autoCores;
  if (totalCores <= 1u) return;
  const size_t bgWorkers = totalCores - 1;  // Main thread also participates!
  deformStop_ = false;
  deformWorkers_.reserve(bgWorkers);
  for (size_t w = 0; w < bgWorkers; ++w) {
    deformWorkers_.emplace_back([this]() {
      uint64_t seenGen = 0;
      while (true) {
        {
          std::unique_lock<std::mutex> lock(deformMu_);
          deformCv_.wait(lock, [&]() { return deformStop_ || deformJobGen_ != seenGen; });
          if (deformStop_) return;
          seenGen = deformJobGen_;
        }

        const ParamValues* pPtr = deformJobParams_;
        if (pPtr) {
          SkullSurface localSkull = skull_;
          ScopedThreadSkull skullScope(&localSkull, PartRole::FACE_BASE);
          const size_t nParts = parts_.size();
          constexpr size_t kChunk = 8;
          while (true) {
            const size_t start = deformNextPart_.fetch_add(kChunk, std::memory_order_relaxed);
            if (start >= nParts) break;
            const size_t end = std::min(nParts, start + kChunk);
            for (size_t idx = start; idx < end; ++idx) {
              if (idx >= deformRunMask_.size() || !deformRunMask_[idx]) continue;
              DeformPart(parts_[idx], *pPtr, deformRunMask_[idx] == 2);
            }
          }
        }

        deformRemainingWorkers_.fetch_sub(1, std::memory_order_release);
      }
    });
  }
}

void LangRigEngine::StopDeformWorkers() {
  if (deformWorkers_.empty()) return;
  {
    std::lock_guard<std::mutex> lock(deformMu_);
    deformStop_ = true;
  }
  deformCv_.notify_all();
  for (auto& th : deformWorkers_) {
    if (th.joinable()) th.join();
  }
  deformWorkers_.clear();
  deformStop_ = false;
}

void LangRigEngine::ApplyGripBindings() {
  for (size_t idx = 0; idx < parts_.size(); ++idx) {
    if (idx < deformRunMask_.size() && !deformRunMask_[idx]) continue;
    auto& part = parts_[idx];
    if (!part.meta.grip.has_value() || !part.meta.visible || part.gripTargetIndex < 0) continue;
    const auto& target = parts_[static_cast<size_t>(part.gripTargetIndex)];
    if (!target.meta.visible) continue;
    const float gx = part.meta.grip->atX;
    const float gy = part.meta.grip->atY;
    GripGridMesh tMesh{&target.deformedPositions, target.cols, target.rows, target.uBreaks, target.vBreaks, target.meta.bounds};
    GripGridMesh sMesh{&part.deformedPositions, part.cols, part.rows, part.uBreaks, part.vBreaks, part.meta.bounds};
    float tx = 0.0f, ty = 0.0f, sx = 0.0f, sy = 0.0f;
    SampleGrid(tMesh, gx, gy, tx, ty);
    SampleGrid(sMesh, gx, gy, sx, sy);
    ApplyGripOffsetInPlace(part.deformedPositions, part.basePositions, part.rootX, part.rootY, gx, gy, tx - sx, ty - sy);
    if (!part.deformedPositions.empty()) {
      std::memcpy(
          sharedStagingPos_.data() + static_cast<size_t>(part.baseVertexLocation) * 2,
          part.deformedPositions.data(),
          part.deformedPositions.size() * sizeof(float));
    }
  }
}

// ---------------------------------------------------------------------------
// Direct3D 11 Multi-Pass Rendering
// ---------------------------------------------------------------------------

void LangRigEngine::DrawClipMask(
    LoadedPart& maskPart,
    AuxRenderTargets& activeAux,
    ID3D11RenderTargetView* mainRtv,
    ID3D11DepthStencilView* mainDsv,
    uint32_t width,
    uint32_t height) {
  if (!EnsureAuxClip(activeAux)) return;
  clipRtv_ = activeAux.clipRtv.Get();
  clipSrv_ = activeAux.clipSrv.Get();

  ID3D11ShaderResourceView* nullSrv = nullptr;
  context_->PSSetShaderResources(1, 1, &nullSrv);

  ID3D11RenderTargetView* rtv = clipRtv_;
  context_->OMSetRenderTargets(1, &rtv, nullptr);
  context_->OMSetDepthStencilState(dsDisabled_.Get(), 0);
  const float zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  context_->ClearRenderTargetView(clipRtv_, zero);

  const float bf[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  context_->OMSetBlendState(blendReplace_.Get(), bf, 0xFFFFFFFF);
  DrawPartMesh(maskPart, 1.0f, 0.0f, 0.0f, 0.0f, 4, 0.0f, 0.0f, false);

  context_->OMSetBlendState(blendPremul_.Get(), bf, 0xFFFFFFFF);
  context_->OMSetRenderTargets(1, &mainRtv, mainDsv);
  ID3D11ShaderResourceView* clipSrv = clipSrv_;
  context_->PSSetShaderResources(1, 1, &clipSrv);
  (void)width;
  (void)height;
}

bool LangRigEngine::EnsureBackdropTarget(
    AuxRenderTargets& aux, uint32_t width, uint32_t height, DXGI_FORMAT fmt) {
  if (!device_ || width == 0 || height == 0 || fmt == DXGI_FORMAT_UNKNOWN) return false;
  if (aux.backdropTex && aux.backdropSrv &&
      aux.backdropW >= width && aux.backdropH >= height && aux.backdropFormat == fmt) {
    return true;
  }
  aux.backdropSrv.Reset();
  aux.backdropTex.Reset();
  aux.backdropW = 0;
  aux.backdropH = 0;
  aux.backdropFormat = DXGI_FORMAT_UNKNOWN;

  D3D11_TEXTURE2D_DESC td = {};
  td.Width = width;
  td.Height = height;
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = fmt;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_DEFAULT;
  td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  if (FAILED(device_->CreateTexture2D(&td, nullptr, &aux.backdropTex))) return false;
  if (FAILED(device_->CreateShaderResourceView(aux.backdropTex.Get(), nullptr, &aux.backdropSrv))) {
    aux.backdropTex.Reset();
    return false;
  }
  aux.backdropW = width;
  aux.backdropH = height;
  aux.backdropFormat = fmt;
  return true;
}

void LangRigEngine::DrawPartWithBlend(
    LoadedPart& part,
    ID3D11Texture2D* sceneTex,
    const D3D11_TEXTURE2D_DESC& sDesc,
    AuxRenderTargets& activeAux,
    bool sceneIsTransparent,
    bool& ioUsingBlendPs,
    ID3D11BlendState*& ioCurBlend,
    float opacity,
    float ledGlow,
    float cheekBlush,
    float sparkleBoost,
    float offsetX,
    float offsetY,
    bool useClip) {
  const float bf[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  auto setPipeline = [&](bool blendPs, ID3D11BlendState* bs) {
    if (ioUsingBlendPs != blendPs) {
      context_->PSSetShader(blendPs ? psBlend_.Get() : ps_.Get(), nullptr, 0);
      ioUsingBlendPs = blendPs;
    }
    if (ioCurBlend != bs) {
      context_->OMSetBlendState(bs, bf, 0xFFFFFFFF);
      ioCurBlend = bs;
    }
  };

  const auto blendMode = part.meta.blendMode;
  if (blendMode == LayerBlendMode::Normal) {
    setPipeline(false, blendPremul_.Get());
    DrawPartMesh(part, opacity, ledGlow, cheekBlush, sparkleBoost, 0, offsetX, offsetY, useClip, 0);
    return;
  }

  // Zero-barrier exact hardware fast paths (100% bit-for-bit W3C/Photoshop identical!):
  // 1. Screen: exact for ALL backdrop alphas [0..1] (both opaque & transparent OBS!)
  if (blendMode == LayerBlendMode::Screen && blendScreen_) {
    setPipeline(false, blendScreen_.Get());
    DrawPartMesh(part, opacity, ledGlow, cheekBlush, sparkleBoost, 0, offsetX, offsetY, useClip, 0);
    return;
  }
  // 2. Multiply on opaque sceneRtv (ab == 1.0 everywhere): exact without CopySubresourceRegion!
  if (blendMode == LayerBlendMode::Multiply && !sceneIsTransparent && blendMultiply_) {
    setPipeline(false, blendMultiply_.Get());
    DrawPartMesh(part, opacity, ledGlow, cheekBlush, sparkleBoost, 0, offsetX, offsetY, useClip, 0);
    return;
  }

  const uint32_t bdW = std::max(activeAux.w, sDesc.Width);
  const uint32_t bdH = std::max(activeAux.h, sDesc.Height);
  if (!psBlend_ || !blendReplace_ || !sceneTex || sDesc.SampleDesc.Count != 1 ||
      !EnsureBackdropTarget(activeAux, bdW, bdH, sDesc.Format)) {
    setPipeline(false, blendPremul_.Get());
    DrawPartMesh(part, opacity, ledGlow, cheekBlush, sparkleBoost, 0, offsetX, offsetY, useClip, 0);
    return;
  }

  // Compute tight screen-space pixel bounding box of this part's deformed vertices (+4px safety pad)
  // so CopySubresourceRegion copies only the small region covered by this layer!
  const auto& dp = part.deformedPositions;
  if (dp.size() < 2) return;
  float minX = dp[0], maxX = dp[0];
  float minY = dp[1], maxY = dp[1];
  for (size_t i = 2; i + 1 < dp.size(); i += 2) {
    if (dp[i] < minX) minX = dp[i];
    if (dp[i] > maxX) maxX = dp[i];
    if (dp[i + 1] < minY) minY = dp[i + 1];
    if (dp[i + 1] > maxY) maxY = dp[i + 1];
  }
  const float modelAspect = curCanvasW_ / std::max(1.0f, curCanvasH_);
  const float viewAspect = curViewportW_ / std::max(1.0f, curViewportH_);
  const float scaleX = (viewAspect > modelAspect) ? (modelAspect / viewAspect) : 1.0f;
  const float scaleY = (viewAspect > modelAspect) ? 1.0f : (viewAspect / modelAspect);
  auto toPxX = [&](float cx) {
    const float nx = ((cx + offsetX) / curCanvasW_) * 2.0f - 1.0f;
    return ((nx * scaleX * curZoom_ + curPanX_) * 0.5f + 0.5f) * curViewportW_ + curViewportOffsetX_;
  };
  auto toPxY = [&](float cy) {
    const float ny = 1.0f - ((cy + offsetY) / curCanvasH_) * 2.0f;
    return (0.5f - (ny * scaleY * curZoom_ + curPanY_) * 0.5f) * curViewportH_ + curViewportOffsetY_;
  };
  const float fPx0 = std::min(toPxX(minX), toPxX(maxX)) - 4.0f;
  const float fPx1 = std::max(toPxX(minX), toPxX(maxX)) + 4.0f;
  const float fPy0 = std::min(toPxY(minY), toPxY(maxY)) - 4.0f;
  const float fPy1 = std::max(toPxY(minY), toPxY(maxY)) + 4.0f;
  const int iPx0 = std::clamp(static_cast<int>(std::floor(fPx0)), 0, static_cast<int>(sDesc.Width));
  const int iPx1 = std::clamp(static_cast<int>(std::ceil(fPx1)), 0, static_cast<int>(sDesc.Width));
  const int iPy0 = std::clamp(static_cast<int>(std::floor(fPy0)), 0, static_cast<int>(sDesc.Height));
  const int iPy1 = std::clamp(static_cast<int>(std::ceil(fPy1)), 0, static_cast<int>(sDesc.Height));
  if (iPx0 >= iPx1 || iPy0 >= iPy1) return;

  ID3D11ShaderResourceView* nullSrv = nullptr;
  context_->PSSetShaderResources(2, 1, &nullSrv);

  D3D11_BOX box = {};
  box.left = static_cast<UINT>(iPx0);
  box.top = static_cast<UINT>(iPy0);
  box.front = 0;
  box.right = static_cast<UINT>(iPx1);
  box.bottom = static_cast<UINT>(iPy1);
  box.back = 1;
  context_->CopySubresourceRegion(
      activeAux.backdropTex.Get(), 0, box.left, box.top, 0, sceneTex, 0, &box);

  setPipeline(true, blendReplace_.Get());
  ID3D11ShaderResourceView* bdSrv = activeAux.backdropSrv.Get();
  context_->PSSetShaderResources(2, 1, &bdSrv);

  DrawPartMesh(
      part, opacity, ledGlow, cheekBlush, sparkleBoost, 0,
      offsetX, offsetY, useClip, static_cast<int>(blendMode));

  context_->PSSetShaderResources(2, 1, &nullSrv);
}

void LangRigEngine::DrawPartMesh(
    LoadedPart& part,
    float opacity,
    float ledGlow,
    float cheekBlush,
    float sparkleBoost,
    int mode,
    float offsetX,
    float offsetY,
    bool useClip,
    int blendMode,
    ID3D11ShaderResourceView* srvOverride) {
  // VS constant buffer (cached across draws to eliminate redundant Map/Unmap stalls per frame)
  if (!vsCbValid_ ||
      lastVsCanvasW_ != curCanvasW_ || lastVsCanvasH_ != curCanvasH_ ||
      lastVsViewportW_ != curViewportW_ || lastVsViewportH_ != curViewportH_ ||
      lastVsPanX_ != curPanX_ || lastVsPanY_ != curPanY_ ||
      lastVsOffsetX_ != offsetX || lastVsOffsetY_ != offsetY ||
      lastVsZoom_ != curZoom_) {
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (SUCCEEDED(context_->Map(vsCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
      VSConstants cb = {};
      cb.canvasSize[0] = curCanvasW_;
      cb.canvasSize[1] = curCanvasH_;
      cb.viewportSize[0] = curViewportW_;
      cb.viewportSize[1] = curViewportH_;
      cb.pan[0] = curPanX_;
      cb.pan[1] = curPanY_;
      cb.offsetPx[0] = offsetX;
      cb.offsetPx[1] = offsetY;
      cb.zoom = curZoom_;
      std::memcpy(mapped.pData, &cb, sizeof(cb));
      context_->Unmap(vsCb_.Get(), 0);
      lastVsCanvasW_ = curCanvasW_;
      lastVsCanvasH_ = curCanvasH_;
      lastVsViewportW_ = curViewportW_;
      lastVsViewportH_ = curViewportH_;
      lastVsPanX_ = curPanX_;
      lastVsPanY_ = curPanY_;
      lastVsOffsetX_ = offsetX;
      lastVsOffsetY_ = offsetY;
      lastVsZoom_ = curZoom_;
      vsCbValid_ = true;
    }
  }

  // PS constant buffer (dirty-tracked: skips ~98% of redundant 320B Map/Unmap calls on multi-layer rigs!)
  const bool isFace = (mode == 0 && part.role == PartRole::FACE_BASE && skull_.active);
  const bool psDirty =
      !psCbValid_ || isFace || lastPsIsFace_ ||
      lastPsMode_ != mode ||
      lastPsBlendMode_ != blendMode ||
      lastPsOpacity_ != opacity ||
      lastPsLedGlow_ != ledGlow ||
      lastPsCheekBlush_ != cheekBlush ||
      lastPsSparkleBoost_ != sparkleBoost ||
      lastPsUseClip_ != useClip;

  if (psDirty) {
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (SUCCEEDED(context_->Map(psCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
      PSConstants cb = {};
      cb.opacity = opacity;
      cb.alphaCutoff = 0.32f;
      cb.ledGlow = ledGlow;
      cb.cheekBlush = cheekBlush;
      cb.sparkleBoost = sparkleBoost;
      cb.useClip = useClip ? 1.0f : 0.0f;
      cb.mode = mode;
      cb.blendMode = blendMode;

      if (isFace) {
        const auto& b = part.meta.bounds;
        const float unit = poseSpan_;
        cb.headAngles[0] = fAx_ * fHead9AxisParallaxScale_;
        cb.headAngles[1] = fAy_ * fHead9AxisParallaxScale_;
        cb.faceAxis[0] = b.w / unit;
        cb.faceAxis[1] = b.h / unit;
        cb.faceAxis[2] = skull_.eyeAngle;
        cb.faceAxis[3] = manifest_.kinematics.head.faceTurnPlaneShade ? 1.0f : 0.0f;
        cb.faceOrigin[0] = (b.x - (manifest_.eyeLCenterX + manifest_.eyeRCenterX) * 0.5f) / unit;
        cb.faceOrigin[1] = (b.y - (manifest_.eyeLCenterY + manifest_.eyeRCenterY) * 0.5f) / unit;

        if (hasNoseRest_ && manifest_.kinematics.head.noseProfileShadow) {
          SkullSurface localSkull = skull_;
          ScopedThreadSkull noseScope(&localSkull, PartRole::NOSE);
          float noseX = 0.0f, noseY = 0.0f;
          ApplyHeadTransform(
              noseRestX_, noseRestY_ + ComputeNoseSneerTipLiftY(fNoseSneer_),
              0.88f, 0.78f, 0.04f, true, noseX, noseY);
          float noseSpan = poseSpan_;
          if (body6Dof_.active) {
            const float sc = ProjectBody6DofPoint(body6Dof_, noseX, noseY, noseX, noseY, 1.0f);
            noseSpan *= sc;
          }
          const float angle = skull_.eyeAngle + std::atan2(fSinHeadRoll_, fCosHeadRoll_);
          cb.nose[0] = noseX;
          cb.nose[1] = noseY;
          cb.nose[2] = noseSpan;
          cb.nose[3] = 1.0f;
          cb.noseAxis[0] = std::cos(angle);
          cb.noseAxis[1] = std::sin(angle);
        }

        if (skull_.profile && skull_.profile->valid) {
          const auto& prof = *skull_.profile;
          for (int i = 0; i < 24; ++i) {
            float el = 0.0f, er = 0.0f;
            skull_.EdgesAt(prof.top + (prof.bot - prof.top) * static_cast<float>(i) / 23.0f, el, er);
            cb.faceEdge[i >> 1][(i & 1) * 2 + 0] = el;
            cb.faceEdge[i >> 1][(i & 1) * 2 + 1] = er;
          }
          cb.faceRows[0] = prof.top;
          cb.faceRows[1] = prof.bot;
          cb.faceRows[2] = 1.0f;
        } else {
          cb.faceRows[0] = 0.0f;
          cb.faceRows[1] = 1.0f;
          cb.faceRows[2] = 0.0f;
        }
      }

      std::memcpy(mapped.pData, &cb, sizeof(cb));
      context_->Unmap(psCb_.Get(), 0);
      lastPsOpacity_ = opacity;
      lastPsLedGlow_ = ledGlow;
      lastPsCheekBlush_ = cheekBlush;
      lastPsSparkleBoost_ = sparkleBoost;
      lastPsUseClip_ = useClip;
      lastPsMode_ = mode;
      lastPsBlendMode_ = blendMode;
      lastPsIsFace_ = isFace;
      psCbValid_ = true;
    }
  }

  if (mode == 1) {
    context_->DrawIndexed(part.wireIndexCount, part.startWireIndexLocation, static_cast<INT>(part.baseVertexLocation));
  } else {
    ID3D11ShaderResourceView* texSrv = srvOverride ? srvOverride : part.texture.srv.Get();
    if (!texSrv) return;
    if (texSrv != lastBoundSrv0_) {
      context_->PSSetShaderResources(0, 1, &texSrv);
      lastBoundSrv0_ = texSrv;
    }
    context_->DrawIndexed(part.indexCount, part.startIndexLocation, static_cast<INT>(part.baseVertexLocation));
  }
}

void LangRigEngine::UpdatePureV2GraphDeformation(const ParamValues& params, float dt, bool runPhysics) {
  if (!modelLoaded_ || parts_.empty() || !v2Graph_.IsLoaded()) {
    hasDeformedFrame_ = false;
    return;
  }

  std::vector<std::string> exprIds = activeExpressions_;
  if (exprIds.empty() && !activeExpression_.empty() && activeExpression_ != "default") {
    exprIds.push_back(activeExpression_);
  }
  v2Graph_.EvaluateFrame(
      dt, params, uiCustomParams_, exprIds, runPhysics && physicsCfg_.enabled, v2PartStates_, parts_.size());

  const bool hasSkel = skeleton_.HasSkeleton();
  const SkinBoneMatrix2D* boneWorld = hasSkel ? skeleton_.WorldMatrices() : nullptr;
  const SkinBoneMatrix2D* boneDelta = hasSkel ? skeleton_.DeltaMatrices() : nullptr;
  const size_t boneCount = hasSkel ? skeleton_.BoneCount() : 0;

  for (size_t idx = 0; idx < parts_.size(); ++idx) {
    auto& part = parts_[idx];
    const auto& st = v2PartStates_[idx];
    part.liveOpacity = st.visible ? st.opacity : 0.0f;
    part.liveLedGlow = 0.0f;
    part.liveCheekBlush = 0.0f;
    part.liveSparkleBoost = 0.0f;
    part.attrsChangedThisFrame = true;

    RigGraphRuntime::DeformVerticesFromState(st, part.basePositions, part.deformedPositions);

    if (hasSkel && part.hasLbsSkinning && !part.skinBoneIdx0.empty()) {
      const size_t vc = part.deformedPositions.size() / 2;
      for (size_t v = 0; v < vc; ++v) {
        const float dx = part.deformedPositions[v * 2] - part.basePositions[v * 2];
        const float dy = part.deformedPositions[v * 2 + 1] - part.basePositions[v * 2 + 1];
        float sx = 0.0f, sy = 0.0f;
        auto accum = [&](uint16_t bi, float lx, float ly, float w) {
          if (w > 1e-5f && bi < boneCount) {
            float wx = 0.0f, wy = 0.0f;
            boneWorld[bi].TransformPoint(lx, ly, wx, wy);
            sx += wx * w;
            sy += wy * w;
          }
        };
        accum(part.skinBoneIdx0[v], part.skinLocalX0[v], part.skinLocalY0[v], part.skinWeight0[v]);
        accum(part.skinBoneIdx1[v], part.skinLocalX1[v], part.skinLocalY1[v], part.skinWeight1[v]);
        accum(part.skinBoneIdx2[v], part.skinLocalX2[v], part.skinLocalY2[v], part.skinWeight2[v]);
        accum(part.skinBoneIdx3[v], part.skinLocalX3[v], part.skinLocalY3[v], part.skinWeight3[v]);
        part.deformedPositions[v * 2] = sx + dx;
        part.deformedPositions[v * 2 + 1] = sy + dy;
      }
    } else if (hasSkel && part.rigidBoneIndex >= 0 && static_cast<size_t>(part.rigidBoneIndex) < boneCount) {
      const auto& dm = boneDelta[part.rigidBoneIndex];
      const size_t vc = part.deformedPositions.size() / 2;
      for (size_t v = 0; v < vc; ++v) {
        float ox = 0.0f, oy = 0.0f;
        dm.TransformPoint(part.deformedPositions[v * 2], part.deformedPositions[v * 2 + 1], ox, oy);
        part.deformedPositions[v * 2] = ox;
        part.deformedPositions[v * 2 + 1] = oy;
      }
    }

    part.hasValidDeform = true;
    const size_t dstOff = static_cast<size_t>(part.baseVertexLocation) * 2;
    if (dstOff + part.deformedPositions.size() <= sharedStagingPos_.size()) {
      std::memcpy(
          sharedStagingPos_.data() + dstOff,
          part.deformedPositions.data(),
          part.deformedPositions.size() * sizeof(float));
    }
  }
  sharedVbDirty_ = true;

  drawOrder_.resize(parts_.size());
  for (size_t i = 0; i < parts_.size(); ++i) drawOrder_[i] = i;
  std::stable_sort(drawOrder_.begin(), drawOrder_.end(), [&](size_t a, size_t b) {
    return (parts_[a].meta.zIndex + v2PartStates_[a].zIndexOffset) <
           (parts_[b].meta.zIndex + v2PartStates_[b].zIndexOffset);
  });
  hasSortedDrawOrder_ = true;
  lastDeformedParams_ = params;
  hasDeformedFrame_ = true;
  lastFrameVisualChanged_ = true;
  totalStepFrames_++;
}

void LangRigEngine::UpdateFrameDeformation(
    const ParamValues& params, float timeSec, bool active9Axis, bool forceExact) {
  if (v2PureDataDriven_) {
    UpdatePureV2GraphDeformation(params, forceExact ? 0.0f : v2LastDt_, !forceExact);
    return;
  }
  if (!modelLoaded_ || parts_.empty()) {
    hasDeformedFrame_ = false;
    return;
  }
  struct ZeroOpGuard {
    bool& flag;
    bool prev;
    ZeroOpGuard(bool& f, bool next) : flag(f), prev(f) { flag = next; }
    ~ZeroOpGuard() { flag = prev; }
  } zeroOpGuard(forceDeformZeroOpacity_, forceExact || forceDeformZeroOpacity_);

  static const double kQpcToMs = []() {
    LARGE_INTEGER f = {};
    ::QueryPerformanceFrequency(&f);
    return 1000.0 / static_cast<double>(f.QuadPart > 0 ? f.QuadPart : 1);
  }();
  LARGE_INTEGER tPrep0 = {}, tPrep1 = {}, tDef1 = {}, tEnd = {};
  ::QueryPerformanceCounter(&tPrep0);

  // Tier 2A: Granular 13-domain dirty check with pixel-calibrated epsilons (<= 0.10px max step!).
  // Evaluated BEFORE PrepareFrameKinematics so zero-delta frames short-circuit in ~3 microseconds!
  constexpr uint32_t kDmBodyPose = 1u << 0;
  constexpr uint32_t kDmHead = 1u << 1;
  constexpr uint32_t kDmEyes = 1u << 2;
  constexpr uint32_t kDmMouth = 1u << 3;
  constexpr uint32_t kDmHair = 1u << 4;
  constexpr uint32_t kDmEars = 1u << 5;
  constexpr uint32_t kDmTail = 1u << 6;
  constexpr uint32_t kDmTime = 1u << 7;
  constexpr uint32_t kDmBust = 1u << 8;
  constexpr uint32_t kDmCloth = 1u << 9;
  constexpr uint32_t kDmArms = 1u << 10;
  constexpr uint32_t kDmBreath = 1u << 11;
  constexpr uint32_t kDmShoulderPitch = 1u << 12;
  constexpr uint32_t kDmLedGlow = 1u << 13;
  constexpr uint32_t kDmSkeleton = 1u << 14;
  constexpr uint32_t kDmAll = 0x7FFFu;

  const bool hasSkull3D = manifest_.faceTurn.has_value() && manifest_.kinematics.head.skull3D;
  const int partialTier = std::clamp(viewCfg_.partialDeformTier, 0, 2);
  const bool useDomainCache =
      (partialTier > 0) && !forceExact && !forceFullDeform_ &&
      hasLastDeformDomains_ && hasDeformedFrame_ && (active9Axis == lastDeformActive9Axis_);

  // Dual-tier phase-synchronized cadence (scales cleanly for Balanced vs Eco partial deform tiers):
  const float ambientIntervalSec = (partialTier == 2) ? 0.048f : 0.032f;   // 21 Hz eco / 30 Hz balanced
  const float fastPhysIntervalSec = (partialTier == 2) ? 0.022f : 0.0155f; // 45 Hz eco / 60 Hz balanced
  const float epsScale = (partialTier == 2) ? 1.55f : 1.0f;
  const bool ambientSlotDue = (lastAmbientSyncSec_ < 0.0f) || ((timeSec - lastAmbientSyncSec_) >= ambientIntervalSec);
  const bool fastPhysDue = (lastFastPhysicsSec_ < 0.0f) || ((timeSec - lastFastPhysicsSec_) >= fastPhysIntervalSec);
  bool consumedAmbientSlot = false;
  bool consumedFastPhysSlot = false;

  uint32_t dirtyDomains = kDmAll;
  if (useDomainCache) {
    dirtyDomains = 0u;
    auto maxDeltaList = [&](std::initializer_list<ParamId> ids) -> float {
      float mx = 0.0f;
      for (ParamId id : ids) {
        mx = std::max(mx, std::fabs(params[id] - lastDeformDomainParams_[id]));
      }
      return mx;
    };
    auto checkList = [&](std::initializer_list<ParamId> ids, float eps) -> bool {
      return maxDeltaList(ids) > (eps * epsScale);
    };

    const float bodyAngDelta = maxDeltaList({ParamId::ParamBodyAngleX, ParamId::ParamBodyAngleY, ParamId::ParamBodyAngleZ});
    const float bodyPosDelta = maxDeltaList({ParamId::ParamBodyPosX, ParamId::ParamBodyPosY, ParamId::ParamBodyPosZ});
    if ((fastPhysDue && (bodyAngDelta > 0.65f * epsScale || bodyPosDelta > 0.03f * epsScale)) ||
        (ambientSlotDue && (bodyAngDelta > 0.04f * epsScale || bodyPosDelta > 0.002f * epsScale))) {
      dirtyDomains |= kDmBodyPose;
      if (ambientSlotDue) consumedAmbientSlot = true;
      if (fastPhysDue) consumedFastPhysSlot = true;
    }

    const float breathDelta = std::fabs(params[ParamId::ParamBreath] - lastDeformDomainParams_[ParamId::ParamBreath]);
    if ((fastPhysDue && breathDelta > 0.045f * epsScale) || (ambientSlotDue && breathDelta > 0.008f * epsScale)) {
      dirtyDomains |= kDmBreath;
      if (ambientSlotDue) consumedAmbientSlot = true;
      if (fastPhysDue) consumedFastPhysSlot = true;
    }

    if (hasSkull3D) {
      const float shYDelta = std::fabs(params[ParamId::ParamAngleY] - lastShoulderAngleY_);
      const float shZDelta = std::fabs(params[ParamId::ParamAngleZ] - lastShoulderAngleZ_);
      if ((fastPhysDue && (shYDelta > 1.2f * epsScale || shZDelta > 0.8f * epsScale)) ||
          (ambientSlotDue && (shYDelta > 0.20f * epsScale || shZDelta > 0.12f * epsScale))) {
        dirtyDomains |= kDmShoulderPitch;
        if (ambientSlotDue) consumedAmbientSlot = true;
        if (fastPhysDue) consumedFastPhysSlot = true;
      }
    }

    const float bustDelta = maxDeltaList({ParamId::ParamBustX, ParamId::ParamBustY});
    if ((fastPhysDue && bustDelta > 0.018f * epsScale) || (ambientSlotDue && bustDelta > 0.003f * epsScale)) {
      dirtyDomains |= kDmBust;
      if (ambientSlotDue) consumedAmbientSlot = true;
      if (fastPhysDue) consumedFastPhysSlot = true;
    }

    const float clothDelta = maxDeltaList({ParamId::ParamSkirtSway, ParamId::ParamRibbonSway});
    if ((fastPhysDue && clothDelta > 0.018f * epsScale) || (ambientSlotDue && clothDelta > 0.003f * epsScale)) {
      dirtyDomains |= kDmCloth;
      if (ambientSlotDue) consumedAmbientSlot = true;
      if (fastPhysDue) consumedFastPhysSlot = true;
    }

    const float armsDelta = maxDeltaList({ParamId::ParamArmL, ParamId::ParamArmR});
    if ((fastPhysDue && armsDelta > 0.018f * epsScale) || (ambientSlotDue && armsDelta > 0.003f * epsScale)) {
      dirtyDomains |= kDmArms;
      if (ambientSlotDue) consumedAmbientSlot = true;
      if (fastPhysDue) consumedFastPhysSlot = true;
    }

    if (checkList({ParamId::ParamAngleX, ParamId::ParamAngleY, ParamId::ParamAngleZ}, 0.04f) ||
        std::fabs(params[ParamId::ParamCheek] - lastDeformDomainParams_[ParamId::ParamCheek]) > 0.004f * epsScale ||
        checkList({ParamId::ParamCheekPuff, ParamId::ParamNoseSneer}, 0.003f)) {
      dirtyDomains |= kDmHead;
    }

    const bool directEyeDirty = checkList({
        ParamId::ParamEyeLOpen, ParamId::ParamEyeROpen,
        ParamId::ParamEyeLSmile, ParamId::ParamEyeRSmile,
        ParamId::ParamEyeBallX, ParamId::ParamEyeBallY,
        ParamId::ParamEyeBallDiffX, ParamId::ParamEyeBallDiffY,
        ParamId::ParamEyeStarry,
        ParamId::ParamBrowLY, ParamId::ParamBrowRY,
        ParamId::ParamBrowLAngle, ParamId::ParamBrowRAngle,
        ParamId::ParamBrowLForm, ParamId::ParamBrowRForm}, 0.003f);
    const float eyePhysDelta = maxDeltaList({
        ParamId::ParamEyeJellyX, ParamId::ParamEyeJellyY, ParamId::ParamLashWiggle});
    if (directEyeDirty ||
        (fastPhysDue && eyePhysDelta > 0.012f * epsScale) ||
        (ambientSlotDue && eyePhysDelta > 0.003f * epsScale)) {
      dirtyDomains |= kDmEyes;
      if (!directEyeDirty && fastPhysDue) consumedFastPhysSlot = true;
      if (!directEyeDirty && ambientSlotDue) consumedAmbientSlot = true;
    }

    if (checkList({ParamId::ParamMouthOpenY, ParamId::ParamMouthForm,
                   ParamId::ParamMouthFunnel, ParamId::ParamMouthPucker,
                   ParamId::ParamMouthX, ParamId::ParamMouthTongueOut,
                   ParamId::ParamMouthPress, ParamId::ParamMouthShrug,
                   ParamId::ParamMouthUpperUp, ParamId::ParamMouthLowerDown,
                   ParamId::ParamCheekPuff, ParamId::ParamNoseSneer}, 0.003f)) {
      dirtyDomains |= kDmMouth;
    }

    const float hairDelta = maxDeltaList({
        ParamId::ParamHairFront, ParamId::ParamHairSide1, ParamId::ParamHairSide2,
        ParamId::ParamHairSideL1, ParamId::ParamHairSideL2,
        ParamId::ParamHairSideR1, ParamId::ParamHairSideR2,
        ParamId::ParamHairBack1, ParamId::ParamHairBack2,
        ParamId::ParamAhoge, ParamId::ParamCatEarBounce});
    if ((fastPhysDue && hairDelta > 0.015f * epsScale) || (ambientSlotDue && hairDelta > 0.003f * epsScale)) {
      dirtyDomains |= kDmHair;
      if (ambientSlotDue) consumedAmbientSlot = true;
      if (fastPhysDue) consumedFastPhysSlot = true;
    }

    const float earsDelta = std::max({
        maxDeltaList({ParamId::ParamEarL, ParamId::ParamEarR,
                      ParamId::ParamEarTwitchL, ParamId::ParamEarTwitchR,
                      ParamId::ParamCatEarBounce}),
        std::fabs(params[ParamId::ParamEyeLSmile] - lastEarSmileL_),
        std::fabs(params[ParamId::ParamEyeRSmile] - lastEarSmileR_),
    });
    if ((fastPhysDue && earsDelta > 0.015f * epsScale) || (ambientSlotDue && earsDelta > 0.004f * epsScale)) {
      dirtyDomains |= kDmEars;
      if (ambientSlotDue) consumedAmbientSlot = true;
      if (fastPhysDue) consumedFastPhysSlot = true;
    }

    const float ledGlowDelta =
        std::fabs(params[ParamId::ParamCatEarGlow] - lastDeformDomainParams_[ParamId::ParamCatEarGlow]);
    if ((fastPhysDue && ledGlowDelta > 0.12f * epsScale) || (ambientSlotDue && ledGlowDelta > 0.015f * epsScale)) {
      dirtyDomains |= kDmLedGlow;
      if (ambientSlotDue) consumedAmbientSlot = true;
      if (fastPhysDue) consumedFastPhysSlot = true;
    }

    const float tailDelta = maxDeltaList({
        ParamId::ParamTailSide, ParamId::ParamTailPos, ParamId::ParamTailHeight,
        ParamId::ParamTailWag, ParamId::ParamTailSway});
    if ((fastPhysDue && (tailDelta > 0.018f * epsScale || params[ParamId::ParamTailWag] > 0.02f)) ||
        (ambientSlotDue && tailDelta > 0.003f * epsScale)) {
      dirtyDomains |= kDmTail;
      if (ambientSlotDue) consumedAmbientSlot = true;
      if (fastPhysDue) consumedFastPhysSlot = true;
    }

    if (skeleton_.HasSkeleton() &&
        (skeletonChangedThisFrame_ || skeleton_.PoseVersion() != lastSkeletonPoseVersion_)) {
      dirtyDomains |= kDmSkeleton;
      lastSkeletonPoseVersion_ = skeleton_.PoseVersion();
      skeletonChangedThisFrame_ = false;
    }
    if (ambientSlotDue && std::fabs(timeSec - lastDeformTimeSec_) >= ambientIntervalSec) {
      dirtyDomains |= kDmTime;
      consumedAmbientSlot = true;
      if (std::fabs(lastDeformDomainParams_[ParamId::ParamTailSway]) > 0.002f ||
          lastDeformDomainParams_[ParamId::ParamTailWag] > 0.002f) {
        dirtyDomains |= kDmTail;
      }
      if (lastDeformDomainParams_[ParamId::ParamEyeStarry] > 0.01f) {
        dirtyDomains |= kDmEyes;
      }
    }
  }

  // Instant Zero-Deform Short-Circuit: when ZERO domains exceed sub-0.1px thresholds, skip
  // PrepareFrameKinematics, SkullSurface, Head9Axis, DeformPart, VB upload, Draw, and Present!
  if (useDomainCache && dirtyDomains == 0u) {
    if (!allPartsMarkedZeroDisp_) {
      for (auto& pt : parts_) {
        pt.frameDispPx = 0.0f;
        pt.attrsChangedThisFrame = false;
      }
      allPartsMarkedZeroDisp_ = true;
    }
    // Keep lastFrameDeformedParts_ / lastFrameDeformedVerts_ from the most recent active deform pass
    // so telemetry shows the real partial-deform cost rather than flickering to 0 on skipped ticks.
    lastFrameDirtyDomains_ = 0;
    lastFrameSkippedDeforms_ = static_cast<uint32_t>(parts_.size());
    lastFrameVisualChanged_ = lastRenderHadDirtyView_ || postFx_.IsActive(false);
    totalStepFrames_++;
    if (!lastFrameVisualChanged_) zeroSubmitSkipFrames_++;
    ::QueryPerformanceCounter(&tEnd);
    lastPrepKinMs_ = static_cast<float>((tEnd.QuadPart - tPrep0.QuadPart) * kQpcToMs);
    lastDeformLoopMs_ = 0.0f;
    lastPostDeformMs_ = 0.0f;
    return;
  }

  // Build domain-latched effectiveParams so clean domains stay bitwise-locked to their cached mesh
  // anchors (ZERO seam drift between head/hair/neck/torso and ZERO rigid-head-translate drift!)
  ParamValues effParams = useDomainCache ? lastDeformDomainParams_ : params;
  float effShoulderY = params[ParamId::ParamAngleY];
  float effShoulderZ = params[ParamId::ParamAngleZ];
  float effTimeSec = timeSec;

  if (!useDomainCache || dirtyDomains == kDmAll) {
    lastDeformDomainParams_ = params;
    lastShoulderAngleY_ = params[ParamId::ParamAngleY];
    lastShoulderAngleZ_ = params[ParamId::ParamAngleZ];
    lastEarSmileL_ = params[ParamId::ParamEyeLSmile];
    lastEarSmileR_ = params[ParamId::ParamEyeRSmile];
    lastDeformTimeSec_ = timeSec;
    lastAmbientSyncSec_ = timeSec;
    lastFastPhysicsSec_ = timeSec;
  } else {
    if (consumedAmbientSlot) {
      lastAmbientSyncSec_ = timeSec;
    }
    if (consumedFastPhysSlot) {
      lastFastPhysicsSec_ = timeSec;
    }
    auto latchList = [&](std::initializer_list<ParamId> ids) {
      for (ParamId id : ids) {
        effParams[id] = params[id];
        lastDeformDomainParams_[id] = params[id];
      }
    };
    if (dirtyDomains & kDmBodyPose) {
      latchList({ParamId::ParamBodyAngleX, ParamId::ParamBodyAngleY, ParamId::ParamBodyAngleZ,
                 ParamId::ParamBodyPosX, ParamId::ParamBodyPosY, ParamId::ParamBodyPosZ});
    }
    if (dirtyDomains & kDmBreath) {
      latchList({ParamId::ParamBreath});
    }
    if (dirtyDomains & kDmShoulderPitch) {
      lastShoulderAngleY_ = params[ParamId::ParamAngleY];
      lastShoulderAngleZ_ = params[ParamId::ParamAngleZ];
      effShoulderY = lastShoulderAngleY_;
      effShoulderZ = lastShoulderAngleZ_;
    } else {
      effShoulderY = lastShoulderAngleY_;
      effShoulderZ = lastShoulderAngleZ_;
    }
    if (dirtyDomains & kDmBust) {
      latchList({ParamId::ParamBustX, ParamId::ParamBustY});
    }
    if (dirtyDomains & kDmCloth) {
      latchList({ParamId::ParamSkirtSway, ParamId::ParamRibbonSway});
    }
    if (dirtyDomains & kDmArms) {
      latchList({ParamId::ParamArmL, ParamId::ParamArmR});
    }
    if (dirtyDomains & kDmHead) {
      latchList({ParamId::ParamAngleX, ParamId::ParamAngleY, ParamId::ParamAngleZ,
                 ParamId::ParamCheek, ParamId::ParamCheekPuff, ParamId::ParamNoseSneer});
    }
    if (dirtyDomains & kDmEyes) {
      latchList({ParamId::ParamEyeLOpen, ParamId::ParamEyeROpen, ParamId::ParamEyeLSmile, ParamId::ParamEyeRSmile,
                 ParamId::ParamEyeBallX, ParamId::ParamEyeBallY, ParamId::ParamEyeBallDiffX, ParamId::ParamEyeBallDiffY,
                 ParamId::ParamEyeJellyX, ParamId::ParamEyeJellyY, ParamId::ParamEyeStarry, ParamId::ParamLashWiggle,
                 ParamId::ParamBrowLY, ParamId::ParamBrowRY, ParamId::ParamBrowLAngle, ParamId::ParamBrowRAngle,
                 ParamId::ParamBrowLForm, ParamId::ParamBrowRForm});
    }
    if (dirtyDomains & kDmMouth) {
      latchList({ParamId::ParamMouthOpenY, ParamId::ParamMouthForm, ParamId::ParamMouthFunnel, ParamId::ParamMouthPucker,
                 ParamId::ParamMouthX, ParamId::ParamMouthTongueOut, ParamId::ParamMouthPress, ParamId::ParamMouthShrug,
                 ParamId::ParamMouthUpperUp, ParamId::ParamMouthLowerDown, ParamId::ParamCheekPuff, ParamId::ParamNoseSneer});
    }
    if (dirtyDomains & kDmHair) {
      latchList({ParamId::ParamHairFront, ParamId::ParamHairSide1, ParamId::ParamHairSide2,
                 ParamId::ParamHairSideL1, ParamId::ParamHairSideL2, ParamId::ParamHairSideR1, ParamId::ParamHairSideR2,
                 ParamId::ParamHairBack1, ParamId::ParamHairBack2, ParamId::ParamAhoge, ParamId::ParamCatEarBounce});
    }
    if (dirtyDomains & kDmEars) {
      latchList({ParamId::ParamEarL, ParamId::ParamEarR, ParamId::ParamCatEarBounce,
                 ParamId::ParamEarTwitchL, ParamId::ParamEarTwitchR});
      lastEarSmileL_ = effParams[ParamId::ParamEyeLSmile];
      lastEarSmileR_ = effParams[ParamId::ParamEyeRSmile];
    }
    if (dirtyDomains & kDmLedGlow) {
      latchList({ParamId::ParamCatEarGlow});
    }
    if (dirtyDomains & kDmTail) {
      latchList({ParamId::ParamTailSide, ParamId::ParamTailPos, ParamId::ParamTailHeight,
                 ParamId::ParamTailWag, ParamId::ParamTailSway});
    }
    if (dirtyDomains & kDmTime) {
      lastDeformTimeSec_ = timeSec;
      effTimeSec = timeSec;
    } else {
      effTimeSec = lastDeformTimeSec_;
    }
  }

  PrepareFrameKinematics(effParams, effTimeSec, active9Axis, effShoulderY, effShoulderZ);
  allPartsMarkedZeroDisp_ = false;
  ::QueryPerformanceCounter(&tPrep1);

  auto shouldDeformPart = [&](size_t idx) -> bool {
    const auto& part = parts_[idx];
    if (part.bakedStackIndex >= 0 && static_cast<size_t>(part.bakedStackIndex) < bakedStacks_.size()) {
      const auto& st = bakedStacks_[static_cast<size_t>(part.bakedStackIndex)];
      if (st.active) {
        return idx == st.basePartIndex && st.hasVisibleMember;
      }
    }
    return part.meta.visible;
  };

  auto samplePartKeyVerts = [](const LoadedPart& part, std::array<float, 10>& out) {
    const auto& dp = part.deformedPositions;
    const size_t n = dp.size() / 2;
    if (n == 0) {
      out.fill(0.0f);
      return;
    }
    const size_t idxs[5] = {0, n / 4, n / 2, (n * 3) / 4, n - 1};
    for (int k = 0; k < 5; ++k) {
      const size_t vi = std::min(n - 1, idxs[k]) * 2;
      out[static_cast<size_t>(k) * 2 + 0] = dp[vi];
      out[static_cast<size_t>(k) * 2 + 1] = dp[vi + 1];
    }
  };

  const bool canRigidTranslateHead =
      useDomainCache && hasLastHeadPivot_ &&
      !body6Dof_.active && !lastFrameBody6DofActive_ &&
      std::fabs(fTotalHeadRoll_ - lastHeadRoll_) < 1e-6f;
  const float headDeltaX = fLiveHeadPivotX_ - lastHeadPivotX_;
  const float headDeltaY = fLiveHeadPivotY_ - lastHeadPivotY_;
  const bool hasFaceNeckJoinTurn =
      manifest_.faceTurn.has_value() && manifest_.faceTurn->hasNeckJoin && poseSpan_ > 0.0f &&
      (std::fabs(fAx_) + std::fabs(fAy_) + std::fabs(fAzRad_)) > 1e-6f;

  auto isPureRigidBreathHeadRole = [&](const LoadedPart& part) -> bool {
    if (part.gripTargetIndex >= 0 || part.bustMode != BustMode::NONE) return false;
    switch (part.role) {
      case PartRole::FACE_BASE:
        return !hasFaceNeckJoinTurn;
      case PartRole::FACE_EXTRA:
      case PartRole::BLUSH:
      case PartRole::NOSE:
      case PartRole::GLASSES:
      case PartRole::EYE_SCLERA:
      case PartRole::EYE_IRIS:
      case PartRole::EYE_PUPIL:
      case PartRole::EYE_HIGHLIGHT_MAIN:
      case PartRole::EYE_HIGHLIGHT_SUB:
      case PartRole::EYE_STARRY:
      case PartRole::EYE_LASHES_UPPER:
      case PartRole::EYE_LASHES_LOWER:
      case PartRole::EYE_CREASE:
      case PartRole::EYE_CLOSED:
      case PartRole::EYE_GENERIC:
      case PartRole::BROW:
      case PartRole::MOUTH_CLOSED:
      case PartRole::MOUTH_POUT:
      case PartRole::MOUTH_CAVITY:
      case PartRole::MOUTH_TEETH:
      case PartRole::MOUTH_TONGUE:
      case PartRole::MOUTH_TONGUE_OUT:
      case PartRole::MOUTH_GENERIC:
      case PartRole::HAIR_SIDE:
      case PartRole::HAIR_BANGS:
      case PartRole::CAT_EAR:
      case PartRole::HEAD_FIN:
      case PartRole::AHOGE:
      case PartRole::EAR:
      case PartRole::PROP_HEAD:
        return true;
      default:
        return false;
    }
  };

  deformRunMask_.assign(parts_.size(), 0);
  uint32_t deformedCount = 0;
  size_t deformedVerts = 0;
  uint32_t skippedDeforms = 0;
  bool anyRigidTranslated = false;
  for (size_t idx = 0; idx < parts_.size(); ++idx) {
    if (!shouldDeformPart(idx)) continue;
    auto& part = parts_[idx];
    const uint32_t hitDomains = part.motionDomainMask & dirtyDomains;
    const bool needRun = !useDomainCache || !part.hasValidDeform || (hitDomains != 0);
    if (needRun && canRigidTranslateHead && part.hasValidDeform && hitDomains == kDmBreath &&
        isPureRigidBreathHeadRole(part)) {
      // Exact 2D rigid head translation fast path: skips SkullSurface + 40-part Head9Axis FFD
      // when ONLY ParamBreath translates (fLiveHeadPivotX_, fLiveHeadPivotY_)!
      if (headDeltaX != 0.0f || headDeltaY != 0.0f) {
        auto& dp = part.deformedPositions;
        const size_t nVerts = dp.size() >> 1;
        float* spBase = sharedStagingPos_.data() + static_cast<size_t>(part.baseVertexLocation) * 2;
        for (size_t vi = 0; vi < nVerts; ++vi) {
          const float nx = dp[vi * 2] + headDeltaX;
          const float ny = dp[vi * 2 + 1] + headDeltaY;
          dp[vi * 2] = nx;
          dp[vi * 2 + 1] = ny;
          spBase[vi * 2] = nx;
          spBase[vi * 2 + 1] = ny;
        }
        for (size_t k = 0; k < 5; ++k) {
          part.prevSampleVerts[k * 2] += headDeltaX;
          part.prevSampleVerts[k * 2 + 1] += headDeltaY;
        }
        part.frameDispPx = std::hypot(headDeltaX, headDeltaY);
        anyRigidTranslated = true;
      } else {
        part.frameDispPx = 0.0f;
      }
      part.attrsChangedThisFrame =
          (part.meta.visible != part.prevFrameVisible) ||
          (std::fabs(part.liveOpacity - part.prevFrameOpacity) > 0.002f) ||
          (part.meta.blendMode != part.prevFrameBlendMode) ||
          (std::fabs(part.liveLedGlow - part.prevFrameLedGlow) > 0.002f) ||
          (std::fabs(part.liveCheekBlush - part.prevFrameCheekBlush) > 0.002f) ||
          (std::fabs(part.liveSparkleBoost - part.prevFrameSparkleBoost) > 0.002f);
      part.prevFrameVisible = part.meta.visible;
      part.prevFrameOpacity = part.liveOpacity;
      part.prevFrameBlendMode = part.meta.blendMode;
      part.prevFrameLedGlow = part.liveLedGlow;
      part.prevFrameCheekBlush = part.liveCheekBlush;
      part.prevFrameSparkleBoost = part.liveSparkleBoost;
      skippedDeforms++;
    } else if (needRun && useDomainCache && part.hasValidDeform &&
               part.role == PartRole::BODY_INNER && hitDomains == kDmHead &&
               part.head9AxisGroupIndex < 0 && part.head9AxisPartGrid == nullptr &&
               !body6Dof_.active && !lastFrameBody6DofActive_) {
      // Partial-mesh neck-only fast path for BODY_INNER (skips ~88% of 2,117 torso/leg verts on head-only moves!)
      deformRunMask_[idx] = 2;
      deformedCount++;
      deformedVerts += (part.basePositions.size() >> 4);  // ~1/8th neck subset estimate for worker threshold
    } else if (needRun) {
      deformRunMask_[idx] = 1;
      deformedCount++;
      deformedVerts += part.basePositions.size() >> 1;
    } else {
      skippedDeforms++;
      part.frameDispPx = 0.0f;
      part.attrsChangedThisFrame =
          (part.meta.visible != part.prevFrameVisible) ||
          (std::fabs(part.liveOpacity - part.prevFrameOpacity) > 0.002f) ||
          (part.meta.blendMode != part.prevFrameBlendMode) ||
          (std::fabs(part.liveLedGlow - part.prevFrameLedGlow) > 0.002f) ||
          (std::fabs(part.liveCheekBlush - part.prevFrameCheekBlush) > 0.002f) ||
          (std::fabs(part.liveSparkleBoost - part.prevFrameSparkleBoost) > 0.002f);
      part.prevFrameVisible = part.meta.visible;
      part.prevFrameOpacity = part.liveOpacity;
      part.prevFrameBlendMode = part.meta.blendMode;
      part.prevFrameLedGlow = part.liveLedGlow;
      part.prevFrameCheekBlush = part.liveCheekBlush;
      part.prevFrameSparkleBoost = part.liveSparkleBoost;
    }
  }

  if (deformedCount > 0) {
    // Respect user deformThreads cap: 1 = strictly single-threaded (game-safe, zero worker wakeups).
    // For auto (0) or multi-thread (>=2), only wake workers on heavy multi-hundred-layer rigs (>=40k verts & >=96 parts).
    const bool allowParallelDeform = (viewCfg_.deformThreads != 1);
    if (allowParallelDeform && deformedVerts >= 40000 && deformedCount >= 96) {
      EnsureDeformWorkers();
      if (!deformWorkers_.empty()) {
      deformJobParams_ = &effParams;
      deformNextPart_.store(0, std::memory_order_relaxed);
      deformRemainingWorkers_.store(deformWorkers_.size(), std::memory_order_release);
      {
        std::lock_guard<std::mutex> lock(deformMu_);
        deformJobGen_++;
      }
      deformCv_.notify_all();

      // Main thread participates alongside worker threads via lock-free chunk stealing
      {
        SkullSurface localSkull = skull_;
        ScopedThreadSkull skullScope(&localSkull, PartRole::FACE_BASE);
        const size_t nParts = parts_.size();
        constexpr size_t kChunk = 8;
        while (true) {
          const size_t start = deformNextPart_.fetch_add(kChunk, std::memory_order_relaxed);
          if (start >= nParts) break;
          const size_t end = std::min(nParts, start + kChunk);
          for (size_t idx = start; idx < end; ++idx) {
            if (!deformRunMask_[idx]) continue;
            DeformPart(parts_[idx], effParams, deformRunMask_[idx] == 2);
          }
        }
      }

      while (deformRemainingWorkers_.load(std::memory_order_acquire) > 0) {
        _mm_pause();
      }
      } else {
        SkullSurface localSkull = skull_;
        ScopedThreadSkull skullScope(&localSkull, PartRole::FACE_BASE);
        for (size_t idx = 0; idx < parts_.size(); ++idx) {
          if (!deformRunMask_[idx]) continue;
          DeformPart(parts_[idx], effParams, deformRunMask_[idx] == 2);
        }
      }
    } else {
      SkullSurface localSkull = skull_;
      ScopedThreadSkull skullScope(&localSkull, PartRole::FACE_BASE);
      for (size_t idx = 0; idx < parts_.size(); ++idx) {
        if (!deformRunMask_[idx]) continue;
        DeformPart(parts_[idx], effParams, deformRunMask_[idx] == 2);
      }
    }

    ApplyGripBindings();
    sharedVbDirty_ = true;

    // Measure exact 5-point vertex displacement for Tier 2B quasi-static band detection
    for (size_t idx = 0; idx < parts_.size(); ++idx) {
      if (!deformRunMask_[idx]) continue;
      auto& part = parts_[idx];
      std::array<float, 10> curSample{};
      samplePartKeyVerts(part, curSample);
      if (part.hasValidDeform) {
        float maxD2 = 0.0f;
        for (size_t k = 0; k < 5; ++k) {
          const float dx = curSample[k * 2] - part.prevSampleVerts[k * 2];
          const float dy = curSample[k * 2 + 1] - part.prevSampleVerts[k * 2 + 1];
          maxD2 = std::max(maxD2, dx * dx + dy * dy);
        }
        part.frameDispPx = std::sqrt(maxD2);
      } else {
        part.frameDispPx = 999.0f;
      }
      part.prevSampleVerts = curSample;
      part.attrsChangedThisFrame =
          (!part.hasValidDeform) ||
          (part.meta.visible != part.prevFrameVisible) ||
          (std::fabs(part.liveOpacity - part.prevFrameOpacity) > 0.002f) ||
          (part.meta.blendMode != part.prevFrameBlendMode) ||
          (std::fabs(part.liveLedGlow - part.prevFrameLedGlow) > 0.002f) ||
          (std::fabs(part.liveCheekBlush - part.prevFrameCheekBlush) > 0.002f) ||
          (std::fabs(part.liveSparkleBoost - part.prevFrameSparkleBoost) > 0.002f);
      part.prevFrameVisible = part.meta.visible;
      part.prevFrameOpacity = part.liveOpacity;
      part.prevFrameBlendMode = part.meta.blendMode;
      part.prevFrameLedGlow = part.liveLedGlow;
      part.prevFrameCheekBlush = part.liveCheekBlush;
      part.prevFrameSparkleBoost = part.liveSparkleBoost;
      part.hasValidDeform = true;
    }
  }

  lastFrameDeformedParts_ = deformedCount;
  lastFrameDeformedVerts_ = deformedVerts;
  lastFrameDirtyDomains_ = dirtyDomains;
  ::QueryPerformanceCounter(&tDef1);

  if (anyRigidTranslated) {
    sharedVbDirty_ = true;
  }
  if (!useDomainCache || !hasLastHeadPivot_ || (dirtyDomains & (kDmBodyPose | kDmBreath | kDmHead)) != 0) {
    lastHeadPivotX_ = fLiveHeadPivotX_;
    lastHeadPivotY_ = fLiveHeadPivotY_;
    lastHeadRoll_ = fTotalHeadRoll_;
    hasLastHeadPivot_ = true;
    lastFrameBody6DofActive_ = body6Dof_.active;
  }

  lastDeformActive9Axis_ = active9Axis;
  hasLastDeformDomains_ = true;
  forceFullDeform_ = false;
  lastFrameSkippedDeforms_ = skippedDeforms;

  // Dynamic draw order sort when zShiftByAngleX is present (cached when angleXDeg is unchanged!)
  const float angleXDeg = effParams[ParamId::ParamAngleX];
  if (!hasSortedDrawOrder_ || drawOrder_.size() != parts_.size() ||
      (hasDynamicZShift_ && std::fabs(angleXDeg - lastSortedAngleX_) > 1e-4f)) {
    drawOrder_.resize(parts_.size());
    for (size_t i = 0; i < parts_.size(); ++i) drawOrder_[i] = i;
    if (hasDynamicZShift_) {
      std::stable_sort(drawOrder_.begin(), drawOrder_.end(), [&](size_t a, size_t b) {
        const float za = ComputeEffectivePartZIndex(parts_[a].meta.zIndex, parts_[a].meta.zShiftByAngleX, angleXDeg, true);
        const float zb = ComputeEffectivePartZIndex(parts_[b].meta.zIndex, parts_[b].meta.zShiftByAngleX, angleXDeg, true);
        return za < zb;
      });
    }
    activeBangs_ = allBangsIndices_;
    if (hasDynamicZShift_) {
      std::stable_sort(activeBangs_.begin(), activeBangs_.end(), [&](size_t a, size_t b) {
        const float za = ComputeEffectivePartZIndex(parts_[a].meta.zIndex, parts_[a].meta.zShiftByAngleX, angleXDeg, true);
        const float zb = ComputeEffectivePartZIndex(parts_[b].meta.zIndex, parts_[b].meta.zShiftByAngleX, angleXDeg, true);
        return za < zb;
      });
    }
    lastSortedAngleX_ = angleXDeg;
    hasSortedDrawOrder_ = true;
  }

  lastDeformedParams_ = effParams;
  hasDeformedFrame_ = true;

  bool anyAttrChanged = false;
  for (const auto& pt : parts_) {
    if (pt.attrsChangedThisFrame) {
      anyAttrChanged = true;
      break;
    }
  }
  lastFrameVisualChanged_ =
      (deformedCount > 0) || anyRigidTranslated || anyAttrChanged || lastRenderHadDirtyView_ || postFx_.IsActive(false);
  totalStepFrames_++;
  if (!lastFrameVisualChanged_) zeroSubmitSkipFrames_++;
  ::QueryPerformanceCounter(&tEnd);
  lastPrepKinMs_ = static_cast<float>((tPrep1.QuadPart - tPrep0.QuadPart) * kQpcToMs);
  lastDeformLoopMs_ = static_cast<float>((tDef1.QuadPart - tPrep1.QuadPart) * kQpcToMs);
  lastPostDeformMs_ = static_cast<float>((tEnd.QuadPart - tDef1.QuadPart) * kQpcToMs);
}

void LangRigEngine::RenderDeformed(
    const ViewConfig& view,
    ID3D11RenderTargetView* targetRtv,
    uint32_t width,
    uint32_t height,
    bool cacheAuxTargets,
    bool isObsPass) {
  if (moc3Active_) {
    RenderMoc3Deformed(view, targetRtv, width, height, cacheAuxTargets, isObsPass);
    return;
  }
  if (!device_ || !context_ || !targetRtv || width == 0 || height == 0) return;

  AuxRenderTargets transientAux;
  AuxRenderTargets* activeAuxPtr = nullptr;
  ID3D11DepthStencilView* prevDsv = dsv_;
  ID3D11RenderTargetView* prevClipRtv = clipRtv_;
  ID3D11ShaderResourceView* prevClipSrv = clipSrv_;

  if (cacheAuxTargets) {
    if (!EnsureRenderTargets(width, height)) return;
    activeAuxPtr = &auxTargets_[activeAuxSlot_];
  } else {
    bool foundCached = false;
    for (auto& slot : auxTargets_) {
      if (slot.w == width && slot.h == height) {
        dsv_ = slot.dsv.Get();
        clipRtv_ = slot.clipRtv.Get();
        clipSrv_ = slot.clipSrv.Get();
        activeAuxPtr = &slot;
        foundCached = true;
        break;
      }
    }
    if (!foundCached) {
      if (!CreateAuxRenderTargets(width, height, transientAux)) return;
      dsv_ = nullptr;
      clipRtv_ = nullptr;
      clipSrv_ = nullptr;
      activeAuxPtr = &transientAux;
    }
  }

  struct TransientAuxGuard {
    LangRigEngine* eng = nullptr;
    ID3D11DepthStencilView* prevDsv = nullptr;
    ID3D11RenderTargetView* prevClipRtv = nullptr;
    ID3D11ShaderResourceView* prevClipSrv = nullptr;
    bool active = false;
    ~TransientAuxGuard() {
      if (!active || !eng) return;
      if (eng->context_) {
        ID3D11RenderTargetView* nullRtv = nullptr;
        eng->context_->OMSetRenderTargets(1, &nullRtv, nullptr);
        ID3D11ShaderResourceView* nullSrvs[3] = {nullptr, nullptr, nullptr};
        eng->context_->PSSetShaderResources(0, 3, nullSrvs);
      }
      eng->dsv_ = prevDsv;
      eng->clipRtv_ = prevClipRtv;
      eng->clipSrv_ = prevClipSrv;
    }
  } auxGuard{this, prevDsv, prevClipRtv, prevClipSrv, !cacheAuxTargets};

  const float clearColor[4] = {
      view.transparentBg ? 0.0f : view.bgR,
      view.transparentBg ? 0.0f : view.bgG,
      view.transparentBg ? 0.0f : view.bgB,
      view.transparentBg ? 0.0f : 1.0f,
  };

  if (!modelLoaded_ || parts_.empty() || !hasDeformedFrame_ || !sharedPosBuffer_ || !sharedUvBuffer_ || !sharedIndexBuffer_) {
    context_->OMSetRenderTargets(1, &targetRtv, nullptr);
    context_->ClearRenderTargetView(targetRtv, clearColor);
    return;
  }

  // Re-bake any co-moving stack whose visibility/opacity/blendMode was live-edited
  const bool anyRebaked = anyBakedStackDirty_;
  EnsureBakedStacksUpToDate();
  if (anyRebaked) {
    InvalidateAllStaticBands(false);
  }

  // Zero-overhead Post-FX capture
  PostFxPipeline::ActivePass fxPass;
  postFx_.BeginSceneCapture(width, height, cacheAuxTargets, isObsPass, fxPass);
  ID3D11RenderTargetView* sceneRtv = fxPass.active ? fxPass.sceneRtv : targetRtv;

  // Determine upfront if this frame needs a depth-stencil buffer at all (lazy DSV saves 31.6 MB at 4K!)
  bool hasVisibleBangs = false;
  bool useExactBangsShadow = false;
  int overBangsTriggerIdx = -1;
  for (size_t bi : activeBangs_) {
    const auto& bp = parts_[bi];
    if (!bp.meta.visible || bp.liveOpacity <= kMainPassMinOpacity) continue;
    overBangsTriggerIdx = static_cast<int>(bi);
    if (bp.liveOpacity > kBangsEffectMinOpacity) {
      hasVisibleBangs = true;
      if (bp.meta.id == "hair_bangs") useExactBangsShadow = true;
    }
  }
  if (!hasVisibleBangs) overBangsTriggerIdx = -1;

  bool frameNeedsStencil = hasVisibleBangs && (faceBaseIndex_ >= 0 || overBangsTriggerIdx >= 0);
  if (!frameNeedsStencil && !skull_.active) {
    for (size_t idx : drawOrder_) {
      const auto& p = parts_[idx];
      if (!p.meta.visible || p.liveOpacity <= kMainPassMinOpacity) continue;
      if (p.bakedStackIndex >= 0 && bakedStacks_[static_cast<size_t>(p.bakedStackIndex)].active) continue;
      if (p.clipByIndex >= 0 && p.role != PartRole::MOUTH_TONGUE_OUT) {
        frameNeedsStencil = true;
        break;
      }
    }
  }
  ID3D11DepthStencilView* activeSceneDsv = nullptr;
  if (frameNeedsStencil && EnsureAuxDsv(*activeAuxPtr)) {
    dsv_ = activeAuxPtr->dsv.Get();
    activeSceneDsv = dsv_;
  }

  const bool useCheckerBg = view.checkerboardBg && !isObsPass;
  if (fxPass.active) {
    static const float kTransparentClear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (useCheckerBg) {
      DrawCheckerboardBackdrop(targetRtv, width, height, view.checkerboardDark);
    } else if (!view.transparentBg) {
      // Transparent PostFX uses blendReplace_ in EndAndComposite (overwrites 100% of targetRtv),
      // so clearing targetRtv here is redundant and wastes a full-frame VRAM write!
      context_->ClearRenderTargetView(targetRtv, clearColor);
    }
    context_->OMSetRenderTargets(1, &sceneRtv, activeSceneDsv);
    context_->ClearRenderTargetView(sceneRtv, kTransparentClear);
  } else {
    if (useCheckerBg) {
      DrawCheckerboardBackdrop(sceneRtv, width, height, view.checkerboardDark);
      context_->OMSetRenderTargets(1, &sceneRtv, activeSceneDsv);
    } else {
      context_->OMSetRenderTargets(1, &sceneRtv, activeSceneDsv);
      context_->ClearRenderTargetView(sceneRtv, clearColor);
    }
  }
  if (activeSceneDsv) {
    context_->ClearDepthStencilView(activeSceneDsv, D3D11_CLEAR_STENCIL, 1.0f, 0);
  }

  curCanvasW_ = manifest_.canvasWidth;
  curCanvasH_ = manifest_.canvasHeight;
  curViewportW_ = static_cast<float>(width);
  curViewportH_ = static_cast<float>(height);
  curViewportOffsetX_ = 0.0f;
  curViewportOffsetY_ = 0.0f;
  curZoom_ = view.zoom;
  curPanX_ = view.panX;
  curPanY_ = view.panY;
  vsCbValid_ = false;
  psCbValid_ = false;
  lastBoundSrv0_ = nullptr;

  // Single unified stream-0 dynamic pos VB upload once per deformed frame (109 KB instead of 218 KB!)
  if (sharedVbDirty_ && !sharedStagingPos_.empty()) {
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (SUCCEEDED(context_->Map(sharedPosBuffer_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
      std::memcpy(mapped.pData, sharedStagingPos_.data(),
                  sharedStagingPos_.size() * sizeof(float));
      context_->Unmap(sharedPosBuffer_.Get(), 0);
      sharedVbDirty_ = false;
    }
  }

  D3D11_VIEWPORT vp = {0.0f, 0.0f, curViewportW_, curViewportH_, 0.0f, 1.0f};
  context_->RSSetViewports(1, &vp);
  context_->RSSetState(rastState_.Get());
  context_->IASetInputLayout(inputLayout_.Get());
  ID3D11Buffer* vbPtrs[2] = {sharedPosBuffer_.Get(), sharedUvBuffer_.Get()};
  UINT vbStrides[2] = {sizeof(float) * 2, sizeof(float) * 2};
  UINT vbOffsets[2] = {0, 0};
  context_->IASetVertexBuffers(0, 2, vbPtrs, vbStrides, vbOffsets);
  context_->IASetIndexBuffer(sharedIndexBuffer_.Get(), DXGI_FORMAT_R32_UINT, 0);
  context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  context_->VSSetShader(vs_.Get(), nullptr, 0);
  context_->PSSetShader(ps_.Get(), nullptr, 0);
  ID3D11Buffer* vsCbPtr = vsCb_.Get();
  ID3D11Buffer* psCbPtr = psCb_.Get();
  context_->VSSetConstantBuffers(0, 1, &vsCbPtr);
  context_->PSSetConstantBuffers(1, 1, &psCbPtr);
  ID3D11SamplerState* sampPtr = samplerLinear_.Get();
  context_->PSSetSamplers(0, 1, &sampPtr);

  const float bf[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  context_->OMSetBlendState(blendPremul_.Get(), bf, 0xFFFFFFFF);
  context_->OMSetDepthStencilState(dsDisabled_.Get(), 0);

  // Fallback tongue plan
  bool hasVisibleInnerTongue = false;
  for (size_t ti : mouthTongueIndices_) {
    if (parts_[ti].meta.visible && parts_[ti].meta.opacity > kMainPassMinOpacity) {
      hasVisibleInnerTongue = true;
      break;
    }
  }
  int lastDrawnCavityIdx = -1;
  for (size_t ci : mouthCavityIndices_) {
    if (parts_[ci].meta.visible && parts_[ci].liveOpacity > kMainPassMinOpacity) {
      lastDrawnCavityIdx = static_cast<int>(ci);
    }
  }
  const bool useFallbackOverLipPass =
      !fHasVisibleDedicatedTongueOut_ && hasVisibleInnerTongue && fMouthTongueOut_ > 0.08f && lastDrawnCavityIdx >= 0;

  const float axNorm = lastDeformedParams_[ParamId::ParamAngleX] / 30.0f;
  const bool sceneIsTransparent = view.transparentBg || fxPass.active;

  // Shared draw-range executor used by BOTH live scene drawing AND Tier 2B static band capture!
  auto drawOrderRange = [&](size_t rStart,
                            size_t rEnd,
                            ID3D11RenderTargetView* dstRtv,
                            ID3D11DepthStencilView* dstDsv,
                            bool dstIsTransparent) {
    ComPtr<ID3D11Texture2D> dstTexCached;
    D3D11_TEXTURE2D_DESC dstTexDesc = {};
    bool dstTexQueried = false;
    auto ensureDstTex = [&]() -> ID3D11Texture2D* {
      if (!dstTexQueried) {
        dstTexQueried = true;
        ComPtr<ID3D11Resource> res;
        dstRtv->GetResource(&res);
        if (res && SUCCEEDED(res.As(&dstTexCached)) && dstTexCached) {
          dstTexCached->GetDesc(&dstTexDesc);
        }
      }
      return dstTexCached.Get();
    };

    bool usingBlendPs = false;
    ID3D11BlendState* curBlend = blendPremul_.Get();
    int cachedClipMaskPartIdx = -1;
    bool clipMaskSrvBound = false;
    int cachedStencilMaskPartIdx = -1;

    auto ensureNormalPipeline = [&]() {
      if (usingBlendPs) {
        context_->PSSetShader(ps_.Get(), nullptr, 0);
        usingBlendPs = false;
      }
      if (curBlend != blendPremul_.Get()) {
        context_->OMSetBlendState(blendPremul_.Get(), bf, 0xFFFFFFFF);
        curBlend = blendPremul_.Get();
      }
    };
    auto unbindClipMaskSrv = [&]() {
      if (clipMaskSrvBound) {
        ID3D11ShaderResourceView* nullSrv = nullptr;
        context_->PSSetShaderResources(1, 1, &nullSrv);
        clipMaskSrvBound = false;
      }
    };

    for (size_t orderPos = rStart; orderPos < rEnd; ++orderPos) {
      const size_t idx = drawOrder_[orderPos];
      auto& part = parts_[idx];

      // Tier 1 Co-Moving Baked Stack fast path
      if (part.bakedStackIndex >= 0 && static_cast<size_t>(part.bakedStackIndex) < bakedStacks_.size()) {
        const auto& st = bakedStacks_[static_cast<size_t>(part.bakedStackIndex)];
        if (st.active) {
          if (idx != st.basePartIndex || !st.hasVisibleMember || !st.bakedSrv) continue;
          unbindClipMaskSrv();
          ensureNormalPipeline();
          DrawPartMesh(part, 1.0f, 0.0f, 0.0f, 0.0f, 0, 0.0f, 0.0f, false, 0, st.bakedSrv.Get());
          continue;
        }
      }

      if (!part.meta.visible || part.liveOpacity <= kMainPassMinOpacity) continue;

      if (part.clipByIndex >= 0 && part.role != PartRole::MOUTH_TONGUE_OUT) {
        auto& maskPart = parts_[static_cast<size_t>(part.clipByIndex)];
        if (maskPart.meta.visible && maskPart.liveOpacity > 0.01f) {
          if (!skull_.active && dstDsv) {
            unbindClipMaskSrv();
            if (cachedStencilMaskPartIdx != part.clipByIndex) {
              ensureNormalPipeline();
              context_->ClearDepthStencilView(dstDsv, D3D11_CLEAR_STENCIL, 1.0f, 0);
              context_->OMSetDepthStencilState(dsStencilWrite_.Get(), 1);
              context_->OMSetBlendState(blendNoColor_.Get(), bf, 0xFFFFFFFF);
              curBlend = blendNoColor_.Get();
              DrawPartMesh(maskPart, 1.0f, 0.0f, 0.0f, 0.0f, 2);
              cachedStencilMaskPartIdx = part.clipByIndex;
            }

            context_->OMSetDepthStencilState(dsStencilTestEq_.Get(), 1);
            if (part.meta.blendMode != LayerBlendMode::Normal) {
              DrawPartWithBlend(
                  part, ensureDstTex(), dstTexDesc, *activeAuxPtr, dstIsTransparent,
                  usingBlendPs, curBlend, part.liveOpacity, part.liveLedGlow, part.liveCheekBlush, part.liveSparkleBoost,
                  0.0f, 0.0f, false);
            } else {
              ensureNormalPipeline();
              DrawPartMesh(part, part.liveOpacity, part.liveLedGlow, part.liveCheekBlush, part.liveSparkleBoost, 0);
            }
            context_->OMSetDepthStencilState(dsDisabled_.Get(), 0);
          } else {
            if (cachedClipMaskPartIdx != part.clipByIndex) {
              ensureNormalPipeline();
              DrawClipMask(maskPart, *activeAuxPtr, dstRtv, dstDsv, width, height);
              curBlend = blendPremul_.Get();
              cachedClipMaskPartIdx = part.clipByIndex;
              clipMaskSrvBound = true;
            } else if (!clipMaskSrvBound) {
              ID3D11ShaderResourceView* cSrv = clipSrv_;
              context_->PSSetShaderResources(1, 1, &cSrv);
              clipMaskSrvBound = true;
            }
            if (part.meta.blendMode != LayerBlendMode::Normal) {
              DrawPartWithBlend(
                  part, ensureDstTex(), dstTexDesc, *activeAuxPtr, dstIsTransparent,
                  usingBlendPs, curBlend, part.liveOpacity, part.liveLedGlow, part.liveCheekBlush, part.liveSparkleBoost,
                  0.0f, 0.0f, true);
            } else {
              const bool multiply = (part.role == PartRole::NECK_SHADOW && fCollarPinned_);
              if (usingBlendPs) {
                context_->PSSetShader(ps_.Get(), nullptr, 0);
                usingBlendPs = false;
              }
              ID3D11BlendState* wantBlend = multiply ? blendMultiply_.Get() : blendPremul_.Get();
              if (curBlend != wantBlend) {
                context_->OMSetBlendState(wantBlend, bf, 0xFFFFFFFF);
                curBlend = wantBlend;
              }
              DrawPartMesh(part, part.liveOpacity, part.liveLedGlow, part.liveCheekBlush, part.liveSparkleBoost, 0, 0.0f, 0.0f, true);
            }
          }
        }
      } else if (part.meta.blendMode != LayerBlendMode::Normal) {
        unbindClipMaskSrv();
        DrawPartWithBlend(
            part, ensureDstTex(), dstTexDesc, *activeAuxPtr, dstIsTransparent,
            usingBlendPs, curBlend, part.liveOpacity, part.liveLedGlow, part.liveCheekBlush, part.liveSparkleBoost,
            0.0f, 0.0f, false);
      } else {
        unbindClipMaskSrv();
        ensureNormalPipeline();
        DrawPartMesh(part, part.liveOpacity, part.liveLedGlow, part.liveCheekBlush, part.liveSparkleBoost, 0);
      }

      // Protruding Tongue Fallback Pass
      if (useFallbackOverLipPass && static_cast<int>(idx) == lastDrawnCavityIdx) {
        unbindClipMaskSrv();
        ensureNormalPipeline();
        for (size_t ti : mouthTongueIndices_) {
          auto& tp = parts_[ti];
          if (!tp.meta.visible) continue;
          const float fa = ComputeTongueFallbackPassOpacity(tp.meta.opacity, fMouthTongueOut_, fOpenAlpha_);
          if (fa > kMainPassMinOpacity) {
            DrawPartMesh(tp, fa, 0.0f, 0.0f, 0.0f, 5);
          }
        }
      }

      // Anime Pass 1: Dynamic Forehead Cast Shadow from visible Bangs clipped strictly inside face_base
      if (part.role == PartRole::FACE_BASE && hasVisibleBangs && dstDsv) {
        unbindClipMaskSrv();
        ensureNormalPipeline();
        cachedStencilMaskPartIdx = -1;
        context_->ClearDepthStencilView(dstDsv, D3D11_CLEAR_STENCIL, 1.0f, 0);
        context_->OMSetDepthStencilState(dsStencilWrite_.Get(), 1);
        context_->OMSetBlendState(blendNoColor_.Get(), bf, 0xFFFFFFFF);
        curBlend = blendNoColor_.Get();
        DrawPartMesh(part, 1.0f, 0.0f, 0.0f, 0.0f, 2);

        context_->OMSetDepthStencilState(dsStencilTestEq_.Get(), 1);
        context_->OMSetBlendState(blendPremul_.Get(), bf, 0xFFFFFFFF);
        curBlend = blendPremul_.Get();
        const float shadowAlpha = manifest_.render.bangsShadowAlpha;
        const float shadowScale = 1.0f + body6Dof_.posZ * 0.13f;
        const float offX = -axNorm * 4.5f * shadowScale;
        const float offY = manifest_.render.bangsShadowOffsetY * shadowScale;
        if (useExactBangsShadow && exactBangsIndex_ >= 0) {
          auto& bp = parts_[static_cast<size_t>(exactBangsIndex_)];
          DrawPartMesh(bp, Clamp01(shadowAlpha * bp.liveOpacity), 0.0f, 0.0f, 0.0f, 3, offX, offY);
        } else {
          for (size_t bi : activeBangs_) {
            auto& bp = parts_[bi];
            if (!bp.meta.visible || bp.liveOpacity <= kBangsEffectMinOpacity) continue;
            DrawPartMesh(bp, Clamp01(shadowAlpha * bp.liveOpacity), 0.0f, 0.0f, 0.0f, 3, offX, offY);
          }
        }
        context_->OMSetDepthStencilState(dsDisabled_.Get(), 0);
      }

      // Anime Pass 2: Translucent Over-Bangs Brows & Lashes
      if (overBangsTriggerIdx >= 0 && static_cast<int>(idx) == overBangsTriggerIdx && dstDsv) {
        unbindClipMaskSrv();
        ensureNormalPipeline();
        cachedStencilMaskPartIdx = -1;
        context_->ClearDepthStencilView(dstDsv, D3D11_CLEAR_STENCIL, 1.0f, 0);
        context_->OMSetDepthStencilState(dsStencilWrite_.Get(), 1);
        context_->OMSetBlendState(blendNoColor_.Get(), bf, 0xFFFFFFFF);
        curBlend = blendNoColor_.Get();
        for (size_t bi : activeBangs_) {
          auto& bp = parts_[bi];
          if (!bp.meta.visible || bp.liveOpacity <= kBangsEffectMinOpacity) continue;
          DrawPartMesh(bp, 1.0f, 0.0f, 0.0f, 0.0f, 2);
        }

        context_->OMSetDepthStencilState(dsStencilTestEq_.Get(), 1);
        context_->OMSetBlendState(blendPremul_.Get(), bf, 0xFFFFFFFF);
        curBlend = blendPremul_.Get();
        const float lashAlpha = manifest_.kinematics.eyes.overBangsLashAlpha;
        const float browAlpha = manifest_.kinematics.eyes.overBangsBrowAlpha;
        for (size_t li : lashThroughIndices_) {
          auto& tp = parts_[li];
          if (tp.meta.visible && tp.liveOpacity > 0.02f) {
            DrawPartMesh(tp, tp.liveOpacity * lashAlpha, 0.0f, 0.0f, 0.0f, 0);
          }
        }
        for (size_t bi : browIndices_) {
          auto& bp = parts_[bi];
          if (bp.meta.visible && bp.liveOpacity > 0.02f) {
            DrawPartMesh(bp, bp.liveOpacity * browAlpha, 0.0f, 0.0f, 0.0f, 0);
          }
        }
        context_->OMSetDepthStencilState(dsDisabled_.Get(), 0);
      }
    }

    ensureNormalPipeline();
    unbindClipMaskSrv();
  };

  // Tier 2B: Quasi-Static Contiguous Band GPU Composite Cache (Back/Full Band 0 + Front Band 1)
  uint32_t frameHitBands = 0;
  uint32_t frameSkippedDraws = 0;
  bool usedTier2Path = false;

  if (cacheAuxTargets && view.staticCacheEnabled && !view.showMeshWireframe && !view.showSkeletonOverlay && drawOrder_.size() >= 4) {
    constexpr float kStaticThreshPx = 0.35f;
    const size_t nOrder = drawOrder_.size();
    std::vector<uint8_t> isDyn(nOrder, 0);
    std::vector<uint8_t> partIsDyn(parts_.size(), 0);

    bool anyBangDyn = false;
    bool anyOverBangOverlayDyn = false;
    bool anyTongueDyn = false;
    for (size_t k = 0; k < nOrder; ++k) {
      const size_t idx = drawOrder_[k];
      const auto& p = parts_[idx];
      bool dyn = (p.frameDispPx > kStaticThreshPx) || p.attrsChangedThisFrame;
      if (p.bakedStackIndex >= 0 && static_cast<size_t>(p.bakedStackIndex) < bakedStacks_.size()) {
        const auto& st = bakedStacks_[static_cast<size_t>(p.bakedStackIndex)];
        if (st.active && idx != st.basePartIndex) {
          dyn = false;  // Non-base baked members aren't drawn separately
        }
      }
      if (dyn) {
        isDyn[k] = 1;
        partIsDyn[idx] = 1;
      }
    }
    for (size_t bi : activeBangs_) {
      if (partIsDyn[bi]) { anyBangDyn = true; anyOverBangOverlayDyn = true; }
    }
    for (size_t li : lashThroughIndices_) {
      if (partIsDyn[li]) anyOverBangOverlayDyn = true;
    }
    for (size_t bi : browIndices_) {
      if (partIsDyn[bi]) anyOverBangOverlayDyn = true;
    }
    for (size_t ti : mouthTongueIndices_) {
      if (partIsDyn[ti]) anyTongueDyn = true;
    }
    for (size_t k = 0; k < nOrder; ++k) {
      if (isDyn[k]) continue;
      const size_t idx = drawOrder_[k];
      const auto& p = parts_[idx];
      if (p.clipByIndex >= 0 && static_cast<size_t>(p.clipByIndex) < parts_.size() &&
          partIsDyn[static_cast<size_t>(p.clipByIndex)]) {
        isDyn[k] = 1;
      } else if (p.role == PartRole::FACE_BASE && hasVisibleBangs && anyBangDyn) {
        isDyn[k] = 1;
      } else if (overBangsTriggerIdx >= 0 && static_cast<int>(idx) == overBangsTriggerIdx && anyOverBangOverlayDyn) {
        isDyn[k] = 1;
      } else if (useFallbackOverLipPass && static_cast<int>(idx) == lastDrawnCavityIdx && anyTongueDyn) {
        isDyn[k] = 1;
      }
    }

    auto analyzeSpan = [&](size_t s, size_t e, uint32_t& outCost, uint32_t& outDraws, bool& outUsesStencil) {
      outCost = 0;
      outDraws = 0;
      outUsesStencil = false;
      for (size_t k = s; k < e; ++k) {
        const size_t idx = drawOrder_[k];
        const auto& p = parts_[idx];
        if (p.bakedStackIndex >= 0 && static_cast<size_t>(p.bakedStackIndex) < bakedStacks_.size()) {
          const auto& st = bakedStacks_[static_cast<size_t>(p.bakedStackIndex)];
          if (st.active) {
            if (idx == st.basePartIndex && st.hasVisibleMember && st.bakedSrv) {
              outCost += 1;
              outDraws += 1;
            }
            continue;
          }
        }
        if (!p.meta.visible || p.liveOpacity <= kMainPassMinOpacity) continue;
        const bool isBlendOrClip = (p.meta.blendMode != LayerBlendMode::Normal) || (p.clipByIndex >= 0);
        outCost += isBlendOrClip ? 3u : 1u;
        outDraws += 1u;
        if (p.role == PartRole::FACE_BASE && hasVisibleBangs) outUsesStencil = true;
        if (overBangsTriggerIdx >= 0 && static_cast<int>(idx) == overBangsTriggerIdx) outUsesStencil = true;
        if (!skull_.active && p.clipByIndex >= 0 && p.role != PartRole::MOUTH_TONGUE_OUT) outUsesStencil = true;
      }
    };

    auto checkBandCacheValid = [&](const StaticBandCache& band, size_t s, size_t e, bool isBand0) -> bool {
      if (!band.valid || !band.srv || band.orderStart != s || band.orderEnd != e) return false;
      const size_t cnt = e - s;
      if (band.partIndices.size() != cnt || band.snapVerts.size() != cnt * 10 || band.snapAttrs.size() != cnt * 6) {
        return false;
      }
      if (std::fabs(band.snapZoom - view.zoom) > 1e-4f ||
          std::fabs(band.snapPanX - view.panX) > 1e-4f ||
          std::fabs(band.snapPanY - view.panY) > 1e-4f ||
          band.snap9Axis != view.head9AxisEnabled ||
          band.snapFxActive != fxPass.active) {
        return false;
      }
      const bool wantOpaque = isBand0 && !sceneIsTransparent && !useCheckerBg;
      if (band.snapOpaqueBg != wantOpaque) return false;
      if (wantOpaque && (std::fabs(band.snapBgR - view.bgR) > 0.002f ||
                         std::fabs(band.snapBgG - view.bgG) > 0.002f ||
                         std::fabs(band.snapBgB - view.bgB) > 0.002f)) {
        return false;
      }
      const float maxD2 = kStaticThreshPx * kStaticThreshPx;
      for (size_t i = 0; i < cnt; ++i) {
        const size_t idx = drawOrder_[s + i];
        if (band.partIndices[i] != idx) return false;
        const auto& p = parts_[idx];
        const float* sa = &band.snapAttrs[i * 6];
        if ((p.meta.visible ? 1.0f : 0.0f) != sa[0] ||
            std::fabs(p.liveOpacity - sa[1]) > 0.002f ||
            static_cast<float>(static_cast<int>(p.meta.blendMode)) != sa[2] ||
            std::fabs(p.liveLedGlow - sa[3]) > 0.002f ||
            std::fabs(p.liveCheekBlush - sa[4]) > 0.002f ||
            std::fabs(p.liveSparkleBoost - sa[5]) > 0.002f) {
          return false;
        }
        if (p.role == PartRole::FACE_BASE) {
          if (std::fabs(band.snapFaceAx - fAx_ * fHead9AxisParallaxScale_) > 0.002f ||
              std::fabs(band.snapFaceAy - fAy_ * fHead9AxisParallaxScale_) > 0.002f) {
            return false;
          }
        }
        const float* sv = &band.snapVerts[i * 10];
        for (size_t v = 0; v < 5; ++v) {
          const float dx = p.prevSampleVerts[v * 2] - sv[v * 2];
          const float dy = p.prevSampleVerts[v * 2 + 1] - sv[v * 2 + 1];
          if (dx * dx + dy * dy > maxD2) return false;
        }
      }
      return true;
    };

    auto captureBand = [&](StaticBandCache& band, size_t s, size_t e, bool isBand0,
                           uint32_t draws, bool usesStencil) -> bool {
      const bool opaqueBand = isBand0 && !sceneIsTransparent && !useCheckerBg;
      uint32_t cropX = 0, cropY = 0, cropW = width, cropH = height;
      if (!usesStencil) {
        // Compute tight screen-space bounding box of visible parts in [s..e) (+6px AA pad)
        const float modelAspect = curCanvasW_ / std::max(1.0f, curCanvasH_);
        const float viewAspect = curViewportW_ / std::max(1.0f, curViewportH_);
        const float scX = (viewAspect > modelAspect) ? (modelAspect / viewAspect) : 1.0f;
        const float scY = (viewAspect > modelAspect) ? 1.0f : (viewAspect / modelAspect);
        float pxMin = 1e9f, pyMin = 1e9f, pxMax = -1e9f, pyMax = -1e9f;
        bool anyVerts = false;
        for (size_t k = s; k < e; ++k) {
          const auto& p = parts_[drawOrder_[k]];
          if (!p.meta.visible || p.liveOpacity <= kMainPassMinOpacity) continue;
          const auto& dp = p.deformedPositions;
          for (size_t vi = 0; vi + 1 < dp.size(); vi += 2) {
            const float nx = (dp[vi] / curCanvasW_) * 2.0f - 1.0f;
            const float ny = 1.0f - (dp[vi + 1] / curCanvasH_) * 2.0f;
            const float sx = ((nx * scX * curZoom_ + curPanX_) * 0.5f + 0.5f) * curViewportW_;
            const float sy = (0.5f - (ny * scY * curZoom_ + curPanY_) * 0.5f) * curViewportH_;
            if (sx < pxMin) pxMin = sx;
            if (sx > pxMax) pxMax = sx;
            if (sy < pyMin) pyMin = sy;
            if (sy > pyMax) pyMax = sy;
            anyVerts = true;
          }
        }
        if (!anyVerts) return false;
        const int x0 = std::clamp(static_cast<int>(std::floor(pxMin)) - 6, 0, static_cast<int>(width));
        const int y0 = std::clamp(static_cast<int>(std::floor(pyMin)) - 6, 0, static_cast<int>(height));
        const int x1 = std::clamp(static_cast<int>(std::ceil(pxMax)) + 6, 0, static_cast<int>(width));
        const int y1 = std::clamp(static_cast<int>(std::ceil(pyMax)) + 6, 0, static_cast<int>(height));
        if (x1 <= x0 || y1 <= y0) return false;
        cropX = static_cast<uint32_t>(x0);
        cropY = static_cast<uint32_t>(y0);
        cropW = static_cast<uint32_t>(x1 - x0);
        cropH = static_cast<uint32_t>(y1 - y0);
      }

      // Match sceneRtv's exact DXGI format (e.g. B8G8R8A8_UNORM on Spout2/Stage) so EnsureBackdropTarget
      // NEVER reallocates backdropTex when switching between live draws and StaticBand capture!
      DXGI_FORMAT sceneFmt = DXGI_FORMAT_R8G8B8A8_UNORM;
      {
        ComPtr<ID3D11Resource> sRes;
        sceneRtv->GetResource(&sRes);
        ComPtr<ID3D11Texture2D> sTex;
        if (sRes && SUCCEEDED(sRes.As(&sTex)) && sTex) {
          D3D11_TEXTURE2D_DESC sd = {};
          sTex->GetDesc(&sd);
          sceneFmt = sd.Format;
        }
      }
      if (!EnsureStaticBandTexture(band, cropW, cropH, width, height, usesStencil, sceneFmt)) return false;

      ID3D11DepthStencilView* bandDsv = usesStencil ? activeSceneDsv : nullptr;
      ID3D11RenderTargetView* bandRtv = band.rtv.Get();
      ID3D11ShaderResourceView* nullSrvs[3] = {nullptr, nullptr, nullptr};
      context_->PSSetShaderResources(0, 3, nullSrvs);
      context_->OMSetRenderTargets(1, &bandRtv, bandDsv);
      const float bandClear[4] = {
          opaqueBand ? clearColor[0] : 0.0f,
          opaqueBand ? clearColor[1] : 0.0f,
          opaqueBand ? clearColor[2] : 0.0f,
          opaqueBand ? 1.0f : 0.0f,
      };
      context_->ClearRenderTargetView(bandRtv, bandClear);
      if (bandDsv) {
        context_->ClearDepthStencilView(bandDsv, D3D11_CLEAR_STENCIL, 1.0f, 0);
      }

      curViewportOffsetX_ = -static_cast<float>(cropX);
      curViewportOffsetY_ = -static_cast<float>(cropY);
      D3D11_VIEWPORT capVp = {curViewportOffsetX_, curViewportOffsetY_, curViewportW_, curViewportH_, 0.0f, 1.0f};
      context_->RSSetViewports(1, &capVp);
      context_->OMSetBlendState(blendPremul_.Get(), bf, 0xFFFFFFFF);
      context_->OMSetDepthStencilState(dsDisabled_.Get(), 0);
      lastBoundSrv0_ = nullptr;

      drawOrderRange(s, e, bandRtv, bandDsv, !opaqueBand);

      curViewportOffsetX_ = 0.0f;
      curViewportOffsetY_ = 0.0f;
      context_->OMSetRenderTargets(1, &sceneRtv, activeSceneDsv);
      D3D11_VIEWPORT restoreVp = {0.0f, 0.0f, curViewportW_, curViewportH_, 0.0f, 1.0f};
      context_->RSSetViewports(1, &restoreVp);

      // Record exact snapshot for drift-free future verification
      const size_t cnt = e - s;
      band.orderStart = s;
      band.orderEnd = e;
      band.partIndices.resize(cnt);
      band.snapVerts.resize(cnt * 10);
      band.snapAttrs.resize(cnt * 6);
      for (size_t i = 0; i < cnt; ++i) {
        const size_t idx = drawOrder_[s + i];
        const auto& p = parts_[idx];
        band.partIndices[i] = idx;
        std::memcpy(&band.snapVerts[i * 10], p.prevSampleVerts.data(), sizeof(float) * 10);
        float* sa = &band.snapAttrs[i * 6];
        sa[0] = p.meta.visible ? 1.0f : 0.0f;
        sa[1] = p.liveOpacity;
        sa[2] = static_cast<float>(static_cast<int>(p.meta.blendMode));
        sa[3] = p.liveLedGlow;
        sa[4] = p.liveCheekBlush;
        sa[5] = p.liveSparkleBoost;
      }
      band.snapFaceAx = fAx_ * fHead9AxisParallaxScale_;
      band.snapFaceAy = fAy_ * fHead9AxisParallaxScale_;
      band.snapOpaqueBg = opaqueBand;
      band.snapBgR = view.bgR;
      band.snapBgG = view.bgG;
      band.snapBgB = view.bgB;
      band.snapFxActive = fxPass.active;
      band.snapZoom = view.zoom;
      band.snapPanX = view.panX;
      band.snapPanY = view.panY;
      band.snap9Axis = view.head9AxisEnabled;
      band.cropX = cropX;
      band.cropY = cropY;
      band.cropW = cropW;
      band.cropH = cropH;
      band.effectiveDraws = draws;
      band.valid = true;
      band.unusedFrames = 0;
      return true;
    };

    // Determine maximal static prefix (Band 0) and associative static suffix (Band 1)
    size_t prefixEnd = 0;
    while (prefixEnd < nOrder && !isDyn[prefixEnd]) prefixEnd++;

    size_t suffixStart = nOrder;
    if (prefixEnd < nOrder) {
      while (suffixStart > prefixEnd) {
        const size_t k = suffixStart - 1;
        if (isDyn[k]) break;
        const size_t idx = drawOrder_[k];
        const auto& p = parts_[idx];
        // Front band floating over dynamic layers must be associative (Normal or Tier-1 baked stack)
        const bool isBaked = (p.bakedStackIndex >= 0 &&
                              static_cast<size_t>(p.bakedStackIndex) < bakedStacks_.size() &&
                              bakedStacks_[static_cast<size_t>(p.bakedStackIndex)].active);
        if (!isBaked && p.meta.blendMode != LayerBlendMode::Normal) break;
        if (p.clipByIndex >= 0) break;  // Keep clipped suffixes live to avoid cross-band clip masks
        suffixStart = k;
      }
    }

    // Also allow existing valid Band 0 / Band 1 to hit even if micro-motion stayed <= threshold!
    auto& band0 = activeAuxPtr->staticBands[0];
    auto& band1 = activeAuxPtr->staticBands[1];

    // Anti-thrash static band hysteresis: in Balanced tier (1), require >=8 draws/cost, >=24 stable frames,
    // and a 30-frame rebuild cooldown after invalidation so idle blinks/breathing NEVER spike GPU fillrate!
    const bool aggressiveStaticBand = (viewCfg_.staticCacheTier >= 2);
    const uint32_t minBandCost = aggressiveStaticBand ? 4u : 8u;
    const uint32_t minStableFrames = aggressiveStaticBand ? 10u : 24u;
    const uint32_t rebuildCooldown = aggressiveStaticBand ? 6u : 30u;

    uint32_t b0Cost = 0, b0Draws = 0;
    bool b0Stencil = false;
    bool b0Handled = false;
    size_t midStart = 0;

    if (band0.valid && band0.orderEnd <= nOrder && checkBandCacheValid(band0, 0, band0.orderEnd, true)) {
      BlitStaticBandToTarget(band0, sceneRtv, activeSceneDsv, width, height);
      band0.unusedFrames = 0;
      frameHitBands++;
      frameSkippedDraws += band0.effectiveDraws;
      midStart = band0.orderEnd;
      b0Handled = true;
    } else {
      if (band0.valid) {
        band0.valid = false;
        band0.stableFrames = 0;
        band0.cooldownFrames = rebuildCooldown;
      }
      if (band0.cooldownFrames > 0) {
        band0.cooldownFrames--;
      } else {
        analyzeSpan(0, prefixEnd, b0Cost, b0Draws, b0Stencil);
        if (b0Cost >= minBandCost) {
          if (band0.candidateStart == 0 && band0.candidateEnd == prefixEnd) {
            band0.stableFrames++;
          } else {
            band0.candidateStart = 0;
            band0.candidateEnd = prefixEnd;
            band0.stableFrames = 1;
          }
          if (band0.stableFrames >= minStableFrames && captureBand(band0, 0, prefixEnd, true, b0Draws, b0Stencil)) {
            BlitStaticBandToTarget(band0, sceneRtv, activeSceneDsv, width, height);
            midStart = prefixEnd;
            b0Handled = true;
          }
        } else {
          band0.valid = false;
          band0.stableFrames = 0;
          band0.unusedFrames++;
          if (band0.tex && band0.unusedFrames >= 180) band0.ReleaseGpu();
        }
      }
    }
    if (!b0Handled) {
      midStart = 0;
    }

    uint32_t b1Cost = 0, b1Draws = 0;
    bool b1Stencil = false;
    bool b1HitOrCaptured = false;
    bool b1WasCacheHit = false;
    size_t midEnd = nOrder;

    if (midStart < nOrder) {
      if (band1.valid && band1.orderStart >= midStart && band1.orderEnd == nOrder &&
          checkBandCacheValid(band1, band1.orderStart, nOrder, false)) {
        midEnd = band1.orderStart;
        b1HitOrCaptured = true;
        b1WasCacheHit = true;
      } else {
        if (band1.valid) {
          band1.valid = false;
          band1.stableFrames = 0;
          band1.cooldownFrames = rebuildCooldown;
        }
        if (band1.cooldownFrames > 0) {
          band1.cooldownFrames--;
        } else if (suffixStart >= midStart && suffixStart < nOrder) {
          analyzeSpan(suffixStart, nOrder, b1Cost, b1Draws, b1Stencil);
          if (b1Cost >= minBandCost && !b1Stencil) {
            if (band1.candidateStart == suffixStart && band1.candidateEnd == nOrder) {
              band1.stableFrames++;
            } else {
              band1.candidateStart = suffixStart;
              band1.candidateEnd = nOrder;
              band1.stableFrames = 1;
            }
            if (band1.stableFrames >= minStableFrames && captureBand(band1, suffixStart, nOrder, false, b1Draws, false)) {
              midEnd = suffixStart;
              b1HitOrCaptured = true;
            }
          } else {
            band1.valid = false;
            band1.stableFrames = 0;
            band1.unusedFrames++;
            if (band1.tex && band1.unusedFrames >= 180) band1.ReleaseGpu();
          }
        } else {
          band1.valid = false;
          band1.stableFrames = 0;
          band1.unusedFrames++;
          if (band1.tex && band1.unusedFrames >= 180) band1.ReleaseGpu();
        }
      }
    } else {
      band1.valid = false;
      band1.stableFrames = 0;
      band1.unusedFrames++;
      if (band1.tex && band1.unusedFrames >= 180) band1.ReleaseGpu();
    }

    // Draw dynamic middle range [midStart .. midEnd) live
    if (midStart < midEnd) {
      drawOrderRange(midStart, midEnd, sceneRtv, activeSceneDsv, sceneIsTransparent);
    }
    // Blit front static Band 1 on top
    if (b1HitOrCaptured && band1.valid) {
      BlitStaticBandToTarget(band1, sceneRtv, activeSceneDsv, width, height);
      if (b1WasCacheHit) {
        band1.unusedFrames = 0;
        frameHitBands++;
        frameSkippedDraws += band1.effectiveDraws;
      }
    }
    usedTier2Path = true;
  }

  if (!usedTier2Path) {
    drawOrderRange(0, drawOrder_.size(), sceneRtv, activeSceneDsv, sceneIsTransparent);
  }

  if (cacheAuxTargets) {
    lastFrameStaticCacheHitBands_ = frameHitBands;
    lastFrameStaticCacheSkippedDraws_ = frameSkippedDraws;
    uint64_t scBytes = 0;
    for (const auto& slot : auxTargets_) {
      for (const auto& b : slot.staticBands) {
        if (b.tex) scBytes += static_cast<uint64_t>(b.texW) * b.texH * 4ull;
      }
    }
    staticCacheVramBytes_ = scBytes;
  }

  if (view.showMeshWireframe && sharedWireIndexBuffer_) {
    context_->OMSetBlendState(blendWire_.Get(), bf, 0xFFFFFFFF);
    context_->IASetIndexBuffer(sharedWireIndexBuffer_.Get(), DXGI_FORMAT_R32_UINT, 0);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
    for (size_t idx : drawOrder_) {
      auto& part = parts_[idx];
      if (!part.meta.visible || part.liveOpacity <= 0.05f) continue;
      DrawPartMesh(part, 0.45f, 0.0f, 0.0f, 0.0f, 1);
    }
  }
  if (view.showSkeletonOverlay && skeleton_.HasSkeleton()) {
    DrawSkeletonOverlay();
  }

  // Unbind SRVs cleanly
  ID3D11ShaderResourceView* nullSrvs[3] = {nullptr, nullptr, nullptr};
  context_->PSSetShaderResources(0, 3, nullSrvs);
  lastBoundSrv0_ = nullptr;

  if (fxPass.active) {
    postFx_.EndAndComposite(fxPass, targetRtv, view.transparentBg, static_cast<float>(elapsedSec_));
  }
  if (cacheAuxTargets && !isObsPass) {
    lastRenderHadDirtyView_ = false;
  }
}

void LangRigEngine::RenderInternal(
    const ParamValues& params,
    const ViewConfig& view,
    ID3D11RenderTargetView* targetRtv,
    uint32_t width,
    uint32_t height,
    float timeSec,
    bool cacheAuxTargets) {
  if (moc3Active_) {
    UpdateMoc3Deformation(params, 0.0f, timeSec, false);
    RenderMoc3Deformed(view, targetRtv, width, height, cacheAuxTargets, false);
    return;
  }
  const bool active9Axis = view.head9AxisEnabled && manifest_.head9Axis.present;
  const bool forceExact = !cacheAuxTargets;
  ParamValues evalParams = params;
  if (skeleton_.HasSkeleton()) {
    if (skeleton_.Solve(0.0f, evalParams, true)) skeletonChangedThisFrame_ = true;
  }
  UpdateFrameDeformation(evalParams, timeSec, active9Axis, forceExact);
  RenderDeformed(view, targetRtv, width, height, cacheAuxTargets, false);
  if (forceExact) {
    forceFullDeform_ = true;
  }
}

void LangRigEngine::RenderCleanFeed(
    const ViewConfig& viewOverride,
    ID3D11RenderTargetView* targetRtv,
    uint32_t width,
    uint32_t height) {
  if (!modelLoaded_ || !targetRtv || width == 0 || height == 0) return;
  if (!hasDeformedFrame_) {
    if (moc3Active_) {
      UpdateMoc3Deformation(uiParams_, 0.0f, static_cast<float>(elapsedSec_), false);
    } else {
      const bool active9Axis = viewOverride.head9AxisEnabled && manifest_.head9Axis.present;
      UpdateFrameDeformation(uiParams_, static_cast<float>(elapsedSec_), active9Axis);
    }
  }
  ViewConfig clean = viewOverride;
  clean.showMeshWireframe = false;
  clean.showSkeletonOverlay = false;
  RenderDeformed(clean, targetRtv, width, height, true, true);
}

bool LangRigEngine::StepAndDeform(float dt) {
  CheckHotReload();
  if (viewCfg_.renderPaused) return false;
  if (!modelLoaded_ || parts_.empty()) return false;

  // ZERO positive floor on dt so Unlimited FPS never advances elapsedSec_ faster than wall-clock!
  const float safeDt = ClampF(dt, 0.0f, 0.05f);
  v2LastDt_ = safeDt;
  elapsedSec_ += static_cast<double>(safeDt);
  StepDragCamera(safeDt);

  ParamValues input = uiParams_;
  if (vtsActive_) {
    if (vtsUseFastMask_) {
      for (size_t i = 0; i < kParamCount; ++i) {
        if (vtsMask_[i]) input.v[i] = vtsParams_.v[i];
      }
    } else {
      for (const auto& [k, val] : vtsRawMap_) {
        if (auto pid = ParamIdFromName(k)) {
          if (std::isfinite(val)) input[*pid] = val;
        }
      }
    }
  }

  // Subtle transient elastic drag lean on procedural LangRig models (decays cleanly to 0 on stop)
  if (!moc3Active_ && physicsCfg_.enabled && (std::fabs(dragTiltZ_) > 1e-4f || std::fabs(dragTiltY_) > 1e-4f)) {
    input[ParamId::ParamAngleZ] = ClampF(input[ParamId::ParamAngleZ] + dragTiltZ_, -30.0f, 30.0f);
    input[ParamId::ParamBodyAngleZ] = ClampF(input[ParamId::ParamBodyAngleZ] + dragTiltZ_ * 0.45f, -12.0f, 12.0f);
    input[ParamId::ParamAngleY] = ClampF(input[ParamId::ParamAngleY] + dragTiltY_, -30.0f, 30.0f);
    input[ParamId::ParamBodyAngleY] = ClampF(input[ParamId::ParamBodyAngleY] + dragTiltY_ * 0.40f, -10.0f, 10.0f);
  }

  static const double kQpcToMs = []() {
    LARGE_INTEGER f = {};
    ::QueryPerformanceFrequency(&f);
    return 1000.0 / static_cast<double>(f.QuadPart > 0 ? f.QuadPart : 1);
  }();
  LARGE_INTEGER tP0 = {}, tP1 = {};
  ::QueryPerformanceCounter(&tP0);
  ParamValues solved;
  // Disable autoBlink when live VTS face tracking is driving the eyes
  physics_.Update(safeDt, input, physicsCfg_, !vtsActive_, solved,
                  dragVelX_, dragVelY_, dragVelZ_, dragAccX_, dragAccY_);
  if (moc3Active_) {
    UpdateMoc3Deformation(solved, safeDt, static_cast<float>(elapsedSec_), true);
    ::QueryPerformanceCounter(&tP1);
    lastPhysMs_ = static_cast<float>((tP1.QuadPart - tP0.QuadPart) * kQpcToMs);
    return true;
  }
  if (skeleton_.HasSkeleton()) {
    if (skeleton_.Solve(safeDt, solved)) skeletonChangedThisFrame_ = true;
  }
  ::QueryPerformanceCounter(&tP1);
  lastPhysMs_ = static_cast<float>((tP1.QuadPart - tP0.QuadPart) * kQpcToMs);
  const bool active9Axis = viewCfg_.head9AxisEnabled && manifest_.head9Axis.present;
  UpdateFrameDeformation(solved, static_cast<float>(elapsedSec_), active9Axis);
  return true;
}

bool LangRigEngine::CanBlitObsToStage(
    const ViewConfig& obsView,
    uint32_t obsW,
    uint32_t obsH,
    const ViewConfig& stageView,
    uint32_t stageW,
    uint32_t stageH) const {
  if (!modelLoaded_ || !blitVs_ || !blitPs_ || !blitCb_) return false;
  if (obsW == 0 || obsH == 0 || stageW == 0 || stageH == 0) return false;
  if (stageView.showMeshWireframe || stageView.showSkeletonOverlay) return false;
  if (obsView.head9AxisEnabled != stageView.head9AxisEnabled) return false;

  // Post-FX parity: if Post-FX is active on Stage, OBS must also have it applied
  if (postFx_.IsActive(false) && !postFx_.GetConfig().applyToObs) return false;

  // Backdrop compatibility: either OBS is transparent (can alpha-over onto any Stage bg!),
  // or both are opaque with identical background RGB.
  if (!obsView.transparentBg) {
    if (stageView.transparentBg) return false;
    if (std::fabs(obsView.bgR - stageView.bgR) > 0.005f ||
        std::fabs(obsView.bgG - stageView.bgG) > 0.005f ||
        std::fabs(obsView.bgB - stageView.bgB) > 0.005f) {
      return false;
    }
  }

  // Exact canvas-space FOV & pixel-density check:
  // Supports arbitrary aspect ratios (e.g., 1080x1080 transparent Spout2 -> wider 16:9/4:3 Stage!)
  // as long as OBS either covers Stage's full viewport OR is transparent and contains the entire model
  // canvas + sway/bloom margin (so pixels outside OBS [0..1] UV are guaranteed empty alpha=0).
  const float modelAspect = manifest_.canvasWidth / std::max(1.0f, manifest_.canvasHeight);
  const float obsAspect = static_cast<float>(obsW) / static_cast<float>(obsH);
  const float stAspect = static_cast<float>(stageW) / static_cast<float>(stageH);
  const float obsSX = (obsAspect > modelAspect) ? (modelAspect / obsAspect) : 1.0f;
  const float obsSY = (obsAspect > modelAspect) ? 1.0f : (obsAspect / modelAspect);
  const float stSX = (stAspect > modelAspect) ? (modelAspect / stAspect) : 1.0f;
  const float stSY = (stAspect > modelAspect) ? 1.0f : (stAspect / modelAspect);

  const float obsEffX = obsSX * std::max(1e-4f, obsView.zoom);
  const float obsEffY = obsSY * std::max(1e-4f, obsView.zoom);
  const float stEffX = stSX * std::max(1e-4f, stageView.zoom);
  const float stEffY = stSY * std::max(1e-4f, stageView.zoom);

  const float obsMinX = (-1.0f - obsView.panX) / obsEffX;
  const float obsMaxX = (1.0f - obsView.panX) / obsEffX;
  const float stMinX = (-1.0f - stageView.panX) / stEffX;
  const float stMaxX = (1.0f - stageView.panX) / stEffX;
  const bool coversX =
      (obsMinX <= stMinX + 1e-3f && obsMaxX >= stMaxX - 1e-3f) ||
      (obsView.transparentBg && obsMinX <= -1.12f && obsMaxX >= 1.12f);

  const float obsMinY = (-1.0f - obsView.panY) / obsEffY;
  const float obsMaxY = (1.0f - obsView.panY) / obsEffY;
  const float stMinY = (-1.0f - stageView.panY) / stEffY;
  const float stMaxY = (1.0f - stageView.panY) / stEffY;
  const bool coversY =
      (obsMinY <= stMinY + 1e-3f && obsMaxY >= stMaxY - 1e-3f) ||
      (obsView.transparentBg && obsMinY <= -1.06f && obsMaxY >= 1.06f);

  if (!coversX || !coversY) return false;
  if (static_cast<float>(obsW) * obsEffX < static_cast<float>(stageW) * stEffX * 0.80f) return false;
  if (static_cast<float>(obsH) * obsEffY < static_cast<float>(stageH) * stEffY * 0.80f) return false;
  return true;
}

void LangRigEngine::BlitResampledView(
    ID3D11ShaderResourceView* srcSrv,
    uint32_t srcW,
    uint32_t srcH,
    ID3D11RenderTargetView* dstRtv,
    uint32_t dstW,
    uint32_t dstH,
    const ViewConfig& srcView,
    const ViewConfig& dstView) {
  if (!device_ || !context_ || !srcSrv || !dstRtv || !blitVs_ || !blitPs_ || !blitCb_) return;
  if (srcW == 0 || srcH == 0 || dstW == 0 || dstH == 0) return;

  const float modelAspect = manifest_.canvasWidth / std::max(1.0f, manifest_.canvasHeight);
  const float srcAspect = static_cast<float>(srcW) / static_cast<float>(srcH);
  const float dstAspect = static_cast<float>(dstW) / static_cast<float>(dstH);
  const float srcSX = (srcAspect > modelAspect) ? (modelAspect / srcAspect) : 1.0f;
  const float srcSY = (srcAspect > modelAspect) ? 1.0f : (srcAspect / modelAspect);
  const float dstSX = (dstAspect > modelAspect) ? (modelAspect / dstAspect) : 1.0f;
  const float dstSY = (dstAspect > modelAspect) ? 1.0f : (dstAspect / modelAspect);

  const float srcEffX = srcSX * std::max(1e-4f, srcView.zoom);
  const float srcEffY = srcSY * std::max(1e-4f, srcView.zoom);
  const float dstEffX = dstSX * std::max(1e-4f, dstView.zoom);
  const float dstEffY = dstSY * std::max(1e-4f, dstView.zoom);

  const float scaleX = srcEffX / std::max(1e-5f, dstEffX);
  const float scaleY = srcEffY / std::max(1e-5f, dstEffY);
  const float offsetX = 0.5f * (1.0f - scaleX - dstView.panX * scaleX + srcView.panX);
  const float offsetY = 0.5f * (1.0f - scaleY + dstView.panY * scaleY - srcView.panY);

  ID3D11ShaderResourceView* nullSrvs[3] = {nullptr, nullptr, nullptr};
  context_->PSSetShaderResources(0, 3, nullSrvs);
  context_->OMSetRenderTargets(1, &dstRtv, nullptr);

  const float bf[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  // Fused single-pass blit with blendReplace_: composites checkerboard or solid bg directly in shader
  // (ZERO extra ClearRenderTargetView, ZERO extra DrawCheckerboardBackdrop pass, ZERO RT read-modify-write!)
  context_->OMSetBlendState(blendReplace_.Get(), bf, 0xFFFFFFFF);

  D3D11_VIEWPORT vp = {0.0f, 0.0f, static_cast<float>(dstW), static_cast<float>(dstH), 0.0f, 1.0f};
  context_->RSSetViewports(1, &vp);
  context_->RSSetState(rastState_.Get());
  context_->OMSetDepthStencilState(dsDisabled_.Get(), 0);
  context_->IASetInputLayout(nullptr);
  context_->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);
  context_->IASetIndexBuffer(nullptr, DXGI_FORMAT_R32_UINT, 0);
  context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

  D3D11_MAPPED_SUBRESOURCE mapped = {};
  if (SUCCEEDED(context_->Map(blitCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
    BlitCBData cb = {};
    cb.uvScaleOffset[0] = scaleX;
    cb.uvScaleOffset[1] = scaleY;
    cb.uvScaleOffset[2] = offsetX;
    cb.uvScaleOffset[3] = offsetY;
    cb.blitFlags[0] = srcView.transparentBg ? 1.0f : 0.0f;
    if (dstView.checkerboardBg && srcView.transparentBg) {
      cb.blitFlags[2] = 2.0f;  // fused checkerboard + premul alpha-over
      cb.blitFlags[3] = 16.0f;
      if (dstView.checkerboardDark) {
        cb.checkerLight[0] = 0.141f; cb.checkerLight[1] = 0.149f; cb.checkerLight[2] = 0.165f; cb.checkerLight[3] = 1.0f;
        cb.checkerDark[0] = 0.106f;  cb.checkerDark[1] = 0.114f;  cb.checkerDark[2] = 0.129f;  cb.checkerDark[3] = 1.0f;
      } else {
        cb.checkerLight[0] = 0.945f; cb.checkerLight[1] = 0.953f; cb.checkerLight[2] = 0.969f; cb.checkerLight[3] = 1.0f;
        cb.checkerDark[0] = 0.878f;  cb.checkerDark[1] = 0.894f;  cb.checkerDark[2] = 0.918f;  cb.checkerDark[3] = 1.0f;
      }
    } else if (!dstView.transparentBg && srcView.transparentBg) {
      cb.blitFlags[2] = 3.0f;  // fused solid bg + premul alpha-over
      cb.checkerLight[0] = dstView.bgR;
      cb.checkerLight[1] = dstView.bgG;
      cb.checkerLight[2] = dstView.bgB;
      cb.checkerLight[3] = 1.0f;
    }
    std::memcpy(mapped.pData, &cb, sizeof(cb));
    context_->Unmap(blitCb_.Get(), 0);
  }

  context_->VSSetShader(blitVs_.Get(), nullptr, 0);
  context_->PSSetShader(blitPs_.Get(), nullptr, 0);
  ID3D11Buffer* bcb = blitCb_.Get();
  context_->PSSetConstantBuffers(0, 1, &bcb);
  ID3D11SamplerState* samp = samplerLinear_.Get();
  context_->PSSetSamplers(0, 1, &samp);
  context_->PSSetShaderResources(0, 1, &srcSrv);
  context_->Draw(3, 0);

  context_->PSSetShaderResources(0, 1, nullSrvs);
  ID3D11RenderTargetView* nullRtv = nullptr;
  context_->OMSetRenderTargets(1, &nullRtv, nullptr);
  lastBoundSrv0_ = nullptr;
  lastFrameSharedDualOutput_ = true;
}

void LangRigEngine::RenderStage(
    const ViewConfig& stageView,
    ID3D11RenderTargetView* targetRtv,
    uint32_t width,
    uint32_t height) {
  if (!modelLoaded_ || !targetRtv || width == 0 || height == 0) return;
  lastFrameSharedDualOutput_ = false;
  if (!hasDeformedFrame_) {
    if (moc3Active_) {
      UpdateMoc3Deformation(uiParams_, 0.0f, static_cast<float>(elapsedSec_), false);
    } else {
      const bool active9Axis = stageView.head9AxisEnabled && manifest_.head9Axis.present;
      UpdateFrameDeformation(uiParams_, static_cast<float>(elapsedSec_), active9Axis);
    }
  }
  RenderDeformed(stageView, targetRtv, width, height, true, false);
}

void LangRigEngine::UpdateAndRender(
    float dt,
    ID3D11RenderTargetView* targetRtv,
    uint32_t width,
    uint32_t height) {
  lastFrameSharedDualOutput_ = false;
  if (!StepAndDeform(dt)) return;
  RenderDeformed(ApplySmoothedCamera(viewCfg_), targetRtv, width, height, true, false);
}

}  // namespace langrig
