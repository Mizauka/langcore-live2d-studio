#include "langrig_postfx.hpp"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace langrig {

namespace {

using Microsoft::WRL::ComPtr;
using json = nlohmann::json;

struct alignas(16) PostCBData {
  float resolution[4];    // xy = w, h; zw = 1/w, 1/h
  float time[4];          // x = elapsedSec, y = intensity, z = transparentBg (0/1), w = bloomIntensity
  float params0[4];       // x = bloomThreshold, y = bloomRadius, z = outlineWidth, w = outlineGlow
  float params1[4];       // x = chromaticAberration, y = scanlineIntensity, z = vignette, w = grain
  float colorGrade[4];    // x = saturation, y = contrast, z = temperature, w = halftone
  float outlineColor[4];  // rgb = outline color, a = 1
  float custom[4];        // customParams[0..3]
};

struct alignas(16) BlurCBData {
  float texelDir[4];  // xy = step direction in UV space, z = threshold, w = unused
};

static const char* kFullscreenVsSource = R"HLSL(
struct PSIn {
  float4 svPos : SV_Position;
  float2 uv : TEXCOORD0;
};

PSIn VSMain(uint id : SV_VertexID) {
  PSIn o;
  o.uv = float2((id << 1) & 2, id & 2);
  o.svPos = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
  return o;
}
)HLSL";

// 1/4-res bright-pass threshold + 4-tap box downsample (premultiplied alpha safe!)
static const char* kBloomExtractPsSource = R"HLSL(
cbuffer BlurCB : register(b0) {
  float4 u_texelDir; // xy = source texel size, z = threshold, w = knee
};
Texture2D u_src : register(t0);
SamplerState u_samp : register(s0);

struct PSIn {
  float4 svPos : SV_Position;
  float2 uv : TEXCOORD0;
};

float4 SampleBright(float2 uv, float thr, float knee) {
  float4 c = u_src.Sample(u_samp, uv);
  if (c.a <= 0.004) return float4(0.0, 0.0, 0.0, 0.0);
  float3 rgb = saturate(c.rgb / c.a);
  float luma = dot(rgb, float3(0.2126, 0.7152, 0.0722));
  float soft = clamp(luma - thr + knee, 0.0, 2.0 * knee);
  soft = (soft * soft) / max(4.0 * knee, 1e-4);
  float contrib = max(soft, luma - thr) / max(luma, 1e-4);
  float3 br = rgb * saturate(contrib) * c.a;
  return float4(br, max(br.r, max(br.g, br.b)));
}

float4 PSMain(PSIn input) : SV_Target {
  float2 d = u_texelDir.xy;
  float thr = u_texelDir.z;
  float knee = max(0.08, u_texelDir.w);
  float4 s0 = SampleBright(input.uv + float2(-d.x, -d.y), thr, knee);
  float4 s1 = SampleBright(input.uv + float2( d.x, -d.y), thr, knee);
  float4 s2 = SampleBright(input.uv + float2(-d.x,  d.y), thr, knee);
  float4 s3 = SampleBright(input.uv + float2( d.x,  d.y), thr, knee);
  return (s0 + s1 + s2 + s3) * 0.25;
}
)HLSL";

// Lightweight 9-tap (5 bilinear fetch) separable Gaussian blur
static const char* kBloomBlurPsSource = R"HLSL(
cbuffer BlurCB : register(b0) {
  float4 u_texelDir; // xy = blur step vector in UV space
};
Texture2D u_src : register(t0);
SamplerState u_samp : register(s0);

struct PSIn {
  float4 svPos : SV_Position;
  float2 uv : TEXCOORD0;
};

float4 PSMain(PSIn input) : SV_Target {
  float2 d = u_texelDir.xy;
  float4 sum = u_src.Sample(u_samp, input.uv) * 0.227027;
  sum += u_src.Sample(u_samp, input.uv + d * 1.384615) * 0.316216;
  sum += u_src.Sample(u_samp, input.uv - d * 1.384615) * 0.316216;
  sum += u_src.Sample(u_samp, input.uv + d * 3.230769) * 0.070270;
  sum += u_src.Sample(u_samp, input.uv - d * 3.230769) * 0.070270;
  return sum;
}
)HLSL";

// Lightweight single-pass Uber Post-Process Shader (premultiplied RGBA & OBS transparent safe!)
static const char* kUberPostPsSource = R"HLSL(
cbuffer PostCB : register(b0) {
  float4 u_resolution;   // xy = w, h; zw = 1/w, 1/h
  float4 u_time;         // x = sec, y = intensity, z = transparentBg, w = bloomIntensity
  float4 u_params0;      // x = bloomThreshold, y = bloomRadius, z = outlineWidth, w = outlineGlow
  float4 u_params1;      // x = chromaticAberration, y = scanlineIntensity, z = vignette, w = grain
  float4 u_colorGrade;   // x = saturation, y = contrast, z = temperature, w = halftone
  float4 u_outlineColor; // rgb = outline color
  float4 u_custom;       // p0..p3
};

Texture2D u_scene : register(t0);
Texture2D u_bloom : register(t1);
SamplerState u_samp : register(s0);

struct PSIn {
  float4 svPos : SV_Position;
  float2 uv : TEXCOORD0;
};

float Hash12(float2 p) {
  float3 p3 = frac(float3(p.xyx) * 0.1031);
  p3 += dot(p3, p3.yzx + 33.33);
  return frac((p3.x + p3.y) * p3.z);
}

