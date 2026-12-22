// ===========================================================================
// LangRig v2 Single-Source Cross-Platform Core Shader (D3D11 / Vulkan / Metal)
//
// Compile targets:
//   - Windows D3D11 : D3DCompile / fxc (vs_5_0, ps_5_0)
//   - Vulkan SPIR-V : dxc -spirv -DLANGRIG_VULKAN (or Slang)
//   - macOS Metal   : SPIR-V -> SPIRV-Cross --msl (or Slang -target metal)
// ===========================================================================

#ifdef LANGRIG_VULKAN
#define LR_VK_BIND(b, s) [[vk::binding(b, s)]]
#else
#define LR_VK_BIND(b, s)
#endif

LR_VK_BIND(0, 0)
cbuffer VSCB : register(b0) {
  float2 u_canvasSize;
  float2 u_viewportSize;
  float2 u_pan;
  float2 u_offsetPx;
  float u_zoom;
  float3 _vsPad;
};

LR_VK_BIND(1, 0)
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

LR_VK_BIND(2, 0) Texture2D u_tex : register(t0);
LR_VK_BIND(3, 0) Texture2D u_clipMask : register(t1);
LR_VK_BIND(4, 0) Texture2D u_backdrop : register(t2);
LR_VK_BIND(5, 0) SamplerState u_samp : register(s0);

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
// Complete 27 Photoshop / CSP Layer Blend Modes (W3C / Adobe PDF Spec)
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
  if (mode == 1) return min(b, s);
  if (mode == 2) return b * s;
  if (mode == 3) return float3(PsColorBurnCh(b.r, s.r), PsColorBurnCh(b.g, s.g), PsColorBurnCh(b.b, s.b));
  if (mode == 4) return saturate(b + s - 1.0);
  if (mode == 5) return (PsLum(s) < PsLum(b)) ? s : b;
  if (mode == 6) return max(b, s);
  if (mode == 7) return b + s - b * s;
  if (mode == 8) return float3(PsColorDodgeCh(b.r, s.r), PsColorDodgeCh(b.g, s.g), PsColorDodgeCh(b.b, s.b));
  if (mode == 9) return saturate(b + s);
  if (mode == 10) return (PsLum(s) > PsLum(b)) ? s : b;
  if (mode == 11) return saturate(b + s * (1.0 + 0.5 * b));
  if (mode == 12) return float3(PsOverlayCh(b.r, s.r), PsOverlayCh(b.g, s.g), PsOverlayCh(b.b, s.b));
  if (mode == 13) return float3(PsSoftLightCh(b.r, s.r), PsSoftLightCh(b.g, s.g), PsSoftLightCh(b.b, s.b));
  if (mode == 14) return float3(PsOverlayCh(s.r, b.r), PsOverlayCh(s.g, b.g), PsOverlayCh(s.b, b.b));
  if (mode == 15) return float3(PsVividLightCh(b.r, s.r), PsVividLightCh(b.g, s.g), PsVividLightCh(b.b, s.b));
  if (mode == 16) return saturate(b + 2.0 * s - 1.0);
  if (mode == 17) return float3(PsPinLightCh(b.r, s.r), PsPinLightCh(b.g, s.g), PsPinLightCh(b.b, s.b));
  if (mode == 18) return step(1.0, b + s);
  if (mode == 19) return abs(b - s);
  if (mode == 20) return b + s - 2.0 * b * s;
  if (mode == 21) return saturate(b - s);
  if (mode == 22) return float3(PsDivideCh(b.r, s.r), PsDivideCh(b.g, s.g), PsDivideCh(b.b, s.b));
  if (mode == 23) return PsSetLum(PsSetSat(s, PsSat(b)), PsLum(b));
  if (mode == 24) return PsSetLum(PsSetSat(b, PsSat(s)), PsLum(b));
  if (mode == 25) return PsSetLum(s, PsLum(b));
  if (mode == 26) return PsSetLum(b, PsLum(s));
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
  return float4(saturate(outRgb), outA);
}

LR_VK_BIND(6, 0)
cbuffer BlitCB : register(b0) {
  float4 u_uvScaleOffset;
  float4 u_blitFlags;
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
    int2 coord = int2(input.svPos.xy) - int2(u_uvScaleOffset.zw);
    return u_tex.Load(int3(coord, 0));
  }
  float2 suv = input.uv * u_uvScaleOffset.xy + u_uvScaleOffset.zw;
  float4 src = float4(0.0, 0.0, 0.0, 0.0);
  if (u_blitFlags.x < 0.5 || (suv.x >= 0.0 && suv.x <= 1.0 && suv.y >= 0.0 && suv.y <= 1.0)) {
    src = u_tex.Sample(u_samp, saturate(suv));
  }
  if (u_blitFlags.z >= 1.5 && u_blitFlags.z < 2.5) {
    uint2 cell = uint2(input.svPos.xy) / max(1u, uint(u_blitFlags.w));
    float3 bg = (((cell.x ^ cell.y) & 1u) != 0u ? u_checkerDark.rgb : u_checkerLight.rgb);
    return float4(saturate(src.rgb + bg * (1.0 - src.a)), 1.0);
  }
  if (u_blitFlags.z >= 2.5) {
    return float4(saturate(src.rgb + u_checkerLight.rgb * (1.0 - src.a)), 1.0);
  }
  return src;
}
