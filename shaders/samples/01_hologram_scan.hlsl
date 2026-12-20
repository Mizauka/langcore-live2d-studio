// @name: 科幻全息投影 (Sci-Fi Hologram)
// @desc: 青蓝全息着色、动态扫描光带、轮廓菲涅耳边光与轻微信号抖动（透明背景友好）
// @param0: 全息着色强度 = 0.72
// @param1: 扫描波速度 = 0.55
// @param2: 轮廓发光边光 = 0.78
// @param3: 信号抖动频率 = 0.35

cbuffer PostCB : register(b0) {
  float4 u_resolution;   // xy = w, h; zw = 1/w, 1/h
  float4 u_time;         // x = sec, y = intensity, z = transparentBg, w = bloomIntensity
  float4 u_params0;
  float4 u_params1;
  float4 u_colorGrade;
  float4 u_outlineColor;
  float4 u_custom;       // x = tint, y = scanSpeed, z = rimGlow, w = glitch
};

Texture2D u_scene : register(t0);
Texture2D u_bloom : register(t1);
SamplerState u_samp : register(s0);

struct PSIn {
  float4 svPos : SV_Position;
  float2 uv : TEXCOORD0;
};

float Hash11(float p) {
  p = frac(p * 0.1031);
  p *= p + 33.33;
  p *= p + p;
  return frac(p);
}

float4 PSMain(PSIn input) : SV_Target {
  float2 uv = input.uv;
  float t = u_time.x;
  float4 orig = u_scene.Sample(u_samp, uv);

  // Subtle horizontal holographic line jitter
  float glitchAmt = u_custom.w;
  float slice = floor(uv.y * 90.0);
  float gate = step(1.0 - glitchAmt * 0.14, Hash11(slice + floor(t * 9.0) * 13.7));
  float jitterX = (Hash11(slice * 3.1 + floor(t * 18.0)) - 0.5) * 0.018 * glitchAmt * gate;
  float2 suv = saturate(float2(uv.x + jitterX, uv.y));

  float4 s = u_scene.Sample(u_samp, suv);
  float2 texel = u_resolution.zw;

  // Alpha-gradient edge detection for holographic Fresnel rim
  float aL = u_scene.Sample(u_samp, saturate(suv + float2(-2.2, 0.0) * texel)).a;
  float aR = u_scene.Sample(u_samp, saturate(suv + float2( 2.2, 0.0) * texel)).a;
  float aU = u_scene.Sample(u_samp, saturate(suv + float2(0.0, -2.2) * texel)).a;
  float aD = u_scene.Sample(u_samp, saturate(suv + float2(0.0,  2.2) * texel)).a;
  float minA = min(min(aL, aR), min(aU, aD));
  float maxA = max(max(aL, aR), max(aU, aD));

  float innerRim = saturate(s.a - minA);
  float outerHalo = saturate(maxA - s.a) * 0.55;

  float3 rgb = s.a > 0.002 ? saturate(s.rgb / s.a) : float3(0.0, 0.0, 0.0);
  float luma = dot(rgb, float3(0.2126, 0.7152, 0.0722));

  // Cyan/teal sci-fi hologram color palette
  float3 holoBase = lerp(float3(0.04, 0.42, 0.58), float3(0.45, 0.98, 1.0), pow(luma, 0.75));
  float3 graded = lerp(rgb, holoBase, u_custom.x * 0.85);

  // Fine scanlines + traveling bright sweep band
  float scanSpeed = 0.25 + u_custom.y * 1.4;
  float fineLines = 0.82 + 0.18 * sin(uv.y * u_resolution.y * 1.65 - t * 6.0);
  float sweepPos = frac(t * scanSpeed * 0.35);
  float sweepBand = exp(-pow((uv.y - sweepPos) * 14.0, 2.0)) * 0.55;

  float rimGlow = u_custom.z;
  float3 glowCol = float3(0.18, 0.94, 1.0);
  float3 finalRgb = graded * fineLines + glowCol * (sweepBand * s.a + innerRim * rimGlow * 1.15);

  // Semi-translucent hologram body + crisp glowing silhouette
  float bodyA = s.a * lerp(1.0, 0.78 + 0.18 * fineLines + innerRim * 0.25, u_custom.x * 0.65);
  float4 outCol = float4(finalRgb * bodyA, bodyA);
  outCol.rgb += glowCol * outerHalo * rimGlow * 0.95;
  outCol.a = saturate(outCol.a + outerHalo * rimGlow * 0.75);

  if (u_time.w > 0.001) {
    float4 bl = u_bloom.Sample(u_samp, uv) * u_time.w;
    outCol.rgb += bl.rgb;
    outCol.a = saturate(outCol.a + max(bl.r, max(bl.g, bl.b)) * 0.75);
  }

  return lerp(orig, saturate(outCol), saturate(u_time.y));
}