float4 PSMain(PSIn input) : SV_Target {
  float2 uv = input.uv;
  float2 texel = u_resolution.zw;
  float4 orig = u_scene.Sample(u_samp, uv);
  float4 base = orig;

  // 1. Radial Chromatic Aberration (alpha-safe)
  float caPx = u_params1.x;
  if (caPx > 0.01) {
    float2 dir = (uv - 0.5) * 2.0;
    float2 shift = dir * caPx * texel;
    float4 cR = u_scene.Sample(u_samp, saturate(uv + shift));
    float4 cB = u_scene.Sample(u_samp, saturate(uv - shift));
    float aMax = max(base.a, max(cR.a, cB.a));
    if (aMax > 0.002) {
      float3 uG = base.a > 0.002 ? saturate(base.rgb / base.a) : float3(0, 0, 0);
      float3 uR = cR.a > 0.002 ? saturate(cR.rgb / cR.a) : uG;
      float3 uB = cB.a > 0.002 ? saturate(cB.rgb / cB.a) : uG;
      float outA = max(base.a, (cR.a + cB.a) * 0.5);
      base = float4(float3(uR.r, uG.g, uB.b) * outA, outA);
    }
  }

  float a = base.a;
  float3 rgb = a > 0.002 ? saturate(base.rgb / a) : float3(0.0, 0.0, 0.0);

  // 2. Color Grading (Temperature, Contrast, Saturation)
  float sat = u_colorGrade.x;
  float con = u_colorGrade.y;
  float temp = u_colorGrade.z;
  if (a > 0.002) {
    if (abs(temp) > 0.001) {
      rgb.r = saturate(rgb.r + temp * 0.11);
      rgb.g = saturate(rgb.g + temp * 0.02);
      rgb.b = saturate(rgb.b - temp * 0.11);
    }
    if (abs(con - 1.0) > 0.001) {
      rgb = saturate((rgb - 0.5) * con + 0.5);
    }
    if (abs(sat - 1.0) > 0.001) {
      float luma = dot(rgb, float3(0.2126, 0.7152, 0.0722));
      rgb = saturate(lerp(float3(luma, luma, luma), rgb, sat));
    }
  }

  // 3. Manga Screentone Halftone Dots
  float ht = u_colorGrade.w;
  if (ht > 0.01 && a > 0.004) {
    float luma = dot(rgb, float3(0.2126, 0.7152, 0.0722));
    float2 px = uv * u_resolution.xy;
    float s = 0.70710678;
    float2 rot = float2(px.x * s - px.y * s, px.x * s + px.y * s);
    float cell = 5.0;
    float2 grid = frac(rot / cell) - 0.5;
    float dist = length(grid);
    float dotR = saturate((1.0 - luma) * 0.72);
    float ink = smoothstep(dotR + 0.06, dotR - 0.06, dist);
    float3 mangaCol = lerp(float3(0.96, 0.95, 0.92), float3(0.10, 0.11, 0.14), ink);
    // Preserve subtle original tint at lower halftone strengths
    rgb = lerp(rgb, mangaCol, ht * 0.82);
  }

  // 4. Scanlines (CRT / Cyber)
  float scan = u_params1.y;
  if (scan > 0.005 && a > 0.002) {
    float lineWave = 0.5 + 0.5 * sin(uv.y * u_resolution.y * 3.14159265 + u_time.x * 2.5);
    float mask = lerp(1.0, 0.74 + 0.26 * lineWave, scan);
    rgb *= mask;
  }

  // 5. Film Grain
  float grainAmt = u_params1.w;
  if (grainAmt > 0.002 && a > 0.002) {
    float n = Hash12(floor(uv * u_resolution.xy) + frac(u_time.x * 37.0) * 191.0) - 0.5;
    rgb = saturate(rgb + n * grainAmt);
  }

  // 6. Vignette (safe on transparent OBS backgrounds, seamless corner darken on opaque backdrops!)
  float vig = u_params1.z;
  float vigBgDark = 0.0;
  if (vig > 0.005) {
    float2 p = (uv - 0.5) * 2.0;
    float r2 = dot(p, p);
    float vFactor = saturate(1.0 - r2 * 0.42 * vig);
    if (a > 0.002) {
      rgb *= lerp(1.0, vFactor, u_time.z > 0.5 ? 0.55 : 1.0);
    }
    if (u_time.z < 0.5) {
      vigBgDark = saturate((1.0 - vFactor) * 0.85);
    }
  }

  float4 outCol = float4(rgb * a, a);

  // 7. Alpha-Edge Character Outline / Glowing Rim Aura (works over transparent OBS!)
  float outW = u_params0.z;
  if (outW > 0.05) {
    static const float2 kDirs[8] = {
      float2( 1.0,  0.0), float2(-1.0,  0.0), float2( 0.0,  1.0), float2( 0.0, -1.0),
      float2( 0.7071,  0.7071), float2(-0.7071,  0.7071),
      float2( 0.7071, -0.7071), float2(-0.7071, -0.7071)
    };
    float maxA = 0.0;
    float minA = 1.0;
    float avgA = 0.0;
    [unroll]
    for (int i = 0; i < 8; ++i) {
      float na = u_scene.Sample(u_samp, saturate(uv + kDirs[i] * outW * texel)).a;
      maxA = max(maxA, na);
      minA = min(minA, na);
      avgA += na;
    }
    avgA *= 0.125;

    float glowMode = saturate(u_params0.w);
    float3 olCol = u_outlineColor.rgb;
    if (glowMode < 0.5) {
      // Crisp cel/sticker outer outline placed cleanly behind the character
      float outerMask = saturate(maxA - a);
      float4 olPremul = float4(olCol * outerMask, outerMask);
      outCol = outCol + olPremul * (1.0 - outCol.a);
    } else {
      // Soft glowing aura halo + subtle inner rim highlight
      float outerHalo = saturate(avgA * 1.45 - a * 0.65) * (1.0 - a);
      float innerRim = saturate(1.0 - minA) * a * 0.45;
      float glowA = saturate(outerHalo * 0.95);
      outCol.rgb += olCol * (outerHalo * 1.15 + innerRim);
      outCol.a = saturate(outCol.a + glowA * 0.85);
    }
  }

  // 8. Additive 1/4-Res Bloom (emits alpha cleanly for transparent OBS!)
  float bloomAmt = u_time.w;
  if (bloomAmt > 0.001) {
    float4 bl = u_bloom.Sample(u_samp, uv) * bloomAmt;
    float blLuma = max(bl.r, max(bl.g, bl.b));
    outCol.rgb += bl.rgb;
    outCol.a = saturate(outCol.a + blLuma * 0.80);
  }

  // Blend subtle dark vignette UNDER character/glow on opaque backdrops only
  if (vigBgDark > 0.001) {
    outCol.a = saturate(outCol.a + vigBgDark * (1.0 - outCol.a));
  }

  outCol = saturate(outCol);
  return lerp(orig, outCol, saturate(u_time.y));
}
)HLSL";

std::string TrimStr(std::string s) {
  auto isWs = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
  while (!s.empty() && isWs(static_cast<unsigned char>(s.back()))) s.pop_back();
  size_t i = 0;
  while (i < s.size() && isWs(static_cast<unsigned char>(s[i]))) ++i;
  if (i > 0) s.erase(0, i);
  return s;
}

bool ParseHexRgb(const std::string& hex, float& r, float& g, float& b) {
  std::string s = hex;
  if (!s.empty() && s[0] == '#') s.erase(0, 1);
  if (s.size() != 6) return false;
  try {
    const unsigned long v = std::stoul(s, nullptr, 16);
    r = static_cast<float>((v >> 16) & 0xFF) / 255.0f;
    g = static_cast<float>((v >> 8) & 0xFF) / 255.0f;
    b = static_cast<float>(v & 0xFF) / 255.0f;
    return true;
  } catch (...) {
    return false;
  }
}

std::string RgbToHex(float r, float g, float b) {
  auto toByte = [](float v) -> int {
    return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
  };
  char buf[16] = {};
  std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", toByte(r), toByte(g), toByte(b));
  return std::string(buf);
}

