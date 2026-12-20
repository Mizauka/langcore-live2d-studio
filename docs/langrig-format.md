# LangRig v1 Format Specification (`*.l2rig.json`)

**LangRig v1** is an open, zero-SDK, agent-native, and human-editable 2.5D character rig format built for `langcore-live2d-studio`. It replaces proprietary Cubism `.moc3` / `Live2DCubismCore` binaries with transparent JSON + a standard layered Photoshop **`.psd`** artwork source (editable in Photoshop, Clip Studio Paint, Krita, or Photopea), automatically unpacked into the application's local parts cache and rendered identically in **WebGL2** and **Pure C++20 / Direct3D 11**.

---

## Directory Layout

```text
models/<id>/
├── <id>.l2rig.json     # Human- and agent-readable rig manifest (links schemas/l2rig.schema.json)
├── <id>.psd            # Standard layered RGBA PSD artwork (all parts named by part id, bottom-to-top)
├── head9axis.json      # Optional external 3x3 head 4x4 Bezier delta grids (keeps main JSON clean!)
└── avatar.png          # Optional portrait avatar
```

> Extracted per-part PNG bitmaps are **never** stored inside `models/<id>/`. At runtime, `LangRigEngine` unpacks `<id>.psd` on demand into the persistent application cache (`%LOCALAPPDATA%\QiTideLangRigStudio\cache\parts\<id>_<hash>\parts\*.png`) and watches `<id>.psd` for live hot-reload whenever you hit `Ctrl+S` in Photoshop / CSP / Krita!

---

## Top-Level Sections

| Section | Purpose | Hot-Reloadable in C++ D3D11 |
|---|---|---|
| `meta` | Character ID, display name, creator, i18n, WebGL round-trip metadata | Yes |
| `canvas` | Rig coordinate space `{ width, height }` in pixels | Yes |
| `anchors` | `headPivot`, `neckPivot`, `eyeLCenter`, `eyeRCenter`, `mouthCenter`, `bust`, `faceTurn`, `expressionAxes` | Yes |
| `render` | `bangsShadow`, `collarTop`, `lashBend`, `mouthBend`, `mouthLine`, `eyeGaze` | Yes |
| `kinematics` | Explicit deformation knobs for `neck`, `head`, `hair`, `mouth`, `eyes` | **Yes (live, < 250ms)** |
| `physics` | Coupled spring-pendulum chains, `tanh` soft-limit thresholds, default studio sliders | **Yes (live)** |
| `parameters` | Full parameter list (`ParamAngleX`, `ParamMouthOpenY`, `ParamTailSide`, etc.) | Yes |
| `expressions` | Named presets (`default`, `happy`, `focused`, `amused`, `sleepy`, `shy`, `surprised`, `smug`) | **Yes (live)** |
| `tracking` | Default iPhone VTS ARKit 52 & Webcam sensitivity / smoothing config | **Yes (live)** |
| `head9AxisRef` | Relative path to external `head9axis.json` (or inline `head9Axis`) | **Yes (live)** |
| `parts` | Ordered artwork layers with bounds, pivots, mesh subdivision, `clipBy`, `grip`, `physicsScale`, `zShiftByAngleX` | Yes |

---

## Key Human / Agent Kinematics Knobs

```json
"kinematics": {
  "neck": {
    "rollFollow": 0.08,
    "overTabRoll": 0.12,
    "followX": 0.025,
    "uprightOnBodyRoll": 1.0,
    "pitchLengthScale": 0.08,
    "collarPinned": true
  },
  "hair": {
    "backGravityRelax": 0.80,
    "sideGravityRelax": 0.58,
    "chestDarkConstantWidth": true
  },
  "mouth": {
    "mode": "continuous-bend",
    "noTeeth": true,
    "tongueOutMinOpen": 0.30
  },
  "eyes": {
    "lashBend": true,
    "overBangsLashAlpha": 0.28,
    "overBangsBrowAlpha": 0.68
  }
}
```

---

## Bidirectional Conversion (WebGL ↔ LangRig v1)

Lossless round-trip between WebGL (`src/characters/<id>/pack.json` + `public/characters/<id>/rig.json` + `parts/*.png`) and LangRig v1 (`models/<id>/<id>.l2rig.json`):

```bash
# Export WebGL character pack -> LangRig v1
npm run rig:export -- qitide

# Import LangRig v1 -> WebGL character pack (lossless round-trip)
npm run rig:import -- models/qitide/qitide.l2rig.json --out-pack src/characters/qitide --out-public public/characters/qitide
```

---

## Agent-Native CLI Workflow

```bash
# 1. Validate schema, bounds, clipBy targets, PNG paths, and head9Axis arrays
npm run rig:cli -- validate models/qitide/qitide.l2rig.json

# 2. Compact inspection for AI agents (no 8,000-line JSON dump!)
npm run rig:cli -- inspect models/qitide/qitide.l2rig.json --section kinematics

# 3. Typed dot-path patching (auto-validates before saving; live hot-reloads in running exe!)
npm run rig:cli -- patch models/qitide/qitide.l2rig.json --set kinematics.neck.rollFollow=0.06 --set kinematics.hair.backGravityRelax=0.85

# 4. Semantic diff between two rig revisions
npm run rig:cli -- diff models/qitide/qitide.l2rig.json backup/qitide.l2rig.json
```

---

## Headless Native Direct3D 11 Verification CLI

Render exact C++20 Direct3D 11 pixels offline to PNG for visual QA without opening a window:

```powershell
# Single pose snapshot
.\native\build\bin\QiTideNativeStudio.exe `
  --model=models/qitide/qitide.l2rig.json `
  --render-pose='{"ParamAngleX":25,"ParamAngleZ":-20,"ParamMouthOpenY":0.75,"ParamMouthFunnel":0.6}' `
  --width=996 --height=1328 `
  --out=pose.png

# Multi-pose verification contact sheet
.\native\build\bin\QiTideNativeStudio.exe `
  --model=models/qitide/qitide.l2rig.json `
  --render-sheet=sheet-spec.json `
  --out=sheet.png
```
