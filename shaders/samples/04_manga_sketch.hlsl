// @name: 日漫网点线稿 (Anime Manga Ink)
// @desc: Sobel 边缘墨线增强、45° 半调漫画网点、可调彩漫/黑白漫保留与暖纸质感
// @param0: 墨线描边强度 = 0.70
// @param1: 网点颗粒密度 = 0.55
// @param2: 原色保留(0黑白-1彩漫) = 0.25
// @param3: 漫纸暖调质感 = 0.45

cbuffer PostCB : register(b0) {
  float4 u_resolution;
  float4 u_time;         // x = sec, y = intensity, z = transparentBg, w = bloomIntensity
  float4 u_params0;
  float4 u_params1;
  float4 u_colorGrade;
  float4 u_outlineColor;
  float4 u_custom;       // x = inkEdge, y = dotDensity, z = colorKeep, w = paperWarmth
};

Texture2D u_scene : register(t0);
Texture2D u_bloom : register(t1);
SamplerState u_samp : register(s0);

struct PSIn {
  float4 svPos : SV_Position;
  float2 uv : TEXCOORD0;
};

float SampleLuma(float2 uv) {
  float4 c = u_scene.Sample(u_samp, saturate(uv));
  if (c.a <= 0.004) return 1.0;
  float3 rgb = saturate(c.rgb / c.a);
  return dot(rgb, float3(0.2126, 0.7152, 0.0722));
}

float4 PSMain(PSIn input) : SV_Target {
  float2 uv = input.uv;
  float2 texel = u_resolution.zw;
  float4 orig = u_scene.Sample(u_samp, uv);

  // Outer silhouette ink border
  float maxA = max(
      max(u_scene.Sample(u_samp, saturate(uv + float2( 2.0, 0.0) * texel)).a,
          u_scene.Sample(u_samp, saturate(uv + float2(-2.0, 0.0) * texel)).a),
      max(u_scene.Sample(u_samp, saturate(uv + float2(0.0,  2.0) * texel)).a,
          u_scene.Sample(u_samp, saturate(uv + float2(0.0, -2.0) * texel)).a));

  if (orig.a <= 0.004) {
    float borderA = saturate(maxA - orig.a) * u_custom.x;
    float4 inkBorder = float4(float3(0.09, 0.10, 0.13) * borderA, borderA);
    return lerp(orig, inkBorder, saturate(u_time.y));
  }

  float3 rgb = saturate(orig.rgb / orig.a);
  float luma = dot(rgb, float3(0.2126, 0.7152, 0.0722));

  // Lightweight 4-tap Sobel-style internal ink line detector
  float lL = SampleLuma(uv + float2(-1.4, 0.0) * texel);
  float lR = SampleLuma(uv + float2( 1.4, 0.0) * texel);
  float lU = SampleLuma(uv + float2(0.0, -1.4) * texel);
  float lD = SampleLuma(uv + float2(0.0,  1.4) * texel);
  float edge = saturate((abs(lR - lL) + abs(lD - lU)) * 2.8 * u_custom.x);

  // 45-degree Ben-Day halftone screentone in midtones & shadows
  float2 px = uv * u_resolution.xy;
  float s = 0.70710678;
  float2 rot = float2(px.x * s - px.y * s, px.x * s + px.y * s);
  float cellPx = lerp(7.0, 3.5, u_custom.y);
  float2 g = frac(rot / cellPx) - 0.5;
  float dotR = saturate((0.88 - luma) * 0.76);
  float dotMask = smoothstep(dotR + 0.07, dotR - 0.07, length(g));

  float3 paper = lerp(float3(0.98, 0.98, 0.98), float3(0.97, 0.94, 0.87), u_custom.w);
  float3 ink = float3(0.08, 0.09, 0.12);

  // Clean highlights stay crisp white paper; mid/dark regions get screentone + ink lines
  float toneMix = luma > 0.86 ? 0.0 : (luma < 0.18 ? 0.94 : dotMask * 0.72);
  float3 bwManga = lerp(paper, ink, saturate(max(toneMix, edge)));

  // Optional colored-comic blend
  float3 colorComic = lerp(rgb * paper, ink, edge * 0.85);
  colorComic = lerp(colorComic, colorComic * 0.74, dotMask * 0.35);

  float3 finalRgb = lerp(bwManga, colorComic, u_custom.z);
  float4 outCol = float4(finalRgb * orig.a, orig.a);
  return lerp(orig, saturate(outCol), saturate(u_time.y));
}