bool CompileShaderMemory(
    const char* src,
    size_t srcLen,
    const char* entry,
    const char* target,
    ComPtr<ID3DBlob>& outBlob,
    std::string* outError) {
  ComPtr<ID3DBlob> errBlob;
  const UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
  const HRESULT hr = D3DCompile(
      src, srcLen, nullptr, nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
      entry, target, flags, 0, &outBlob, &errBlob);
  if (FAILED(hr) || !outBlob) {
    if (outError) {
      if (errBlob && errBlob->GetBufferPointer()) {
        *outError = TrimStr(std::string(
            static_cast<const char*>(errBlob->GetBufferPointer()),
            errBlob->GetBufferSize()));
      } else {
        *outError = "HLSL_COMPILE_FAILED";
      }
    }
    return false;
  }
  return true;
}

}  // namespace

void PostFxPipeline::ApplyPresetDefaults(const std::string& preset, PostFxConfig& cfg) {
  cfg.preset = preset;
  cfg.customShaderPath.clear();
  cfg.intensity = 1.0f;
  cfg.bloomIntensity = 0.0f;
  cfg.bloomThreshold = 0.72f;
  cfg.bloomRadius = 1.25f;
  cfg.outlineWidth = 0.0f;
  cfg.outlineGlow = 0.0f;
  cfg.outlineR = 0.14f;
  cfg.outlineG = 0.86f;
  cfg.outlineB = 0.90f;
  cfg.chromaticAberration = 0.0f;
  cfg.scanlineIntensity = 0.0f;
  cfg.vignette = 0.0f;
  cfg.saturation = 1.0f;
  cfg.contrast = 1.0f;
  cfg.temperature = 0.0f;
  cfg.grain = 0.0f;
  cfg.halftone = 0.0f;

  if (preset == "none" || preset.empty()) {
    cfg.preset = "none";
    cfg.enabled = false;
  } else if (preset == "anime_bloom") {
    cfg.enabled = true;
    cfg.bloomIntensity = 0.36f;
    cfg.bloomThreshold = 0.80f;
    cfg.bloomRadius = 1.65f;
    cfg.outlineWidth = 1.8f;
    cfg.outlineGlow = 1.0f;
    cfg.outlineR = 0.42f;
    cfg.outlineG = 0.92f;
    cfg.outlineB = 0.96f;
    cfg.saturation = 1.10f;
    cfg.contrast = 1.04f;
    cfg.temperature = 0.06f;
  } else if (preset == "cyber_neon") {
    cfg.enabled = true;
    cfg.bloomIntensity = 0.48f;
    cfg.bloomThreshold = 0.74f;
    cfg.bloomRadius = 1.80f;
    cfg.outlineWidth = 2.6f;
    cfg.outlineGlow = 1.0f;
    cfg.outlineR = 0.08f;
    cfg.outlineG = 0.94f;
    cfg.outlineB = 0.96f;
    cfg.chromaticAberration = 2.4f;
    cfg.scanlineIntensity = 0.34f;
    cfg.saturation = 1.20f;
    cfg.contrast = 1.10f;
    cfg.temperature = -0.16f;
  } else if (preset == "crt_retro") {
    cfg.enabled = true;
    cfg.bloomIntensity = 0.24f;
    cfg.bloomThreshold = 0.80f;
    cfg.bloomRadius = 1.25f;
    cfg.chromaticAberration = 2.0f;
    cfg.scanlineIntensity = 0.65f;
    cfg.vignette = 0.52f;
    cfg.saturation = 1.08f;
    cfg.contrast = 1.10f;
    cfg.temperature = 0.14f;
    cfg.grain = 0.09f;
  } else if (preset == "manga_ink") {
    cfg.enabled = true;
    cfg.outlineWidth = 2.4f;
    cfg.outlineGlow = 0.0f;
    cfg.outlineR = 0.09f;
    cfg.outlineG = 0.10f;
    cfg.outlineB = 0.13f;
    cfg.halftone = 0.85f;
    cfg.contrast = 1.25f;
    cfg.saturation = 0.18f;
    cfg.grain = 0.04f;
  } else if (preset == "dreamy_pastel") {
    cfg.enabled = true;
    cfg.bloomIntensity = 0.44f;
    cfg.bloomThreshold = 0.78f;
    cfg.bloomRadius = 2.15f;
    cfg.outlineWidth = 1.8f;
    cfg.outlineGlow = 1.0f;
    cfg.outlineR = 1.00f;
    cfg.outlineG = 0.78f;
    cfg.outlineB = 0.90f;
    cfg.vignette = 0.25f;
    cfg.saturation = 0.92f;
    cfg.contrast = 0.94f;
    cfg.temperature = 0.16f;
  }
}

bool PostFxPipeline::Initialize(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const std::filesystem::path& exeDir) {
  Shutdown();
  device_ = device;
  context_ = context;
  exeDir_ = exeDir;
  if (!device_ || !context_) return false;
  return CreatePipelineObjects();
}

void PostFxPipeline::Shutdown() {
  ReleaseTargets();
  customPs_.Reset();
  zeroSrv_.Reset();
  zeroTex_.Reset();
  dsDisabled_.Reset();
  blendAlphaOver_.Reset();
  blendReplace_.Reset();
  rastState_.Reset();
  samplerClamp_.Reset();
  blurCb_.Reset();
  postCb_.Reset();
  uberPostPs_.Reset();
  bloomBlurPs_.Reset();
  bloomExtractPs_.Reset();
  fullscreenVs_.Reset();
  device_ = nullptr;
  context_ = nullptr;
}

