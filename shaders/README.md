# QiTide LangRig Studio · Custom HLSL Post-Process Shaders

Place any `.hlsl` Pixel Shader (`ps_5_0`, entry point `PSMain`) in `shaders/samples/` (or load it from any disk path in the **Post-FX & Shaders** panel or via `/api/studio/postfx`).

Editing and saving the active `.hlsl` file **hot-reloads automatically** in `< 15 ms` without restarting Studio. Compile errors are reported live without crashing the renderer.

## Metadata Comments (Optional)

Add optional header comments at the top of your `.hlsl` file so the Studio UI automatically displays friendly names, slider labels, and default values:

```hlsl
// @name: My Custom Shader
// @desc: One-line summary shown in the Effects panel
// @param0: Strength = 0.60
// @param1: Speed = 0.50
// @param2: Glow = 0.75
// @param3: Grain = 0.20
```

## Standard Shader Contract (`ps_5_0`)

- `u_scene` (`register(t0)`): **Premultiplied RGBA** rendered Live2D character frame (`a == 0` on transparent OBS/Valance background).
- `u_bloom` (`register(t1)`): Optional 1/4-resolution Gaussian bloom buffer (transparent black `0,0,0,0` when `bloomIntensity == 0`).
- `u_samp` (`register(s0)`): Linear clamp sampler.
- Output: **Premultiplied RGBA** (`float4(rgb * alpha, alpha)`).

```hlsl
cbuffer PostCB : register(b0) {
  float4 u_resolution;   // xy = width, height; zw = 1/width, 1/height
  float4 u_time;         // x = elapsedSec, y = intensity [0..1], z = transparentBg (0 or 1), w = bloomIntensity
  float4 u_params0;      // x = bloomThreshold, y = bloomRadius, z = outlineWidth, w = outlineGlow
  float4 u_params1;      // x = chromaticAberration, y = scanlineIntensity, z = vignette, w = grain
  float4 u_colorGrade;   // x = saturation, y = contrast, z = temperature, w = halftone
  float4 u_outlineColor; // rgb = outline color, a = 1
  float4 u_custom;       // x = param0, y = param1, z = param2, w = param3
};

Texture2D u_scene : register(t0);
Texture2D u_bloom : register(t1);
SamplerState u_samp : register(s0);

struct PSIn {
  float4 svPos : SV_Position;
  float2 uv : TEXCOORD0;
};

float4 PSMain(PSIn input) : SV_Target {
  float4 orig = u_scene.Sample(u_samp, input.uv);
  return orig;
}
```

## Bundled Samples

1. `01_hologram_scan.hlsl` — Sci-Fi Hologram projection with scanlines, Fresnel edge rim & micro-glitch.
2. `02_pixel_retro.hlsl` — 16-bit Pixel Art mosaic with crisp alpha edges, ordered dithering & color quantization.
3. `03_golden_aura_rim.hlsl` — Dual-ring luminous character aura & inner rim glow (transparent OBS-ready).
4. `04_manga_sketch.hlsl` — Anime ink edge detection + 45° Ben-Day halftone screentone.
5. `05_cyber_glitch.hlsl` — Time-gated horizontal slice glitch & dynamic RGB channel split.
