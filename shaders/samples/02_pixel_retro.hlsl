// @name: 16-bit 像素复古 (Pixel Art Retro)
// @desc: 可调像素块大小、16-bit 复古调色量化、清晰锯齿透明边缘与轻微液晶网格
// @param0: 像素颗粒大小 = 0.42
// @param1: 色彩量化层级 = 0.55
// @param2: 复古液晶网格 = 0.28
// @param3: 色彩鲜艳度 = 0.62

cbuffer PostCB : register(b0) {
  float4 u_resolution;   // xy = w, h; zw = 1/w, 1/h
  float4 u_time;         // x = sec, y = intensity, z = transparentBg, w = bloomIntensity
  float4 u_params0;
  float4 u_params1;
  float4 u_colorGrade;
  float4 u_outlineColor;
  float4 u_custom;       // x = pixelSize, y = colorQuant, z = lcdGrid, w = vibrance
};

Texture2D u_scene : register(t0);
Texture2D u_bloom : register(t1);
SamplerState u_samp : register(s0);

struct PSIn {
  float4 svPos : SV_Position;
  float2 uv : TEXCOORD0;
};

float4 PSMain(PSIn input) : SV_Target {
  float2 uv = input.uv;
  float4 orig = u_scene.Sample(u_samp, uv);

  // Snap UVs onto crisp pixel blocks (2px .. 12px)
  float blockPx = floor(2.0 + u_custom.x * 10.0);
  float2 pxCoord = uv * u_resolution.xy;
  float2 cellUv = (floor(pxCoord / blockPx) + 0.5) * blockPx * u_resolution.zw;
  float4 s = u_scene.Sample(u_samp, saturate(cellUv));

  // Crisp alpha edge threshold so pixel-art silhouette stays sharp on OBS
  float a = smoothstep(0.32, 0.52, s.a);
  if (a <= 0.002) {
    return lerp(orig, float4(0.0, 0.0, 0.0, 0.0), saturate(u_time.y));
  }

  float3 rgb = saturate(s.rgb / max(s.a, 0.002));

  // Retro palette quantization + tiny Bayer-like ordered dither
  float2 cellIdx = floor(pxCoord / blockPx);
  float bayer = frac(dot(fmod(cellIdx, 2.0), float2(0.5, 0.25))) - 0.375;
  float levels = lerp(24.0, 6.0, u_custom.y);
  rgb = saturate(floor(rgb * levels + 0.5 + bayer * 0.35) / levels);

  // Vibrance boost
  float luma = dot(rgb, float3(0.2126, 0.7152, 0.0722));
  float sat = 0.85 + u_custom.w * 0.65;
  rgb = saturate(lerp(float3(luma, luma, luma), rgb, sat));

  // Optional subtle pixel-cell LCD grid
  if (u_custom.z > 0.01 && blockPx >= 3.0) {
    float2 f = frac(pxCoord / blockPx);
    float border = step(0.10, f.x) * step(0.10, f.y);
    rgb *= lerp(1.0, 0.82 + 0.18 * border, u_custom.z);
  }

  float4 outCol = float4(rgb * a, a);
  return lerp(orig, outCol, saturate(u_time.y));
}