bool PostFxPipeline::CreatePipelineObjects() {
  ComPtr<ID3DBlob> vsBlob, exBlob, blBlob, ubBlob;
  if (!CompileShaderMemory(kFullscreenVsSource, std::strlen(kFullscreenVsSource), "VSMain", "vs_5_0", vsBlob, nullptr)) return false;
  if (!CompileShaderMemory(kBloomExtractPsSource, std::strlen(kBloomExtractPsSource), "PSMain", "ps_5_0", exBlob, nullptr)) return false;
  if (!CompileShaderMemory(kBloomBlurPsSource, std::strlen(kBloomBlurPsSource), "PSMain", "ps_5_0", blBlob, nullptr)) return false;
  if (!CompileShaderMemory(kUberPostPsSource, std::strlen(kUberPostPsSource), "PSMain", "ps_5_0", ubBlob, nullptr)) return false;

  if (FAILED(device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &fullscreenVs_))) return false;
  if (FAILED(device_->CreatePixelShader(exBlob->GetBufferPointer(), exBlob->GetBufferSize(), nullptr, &bloomExtractPs_))) return false;
  if (FAILED(device_->CreatePixelShader(blBlob->GetBufferPointer(), blBlob->GetBufferSize(), nullptr, &bloomBlurPs_))) return false;
  if (FAILED(device_->CreatePixelShader(ubBlob->GetBufferPointer(), ubBlob->GetBufferSize(), nullptr, &uberPostPs_))) return false;

  D3D11_BUFFER_DESC cbd = {};
  cbd.Usage = D3D11_USAGE_DYNAMIC;
  cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
  cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  cbd.ByteWidth = sizeof(PostCBData);
  if (FAILED(device_->CreateBuffer(&cbd, nullptr, &postCb_))) return false;

  cbd.ByteWidth = sizeof(BlurCBData);
  if (FAILED(device_->CreateBuffer(&cbd, nullptr, &blurCb_))) return false;

  D3D11_SAMPLER_DESC sd = {};
  sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
  sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
  sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
  sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
  sd.MaxLOD = D3D11_FLOAT32_MAX;
  if (FAILED(device_->CreateSamplerState(&sd, &samplerClamp_))) return false;

  D3D11_RASTERIZER_DESC rd = {};
  rd.FillMode = D3D11_FILL_SOLID;
  rd.CullMode = D3D11_CULL_NONE;
  if (FAILED(device_->CreateRasterizerState(&rd, &rastState_))) return false;

  D3D11_BLEND_DESC bd = {};
  bd.RenderTarget[0].BlendEnable = FALSE;
  bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
  if (FAILED(device_->CreateBlendState(&bd, &blendReplace_))) return false;

  D3D11_BLEND_DESC ab = {};
  ab.RenderTarget[0].BlendEnable = TRUE;
  ab.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
  ab.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
  ab.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
  ab.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
  ab.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
  ab.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
  ab.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
  if (FAILED(device_->CreateBlendState(&ab, &blendAlphaOver_))) return false;

  D3D11_DEPTH_STENCIL_DESC dsd = {};
  dsd.DepthEnable = FALSE;
  dsd.StencilEnable = FALSE;
  if (FAILED(device_->CreateDepthStencilState(&dsd, &dsDisabled_))) return false;

  // 1x1 transparent black fallback texture bound to u_bloom when bloom is disabled
  const uint32_t zeroPixel = 0;
  D3D11_TEXTURE2D_DESC zd = {};
  zd.Width = 1;
  zd.Height = 1;
  zd.MipLevels = 1;
  zd.ArraySize = 1;
  zd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  zd.SampleDesc.Count = 1;
  zd.Usage = D3D11_USAGE_IMMUTABLE;
  zd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  D3D11_SUBRESOURCE_DATA zInit = {&zeroPixel, 4, 0};
  if (FAILED(device_->CreateTexture2D(&zd, &zInit, &zeroTex_))) return false;
  if (FAILED(device_->CreateShaderResourceView(zeroTex_.Get(), nullptr, &zeroSrv_))) return false;

  return true;
}

void PostFxPipeline::ReleaseTargets() {
  for (auto& slot : targetPool_) {
    slot = {};
  }
  nextEvictSlot_ = 0;
}

uint64_t PostFxPipeline::GetAllocatedVramBytes() const {
  uint64_t total = 0;
  for (const auto& ts : targetPool_) {
    if (ts.sceneTex) {
      total += static_cast<uint64_t>(ts.w) * ts.h * 4ull;
    }
    if (ts.bloomTexA) {
      total += static_cast<uint64_t>(ts.bloomW) * ts.bloomH * 4ull;
    }
    if (ts.bloomTexB) {
      total += static_cast<uint64_t>(ts.bloomW) * ts.bloomH * 4ull;
    }
  }
  return total;
}

void PostFxPipeline::ReleaseUnusedTargets(
    uint32_t keepW1, uint32_t keepH1, uint32_t keepW2, uint32_t keepH2) {
  for (auto& ts : targetPool_) {
    if (!ts.sceneTex) continue;
    const bool keep1 = (keepW1 > 0 && keepH1 > 0 && ts.w == keepW1 && ts.h == keepH1);
    const bool keep2 = (keepW2 > 0 && keepH2 > 0 && ts.w == keepW2 && ts.h == keepH2);
    if (!keep1 && !keep2) {
      ts = {};
    }
  }
}

bool PostFxPipeline::EnsureTargetSet(TargetSet& ts, uint32_t w, uint32_t h, bool needBloom) {
  if (!device_ || w == 0 || h == 0) return false;
  if (ts.w != w || ts.h != h || !ts.sceneTex || !ts.sceneRtv || !ts.sceneSrv) {
    ts = {};
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w;
    td.Height = h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &ts.sceneTex))) return false;
    if (FAILED(device_->CreateRenderTargetView(ts.sceneTex.Get(), nullptr, &ts.sceneRtv))) return false;
    if (FAILED(device_->CreateShaderResourceView(ts.sceneTex.Get(), nullptr, &ts.sceneSrv))) return false;
    ts.w = w;
    ts.h = h;
  }

  if (needBloom) {
    const uint32_t bw = std::max(1u, w / 4);
    const uint32_t bh = std::max(1u, h / 4);
    if (ts.bloomW != bw || ts.bloomH != bh || !ts.bloomTexA || !ts.bloomTexB) {
      ts.bloomTexA.Reset(); ts.bloomRtvA.Reset(); ts.bloomSrvA.Reset();
      ts.bloomTexB.Reset(); ts.bloomRtvB.Reset(); ts.bloomSrvB.Reset();
      D3D11_TEXTURE2D_DESC bd = {};
      bd.Width = bw;
      bd.Height = bh;
      bd.MipLevels = 1;
      bd.ArraySize = 1;
      bd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      bd.SampleDesc.Count = 1;
      bd.Usage = D3D11_USAGE_DEFAULT;
      bd.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
      if (FAILED(device_->CreateTexture2D(&bd, nullptr, &ts.bloomTexA))) return false;
      if (FAILED(device_->CreateRenderTargetView(ts.bloomTexA.Get(), nullptr, &ts.bloomRtvA))) return false;
      if (FAILED(device_->CreateShaderResourceView(ts.bloomTexA.Get(), nullptr, &ts.bloomSrvA))) return false;
      if (FAILED(device_->CreateTexture2D(&bd, nullptr, &ts.bloomTexB))) return false;
      if (FAILED(device_->CreateRenderTargetView(ts.bloomTexB.Get(), nullptr, &ts.bloomRtvB))) return false;
      if (FAILED(device_->CreateShaderResourceView(ts.bloomTexB.Get(), nullptr, &ts.bloomSrvB))) return false;
      ts.bloomW = bw;
      ts.bloomH = bh;
    }
  } else if (ts.bloomTexA || ts.bloomTexB) {
    // Reclaim bloom textures immediately when bloom is turned off
    ts.bloomTexA.Reset(); ts.bloomRtvA.Reset(); ts.bloomSrvA.Reset();
    ts.bloomTexB.Reset(); ts.bloomRtvB.Reset(); ts.bloomSrvB.Reset();
    ts.bloomW = 0;
    ts.bloomH = 0;
  }
  return true;
}

