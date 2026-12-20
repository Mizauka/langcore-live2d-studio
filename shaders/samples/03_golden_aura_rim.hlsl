// @name: 角色流光气场 (Aura Rim Glow)
// @desc: 基于 Alpha 距离场的双层流光气场光环与内边高光（OBS 透明推流视觉利器）
// @param0: 光环扩散半径 = 0.58
// @param1: 发光亮度 = 0.78
// @param2: 霓虹色相(青->紫->粉->金) = 0.22
// @param3: 角色内边高光 = 0.65

cbuffer PostCB : register(b0) {
  float4 u_resolution;
  float4 u_time;         // x = sec, y = intensity, z = transparentBg, w = bloomIntensity
  float4 u_params0;
  float4 u_params1;
  float4 u_colorGrade;
  float4 u_outlineColor;
  float4 u_custom;       // x = radius, y = strength, z = hue, w = innerRim
};

Texture2D u_scene : register(t0);
Texture2D u_bloom : register(t1);
SamplerState u_samp : register(s0);

struct PSIn {
  float4 svPos : SV_Position;
  float2 uv : TEXCOORD0;
};

float3 HueToRgb(float h) {
  float3 p = abs(frac(h + float3(0.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0);
  return saturate(p - 1.0);
}

float4 PSMain(PSIn input) : SV_Target {
  float2 uv = input.uv;
  float2 texel = u_resolution.zw;
  float t = u_time.x;
  float4 orig = u_scene.Sample(u_samp, uv);

  float radiusPx = 3.0 + u_custom.x * 16.0;
  float strength = u_custom.y * 1.45;
  float innerRimAmt = u_custom.w;

  // Dual-ring 8-direction alpha gather (ultra-lightweight 16 taps)
  static const float2 kDirs[8] = {
    float2( 1.0,  0.0), float2(-1.0,  0.0), float2( 0.0,  1.0), float2( 0.0, -1.0),
    float2( 0.7071,  0.7071), float2(-0.7071,  0.7071),
    float2( 0.7071, -0.7071), float2(-0.7071, -0.7071)
  };

  float nearSum = 0.0;
  float farSum = 0.0;
  float nearMin = 1.0;
  [unroll]
  for (int i = 0; i < 8; ++i) {
    float2 d = kDirs[i] * texel;
    float aNear = u_scene.Sample(u_samp, saturate(uv + d * (radiusPx * 0.42))).a;
    float aFar  = u_scene.Sample(u_samp, saturate(uv + d * radiusPx)).a;
    nearSum += aNear;
    farSum += aFar;
    nearMin = min(nearMin, aNear);
  }
  nearSum *= 0.125;
  farSum *= 0.125;

  // Animated vertical gradient aura color
  float baseHue = frac(0.49 + u_custom.z * 0.85 + uv.y * 0.12 + sin(t * 1.2) * 0.03);
  float3 auraColA = HueToRgb(baseHue);
  float3 auraColB = HueToRgb(frac(baseHue + 0.14));
  float pulse = 0.88 + 0.12 * sin(t * 2.8 - uv.y * 6.0);
  float3 auraCol = lerp(auraColA, auraColB, uv.y) * pulse;

  // Soft glowing aura outside silhouette + crisp luminous rim inside silhouette
  float outerAura = saturate((nearSum * 0.85 + farSum * 0.55) * (1.0 - orig.a));
  float innerRim = saturate(orig.a - nearMin) * orig.a;

  float4 outCol = orig;
  outCol.rgb += auraCol * (outerAura * strength * 1.15 + innerRim * innerRimAmt * 0.85);
  outCol.a = saturate(orig.a + outerAura * strength * 0.85);

  if (u_time.w > 0.001) {
    float4 bl = u_bloom.Sample(u_samp, uv) * u_time.w;
    outCol.rgb += bl.rgb;
    outCol.a = saturate(outCol.a + max(bl.r, max(bl.g, bl.b)) * 0.75);
  }

  return lerp(orig, saturate(outCol), saturate(u_time.y));
}
