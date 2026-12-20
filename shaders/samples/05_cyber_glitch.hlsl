// @name: 赛博故障艺术 (Cyber Glitch & RGB Split)
// @desc: 周期性横向切片错位、动态 RGB 色道分离与数字信号闪烁（支持透明背景）
// @param0: 故障触发强度 = 0.65
// @param1: RGB 分离宽度 = 0.60
// @param2: 切片抖动速度 = 0.55
// @param3: 扫描线闪烁 = 0.40

cbuffer PostCB : register(b0) {
  float4 u_resolution;
  float4 u_time;         // x = sec, y = intensity, z = transparentBg, w = bloomIntensity
  float4 u_params0;
  float4 u_params1;
  float4 u_colorGrade;
  float4 u_outlineColor;
  float4 u_custom;       // x = glitchStrength, y = rgbSplit, z = speed, w = scanFlicker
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

  float strength = u_custom.x;
  float speed = 3.0 + u_custom.z * 14.0;
  float tick = floor(t * speed);

  // Burst envelope so glitch pulses rhythmically rather than shaking constantly
  float burst = smoothstep(0.30, 0.92, sin(t * 2.1) * 0.5 + 0.5 + strength * 0.35);

  // Horizontal slice displacement
  float band = floor(uv.y * 28.0);
  float bandRnd = Hash11(band * 17.3 + tick * 7.1);
  float bandActive = step(1.0 - strength * 0.42 * burst, bandRnd);
  float shiftX = (Hash11(band * 43.7 + tick) - 0.5) * 0.055 * strength * bandActive;

  float2 guv = saturate(float2(uv.x + shiftX, uv.y));
  float split = (1.5 + u_custom.y * 9.0 + bandActive * 7.0) * u_resolution.z * (0.45 + 0.55 * burst);

  float4 cR = u_scene.Sample(u_samp, saturate(guv + float2( split, 0.0)));
  float4 cG = u_scene.Sample(u_samp, guv);
  float4 cB = u_scene.Sample(u_samp, saturate(guv + float2(-split, 0.0)));

  float outA = max(cG.a, max(cR.a, cB.a) * 0.85);
  if (outA <= 0.002) {
    return lerp(orig, float4(0.0, 0.0, 0.0, 0.0), saturate(u_time.y));
  }

  float3 uG = cG.a > 0.002 ? saturate(cG.rgb / cG.a) : float3(0.0, 0.0, 0.0);
  float3 uR = cR.a > 0.002 ? saturate(cR.rgb / cR.a) : uG;
  float3 uB = cB.a > 0.002 ? saturate(cB.rgb / cB.a) : uG;
  float3 rgb = float3(uR.r, uG.g, uB.b);

  // Digital cyan/magenta tint flash on displaced bands
  if (bandActive > 0.5) {
    float3 neon = Hash11(band + tick * 3.0) > 0.5 ? float3(0.10, 0.95, 1.0) : float3(1.0, 0.22, 0.72);
    rgb = lerp(rgb, neon, 0.24 * strength);
  }

  // Subtle CRT scanline flicker
  float scan = 0.84 + 0.16 * sin(uv.y * u_resolution.y * 2.2 + t * 18.0);
  rgb *= lerp(1.0, scan, u_custom.w);

  float4 outCol = float4(rgb * outA, outA);
  if (u_time.w > 0.001) {
    float4 bl = u_bloom.Sample(u_samp, uv) * u_time.w;
    outCol.rgb += bl.rgb;
    outCol.a = saturate(outCol.a + max(bl.r, max(bl.g, bl.b)) * 0.75);
  }

  return lerp(orig, saturate(outCol), saturate(u_time.y));
}