bool PostFxPipeline::NeedsBloom() const {
  return cfg_.bloomIntensity > 0.001f;
}

bool PostFxPipeline::IsActive(bool isObsPass) const {
  if (!device_ || !context_ || !fullscreenVs_ || !uberPostPs_) return false;
  if (!cfg_.enabled) return false;
  if (isObsPass && !cfg_.applyToObs) return false;
  if (cfg_.intensity <= 0.001f) return false;
  if (customPs_ && !cfg_.customShaderPath.empty()) return true;
  return (cfg_.bloomIntensity > 0.001f ||
          cfg_.outlineWidth > 0.05f ||
          cfg_.chromaticAberration > 0.01f ||
          cfg_.scanlineIntensity > 0.005f ||
          cfg_.vignette > 0.005f ||
          cfg_.grain > 0.002f ||
          cfg_.halftone > 0.01f ||
          std::fabs(cfg_.saturation - 1.0f) > 0.005f ||
          std::fabs(cfg_.contrast - 1.0f) > 0.005f ||
          std::fabs(cfg_.temperature) > 0.005f);
}

std::filesystem::path PostFxPipeline::ResolveSamplesDir() const {
  std::error_code ec;
  const std::vector<std::filesystem::path> candidates = {
      exeDir_ / L"shaders" / L"samples",
      exeDir_ / L".." / L"shaders" / L"samples",
      exeDir_ / L".." / L".." / L".." / L".." / L".." / L".." / L"shaders" / L"samples",
      std::filesystem::current_path(ec) / L"shaders" / L"samples",
  };
  for (const auto& dir : candidates) {
    if (std::filesystem::is_directory(dir, ec)) {
      auto canon = std::filesystem::weakly_canonical(dir, ec);
      return ec ? dir : canon;
    }
  }
  return exeDir_ / L"shaders" / L"samples";
}

std::filesystem::path PostFxPipeline::ResolveShaderPath(const std::string& rawPath) const {
  if (rawPath.empty()) return {};
  std::error_code ec;
  std::filesystem::path p = std::filesystem::u8path(rawPath);
  if (std::filesystem::is_regular_file(p, ec)) {
    auto c = std::filesystem::weakly_canonical(p, ec);
    return ec ? p : c;
  }
  // Allow short sample ID or filename lookup inside shaders/samples/
  const auto samplesDir = ResolveSamplesDir();
  std::vector<std::filesystem::path> tries = {
      samplesDir / p,
      samplesDir / std::filesystem::u8path(rawPath + ".hlsl"),
      exeDir_ / L"shaders" / p,
  };
  for (const auto& cand : tries) {
    if (std::filesystem::is_regular_file(cand, ec)) {
      auto c = std::filesystem::weakly_canonical(cand, ec);
      return ec ? cand : c;
    }
  }
  return p;
}

ShaderSampleInfo PostFxPipeline::ParseSampleMetadata(const std::filesystem::path& path) {
  ShaderSampleInfo info;
  const auto stemU8 = path.stem().u8string();
  info.id = std::string(stemU8.begin(), stemU8.end());
  info.name = info.id;
  const auto pathU8 = path.u8string();
  info.path = std::string(pathU8.begin(), pathU8.end());

  std::ifstream ifs(path);
  if (!ifs) return info;
  std::string line;
  int linesRead = 0;
  while (linesRead++ < 24 && std::getline(ifs, line)) {
    std::string trimmed = TrimStr(line);
    if (trimmed.rfind("//", 0) != 0) continue;
    trimmed = TrimStr(trimmed.substr(2));
    auto extractTag = [&](const char* tag, std::string& outVal) -> bool {
      const size_t n = std::strlen(tag);
      if (trimmed.size() > n && trimmed.compare(0, n, tag) == 0) {
        outVal = TrimStr(trimmed.substr(n));
        return true;
      }
      return false;
    };
    std::string val;
    if (extractTag("@name:", val)) {
      if (!val.empty()) info.name = val;
    } else if (extractTag("@desc:", val)) {
      info.description = val;
    } else {
      for (int p = 0; p < 4; ++p) {
        const std::string tag = "@param" + std::to_string(p) + ":";
        if (extractTag(tag.c_str(), val) && !val.empty()) {
          // Optional "=0.65" default value suffix: "// @param0: Glow Radius = 0.60"
          const auto eq = val.rfind('=');
          if (eq != std::string::npos) {
            const std::string lbl = TrimStr(val.substr(0, eq));
            const std::string numStr = TrimStr(val.substr(eq + 1));
            if (!lbl.empty()) info.paramLabels[p] = lbl;
            try {
              info.defaultParams[p] = std::clamp(std::stof(numStr), 0.0f, 1.0f);
            } catch (...) {}
          } else {
            info.paramLabels[p] = val;
          }
        }
      }
    }
  }
  return info;
}

std::vector<ShaderSampleInfo> PostFxPipeline::DiscoverSamples() const {
  std::vector<ShaderSampleInfo> out;
  std::error_code ec;
  const auto dir = ResolveSamplesDir();
  if (!std::filesystem::is_directory(dir, ec)) return out;
  for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (!entry.is_regular_file(ec)) continue;
    auto ext = entry.path().extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });
    if (ext != ".hlsl") continue;
    out.push_back(ParseSampleMetadata(entry.path()));
  }
  std::sort(out.begin(), out.end(), [](const ShaderSampleInfo& a, const ShaderSampleInfo& b) {
    return a.id < b.id;
  });
  return out;
}

bool PostFxPipeline::CompileCustomShaderFromPath(const std::filesystem::path& shaderPath, std::string* outError) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(shaderPath, ec)) {
    customShaderError_ = "SHADER_FILE_NOT_FOUND";
    if (outError) *outError = customShaderError_;
    return false;
  }

  std::ifstream ifs(shaderPath, std::ios::binary);
  if (!ifs) {
    customShaderError_ = "SHADER_OPEN_FAILED";
    if (outError) *outError = customShaderError_;
    return false;
  }
  std::ostringstream ss;
  ss << ifs.rdbuf();
  const std::string src = ss.str();

  ComPtr<ID3DBlob> psBlob;
  std::string compileErr;
  if (!CompileShaderMemory(src.data(), src.size(), "PSMain", "ps_5_0", psBlob, &compileErr)) {
    customShaderError_ = compileErr;
    if (outError) *outError = customShaderError_;
    return false;
  }

  ComPtr<ID3D11PixelShader> nextPs;
  if (FAILED(device_->CreatePixelShader(
          psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &nextPs)) || !nextPs) {
    customShaderError_ = "CREATE_PIXEL_SHADER_FAILED";
    if (outError) *outError = customShaderError_;
    return false;
  }

  const auto meta = ParseSampleMetadata(shaderPath);
  customPs_ = nextPs;
  resolvedCustomPath_ = shaderPath;
  lastCustomWriteTime_ = std::filesystem::last_write_time(shaderPath, ec);
  customShaderName_ = meta.name;
  customParamLabels_ = meta.paramLabels;
  customShaderError_.clear();
  customShaderReloadCount_++;
  return true;
}

bool PostFxPipeline::ReloadCustomShader(std::string* outError) {
  if (cfg_.customShaderPath.empty()) {
    customPs_.Reset();
    resolvedCustomPath_.clear();
    customShaderName_.clear();
    customShaderError_.clear();
    return true;
  }
  const auto resolved = ResolveShaderPath(cfg_.customShaderPath);
  return CompileCustomShaderFromPath(resolved, outError);
}

bool PostFxPipeline::CheckHotReload() {
  if (resolvedCustomPath_.empty() || !cfg_.enabled) return false;
  std::error_code ec;
  if (!std::filesystem::is_regular_file(resolvedCustomPath_, ec)) return false;
  const auto wt = std::filesystem::last_write_time(resolvedCustomPath_, ec);
  if (ec || wt == lastCustomWriteTime_) return false;
  lastCustomWriteTime_ = wt;
  return CompileCustomShaderFromPath(resolvedCustomPath_, nullptr);
}

bool PostFxPipeline::SetConfig(const PostFxConfig& cfg, std::string* outError) {
  const std::string prevShader = cfg_.customShaderPath;
  cfg_ = cfg;
  cfg_.intensity = std::clamp(cfg_.intensity, 0.0f, 1.0f);
  cfg_.bloomIntensity = std::clamp(cfg_.bloomIntensity, 0.0f, 2.5f);
  cfg_.bloomThreshold = std::clamp(cfg_.bloomThreshold, 0.05f, 1.5f);
  cfg_.bloomRadius = std::clamp(cfg_.bloomRadius, 0.4f, 3.5f);
  cfg_.outlineWidth = std::clamp(cfg_.outlineWidth, 0.0f, 8.0f);
  cfg_.outlineGlow = std::clamp(cfg_.outlineGlow, 0.0f, 1.0f);
  cfg_.chromaticAberration = std::clamp(cfg_.chromaticAberration, 0.0f, 10.0f);
  cfg_.scanlineIntensity = std::clamp(cfg_.scanlineIntensity, 0.0f, 1.0f);
  cfg_.vignette = std::clamp(cfg_.vignette, 0.0f, 1.0f);
  cfg_.saturation = std::clamp(cfg_.saturation, 0.0f, 2.0f);
  cfg_.contrast = std::clamp(cfg_.contrast, 0.4f, 2.0f);
  cfg_.temperature = std::clamp(cfg_.temperature, -1.0f, 1.0f);
  cfg_.grain = std::clamp(cfg_.grain, 0.0f, 0.4f);
  cfg_.halftone = std::clamp(cfg_.halftone, 0.0f, 1.0f);
  for (float& cp : cfg_.customParams) {
    cp = std::clamp(cp, 0.0f, 1.0f);
  }

  bool ok = true;
  if (cfg_.customShaderPath.empty()) {
    customPs_.Reset();
    resolvedCustomPath_.clear();
    customShaderName_.clear();
    customShaderError_.clear();
    customParamLabels_ = {"Param 0", "Param 1", "Param 2", "Param 3"};
  } else if (cfg_.customShaderPath != prevShader || !customPs_) {
    const auto resolved = ResolveShaderPath(cfg_.customShaderPath);
    ok = CompileCustomShaderFromPath(resolved, outError);
  }

  // Reclaim intermediate RTs immediately when Post-FX is turned off!
  if (!IsActive(false)) {
    ReleaseTargets();
  }
  return ok;
}

bool PostFxPipeline::PatchFromJson(const json& patch, std::string* outError) {
  if (!patch.is_object()) return true;
  PostFxConfig next = cfg_;

  // 1. Apply built-in preset first if requested
  if (patch.contains("preset") && patch["preset"].is_string()) {
    const std::string p = patch["preset"].get<std::string>();
    if (p != "custom") {
      ApplyPresetDefaults(p, next);
    } else {
      next.preset = "custom";
    }
  }

  // 2. Shorthand "sample" selector (e.g. {"sample": "01_hologram_scan"})
  if (patch.contains("sample") && patch["sample"].is_string()) {
    const std::string sampleId = patch["sample"].get<std::string>();
    if (sampleId.empty() || sampleId == "none") {
      next.customShaderPath.clear();
      if (next.preset == "custom") {
        next.preset = "none";
        next.enabled = false;
      }
    } else {
      const auto resolved = ResolveShaderPath(sampleId);
      const auto u8 = resolved.u8string();
      next.customShaderPath = std::string(u8.begin(), u8.end());
      next.preset = "custom";
      next.enabled = true;
      // Load sample default params unless caller explicitly passed customParams
      if (!patch.contains("customParams")) {
        const auto meta = ParseSampleMetadata(resolved);
        next.customParams = meta.defaultParams;
      }
    }
  }

  if (patch.contains("customShaderPath") && patch["customShaderPath"].is_string()) {
    const std::string raw = patch["customShaderPath"].get<std::string>();
    if (raw.empty()) {
      next.customShaderPath.clear();
    } else {
      const auto resolved = ResolveShaderPath(raw);
      const auto u8 = resolved.u8string();
      next.customShaderPath = std::string(u8.begin(), u8.end());
      next.preset = "custom";
      if (!patch.contains("enabled")) next.enabled = true;
      if (!patch.contains("customParams") && next.customShaderPath != cfg_.customShaderPath) {
        const auto meta = ParseSampleMetadata(resolved);
        next.customParams = meta.defaultParams;
      }
    }
  }

  // 3. Fine-grained field overrides
  if (patch.contains("enabled") && patch["enabled"].is_boolean()) next.enabled = patch["enabled"].get<bool>();
  if (patch.contains("applyToObs") && patch["applyToObs"].is_boolean()) next.applyToObs = patch["applyToObs"].get<bool>();
  if (patch.contains("intensity") && patch["intensity"].is_number()) next.intensity = patch["intensity"].get<float>();
  if (patch.contains("bloomIntensity") && patch["bloomIntensity"].is_number()) next.bloomIntensity = patch["bloomIntensity"].get<float>();
  if (patch.contains("bloomThreshold") && patch["bloomThreshold"].is_number()) next.bloomThreshold = patch["bloomThreshold"].get<float>();
  if (patch.contains("bloomRadius") && patch["bloomRadius"].is_number()) next.bloomRadius = patch["bloomRadius"].get<float>();
  if (patch.contains("outlineWidth") && patch["outlineWidth"].is_number()) next.outlineWidth = patch["outlineWidth"].get<float>();
  if (patch.contains("outlineGlow") && patch["outlineGlow"].is_number()) next.outlineGlow = patch["outlineGlow"].get<float>();
  if (patch.contains("outlineHex") && patch["outlineHex"].is_string()) {
    ParseHexRgb(patch["outlineHex"].get<std::string>(), next.outlineR, next.outlineG, next.outlineB);
  }
  if (patch.contains("chromaticAberration") && patch["chromaticAberration"].is_number()) next.chromaticAberration = patch["chromaticAberration"].get<float>();
  if (patch.contains("scanlineIntensity") && patch["scanlineIntensity"].is_number()) next.scanlineIntensity = patch["scanlineIntensity"].get<float>();
  if (patch.contains("vignette") && patch["vignette"].is_number()) next.vignette = patch["vignette"].get<float>();
  if (patch.contains("saturation") && patch["saturation"].is_number()) next.saturation = patch["saturation"].get<float>();
  if (patch.contains("contrast") && patch["contrast"].is_number()) next.contrast = patch["contrast"].get<float>();
  if (patch.contains("temperature") && patch["temperature"].is_number()) next.temperature = patch["temperature"].get<float>();
  if (patch.contains("grain") && patch["grain"].is_number()) next.grain = patch["grain"].get<float>();
  if (patch.contains("halftone") && patch["halftone"].is_number()) next.halftone = patch["halftone"].get<float>();

  if (patch.contains("customParams") && patch["customParams"].is_array()) {
    const auto& arr = patch["customParams"];
    for (size_t i = 0; i < std::min<size_t>(4, arr.size()); ++i) {
      if (arr[i].is_number()) next.customParams[i] = arr[i].get<float>();
    }
  }

  bool ok = SetConfig(next, outError);
  if (patch.value("reloadShader", false)) {
    ok = ReloadCustomShader(outError) && ok;
  }
  return ok;
}

bool PostFxPipeline::BeginSceneCapture(
    uint32_t width,
    uint32_t height,
    bool cacheTargets,
    bool isObsPass,
    ActivePass& outPass) {
  outPass = {};
  if (!IsActive(isObsPass) || width == 0 || height == 0) return false;

  const bool needBloom = NeedsBloom();
  if (cacheTargets) {
    // Reuse existing resolution slot or evict round-robin (supports Stage + OBS simultaneously!)
    TargetSet* chosen = nullptr;
    for (auto& slot : targetPool_) {
      if (slot.w == width && slot.h == height && slot.sceneRtv) {
        chosen = &slot;
        break;
      }
    }
    if (!chosen) {
      size_t idx = nextEvictSlot_;
      for (size_t i = 0; i < targetPool_.size(); ++i) {
        if (!targetPool_[i].sceneTex) {
          idx = i;
          break;
        }
      }
      nextEvictSlot_ = (idx + 1) % targetPool_.size();
      chosen = &targetPool_[idx];
    }
    if (!EnsureTargetSet(*chosen, width, height, needBloom)) return false;
    outPass.active = true;
    outPass.sceneRtv = chosen->sceneRtv.Get();
    outPass.targets = chosen;
    return true;
  }

  // Transient offscreen render (e.g. 4K PNG export): stack-owned targets freed immediately on exit!
  auto transient = std::make_unique<TargetSet>();
  if (!EnsureTargetSet(*transient, width, height, needBloom)) return false;
  outPass.active = true;
  outPass.sceneRtv = transient->sceneRtv.Get();
  outPass.targets = transient.get();
  outPass.ownedTransient = std::move(transient);
  return true;
}

void PostFxPipeline::EndAndComposite(
    ActivePass& pass,
    ID3D11RenderTargetView* finalTargetRtv,
    bool transparentBg,
    float elapsedSec) {
  if (!pass.active || !pass.targets || !finalTargetRtv || !context_) return;
  TargetSet& ts = *pass.targets;

  // Unbind render targets & SRVs cleanly before reading sceneSrv
  ID3D11RenderTargetView* nullRtv = nullptr;
  ID3D11ShaderResourceView* nullSrvs[2] = {nullptr, nullptr};
  context_->OMSetRenderTargets(1, &nullRtv, nullptr);
  context_->PSSetShaderResources(0, 2, nullSrvs);

  context_->IASetInputLayout(nullptr);
  context_->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);
  context_->IASetIndexBuffer(nullptr, DXGI_FORMAT_R32_UINT, 0);
  context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  context_->VSSetShader(fullscreenVs_.Get(), nullptr, 0);
  context_->RSSetState(rastState_.Get());
  context_->OMSetBlendState(blendReplace_.Get(), nullptr, 0xFFFFFFFF);
  context_->OMSetDepthStencilState(dsDisabled_.Get(), 0);
  ID3D11SamplerState* samp = samplerClamp_.Get();
  context_->PSSetSamplers(0, 1, &samp);

  ID3D11ShaderResourceView* bloomOutSrv = zeroSrv_.Get();

  // Optional 1/4-res Separable Gaussian Bloom (skipped completely when bloomIntensity == 0!)
  if (NeedsBloom() && ts.bloomRtvA && ts.bloomSrvA && ts.bloomRtvB && ts.bloomSrvB) {
    D3D11_VIEWPORT bvp = {0.0f, 0.0f, static_cast<float>(ts.bloomW), static_cast<float>(ts.bloomH), 0.0f, 1.0f};
    context_->RSSetViewports(1, &bvp);
    ID3D11Buffer* bcb = blurCb_.Get();
    context_->PSSetConstantBuffers(0, 1, &bcb);

    auto writeBlurCb = [&](float dx, float dy, float z, float w) {
      D3D11_MAPPED_SUBRESOURCE mapped = {};
      if (SUCCEEDED(context_->Map(blurCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        BlurCBData d = {{dx, dy, z, w}};
        std::memcpy(mapped.pData, &d, sizeof(d));
        context_->Unmap(blurCb_.Get(), 0);
      }
    };

    // Pass 1: Threshold & Downsample -> bloomA
    ID3D11RenderTargetView* rA = ts.bloomRtvA.Get();
    ID3D11ShaderResourceView* sScene = ts.sceneSrv.Get();
    writeBlurCb(1.0f / static_cast<float>(ts.w), 1.0f / static_cast<float>(ts.h), cfg_.bloomThreshold, 0.22f);
    context_->OMSetRenderTargets(1, &rA, nullptr);
    context_->PSSetShader(bloomExtractPs_.Get(), nullptr, 0);
    context_->PSSetShaderResources(0, 1, &sScene);
    context_->Draw(3, 0);
    context_->PSSetShaderResources(0, 1, nullSrvs);

    // Pass 2: Horizontal Gaussian -> bloomB
    ID3D11RenderTargetView* rB = ts.bloomRtvB.Get();
    ID3D11ShaderResourceView* sA = ts.bloomSrvA.Get();
    writeBlurCb(cfg_.bloomRadius / static_cast<float>(ts.bloomW), 0.0f, 0.0f, 0.0f);
    context_->OMSetRenderTargets(1, &rB, nullptr);
    context_->PSSetShader(bloomBlurPs_.Get(), nullptr, 0);
    context_->PSSetShaderResources(0, 1, &sA);
    context_->Draw(3, 0);
    context_->PSSetShaderResources(0, 1, nullSrvs);

    // Pass 3: Vertical Gaussian -> bloomA
    ID3D11ShaderResourceView* sB = ts.bloomSrvB.Get();
    writeBlurCb(0.0f, cfg_.bloomRadius / static_cast<float>(ts.bloomH), 0.0f, 0.0f);
    context_->OMSetRenderTargets(1, &rA, nullptr);
    context_->PSSetShaderResources(0, 1, &sB);
    context_->Draw(3, 0);
    context_->PSSetShaderResources(0, 1, nullSrvs);

    bloomOutSrv = ts.bloomSrvA.Get();
  }

  // Final Composite Pass (Built-in Uber PS or Hot-Loaded Custom HLSL PS) -> finalTargetRtv
  // Transparent backgrounds write exact premultiplied RGBA; opaque backdrops composite premultiplied alpha over clearColor.
  D3D11_VIEWPORT fvp = {0.0f, 0.0f, static_cast<float>(ts.w), static_cast<float>(ts.h), 0.0f, 1.0f};
  context_->RSSetViewports(1, &fvp);
  context_->OMSetBlendState(transparentBg ? blendReplace_.Get() : blendAlphaOver_.Get(), nullptr, 0xFFFFFFFF);
  context_->OMSetRenderTargets(1, &finalTargetRtv, nullptr);

  D3D11_MAPPED_SUBRESOURCE mapped = {};
  if (SUCCEEDED(context_->Map(postCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
    PostCBData cb = {};
    cb.resolution[0] = static_cast<float>(ts.w);
    cb.resolution[1] = static_cast<float>(ts.h);
    cb.resolution[2] = 1.0f / static_cast<float>(ts.w);
    cb.resolution[3] = 1.0f / static_cast<float>(ts.h);
    cb.time[0] = elapsedSec;
    cb.time[1] = cfg_.intensity;
    cb.time[2] = transparentBg ? 1.0f : 0.0f;
    cb.time[3] = cfg_.bloomIntensity;
    cb.params0[0] = cfg_.bloomThreshold;
    cb.params0[1] = cfg_.bloomRadius;
    cb.params0[2] = cfg_.outlineWidth;
    cb.params0[3] = cfg_.outlineGlow;
    cb.params1[0] = cfg_.chromaticAberration;
    cb.params1[1] = cfg_.scanlineIntensity;
    cb.params1[2] = cfg_.vignette;
    cb.params1[3] = cfg_.grain;
    cb.colorGrade[0] = cfg_.saturation;
    cb.colorGrade[1] = cfg_.contrast;
    cb.colorGrade[2] = cfg_.temperature;
    cb.colorGrade[3] = cfg_.halftone;
    cb.outlineColor[0] = cfg_.outlineR;
    cb.outlineColor[1] = cfg_.outlineG;
    cb.outlineColor[2] = cfg_.outlineB;
    cb.outlineColor[3] = 1.0f;
    for (int i = 0; i < 4; ++i) cb.custom[i] = cfg_.customParams[i];
    std::memcpy(mapped.pData, &cb, sizeof(cb));
    context_->Unmap(postCb_.Get(), 0);
  }

  ID3D11Buffer* pcb = postCb_.Get();
  context_->PSSetConstantBuffers(0, 1, &pcb);
  ID3D11PixelShader* activePs = (customPs_ && !cfg_.customShaderPath.empty()) ? customPs_.Get() : uberPostPs_.Get();
  context_->PSSetShader(activePs, nullptr, 0);

  ID3D11ShaderResourceView* srvs[2] = {ts.sceneSrv.Get(), bloomOutSrv};
  context_->PSSetShaderResources(0, 2, srvs);
  context_->Draw(3, 0);

  // Cleanly unbind SRVs (critical so transient targets release cleanly!)
  context_->PSSetShaderResources(0, 2, nullSrvs);
  pass.active = false;
  pass.sceneRtv = nullptr;
  pass.targets = nullptr;
  pass.ownedTransient.reset();
}

json PostFxPipeline::GetStatusJson() const {
  json samplesArr = json::array();
  for (const auto& s : DiscoverSamples()) {
    samplesArr.push_back({
        {"id", s.id},
        {"name", s.name},
        {"description", s.description},
        {"path", s.path},
        {"paramLabels", s.paramLabels},
        {"defaultParams", s.defaultParams},
    });
  }
  const auto resPathU8 = resolvedCustomPath_.u8string();
  return {
      {"enabled", cfg_.enabled},
      {"active", IsActive(false)},
      {"applyToObs", cfg_.applyToObs},
      {"preset", cfg_.preset},
      {"intensity", cfg_.intensity},
      {"bloomIntensity", cfg_.bloomIntensity},
      {"bloomThreshold", cfg_.bloomThreshold},
      {"bloomRadius", cfg_.bloomRadius},
      {"outlineWidth", cfg_.outlineWidth},
      {"outlineGlow", cfg_.outlineGlow},
      {"outlineHex", RgbToHex(cfg_.outlineR, cfg_.outlineG, cfg_.outlineB)},
      {"chromaticAberration", cfg_.chromaticAberration},
      {"scanlineIntensity", cfg_.scanlineIntensity},
      {"vignette", cfg_.vignette},
      {"saturation", cfg_.saturation},
      {"contrast", cfg_.contrast},
      {"temperature", cfg_.temperature},
      {"grain", cfg_.grain},
      {"halftone", cfg_.halftone},
      {"customShaderPath", cfg_.customShaderPath},
      {"resolvedCustomPath", std::string(resPathU8.begin(), resPathU8.end())},
      {"customShaderLoaded", static_cast<bool>(customPs_)},
      {"customShaderName", customShaderName_},
      {"customShaderError", customShaderError_},
      {"customShaderReloadCount", customShaderReloadCount_},
      {"customParams", cfg_.customParams},
      {"customParamLabels", customParamLabels_},
      {"samples", samplesArr},
  };
}

}  // namespace langrig
