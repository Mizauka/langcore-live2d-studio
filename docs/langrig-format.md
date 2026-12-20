# LangRig v1 Format Specification (`*.l2rig.json`)

**LangRig v1** is an open, zero-SDK, agent-native, and human-editable 2.5D character rig format built for **QiTide LangRig Studio** (Flutter Desktop + Pure C++20 Direct3D 11). It replaces proprietary Cubism `.moc3` / `Live2DCubismCore` binaries with transparent JSON + a standard layered Photoshop **`.psd`** artwork source (editable in Photoshop, Clip Studio Paint, Krita, or Photopea), automatically unpacked into the application's local parts cache.

---

## Directory Layout

```text
models/<id>/
├── <id>.l2rig.json     # Human- and agent-readable rig manifest (links schemas/l2rig.schema.json)
├── <id>.psd            # Standard layered RGBA PSD artwork (all parts named by part id, bottom-to-top)
├── head9axis.json      # Optional external 3x3 head 4x4 Bezier delta grids (keeps main JSON clean)
├── avatar.png          # Optional portrait avatar
└── LICENSE.md          # Optional character artwork license
```

> Extracted per-part PNG bitmaps are **never** stored inside `models/<id>/`. At runtime, `LangRigEngine` unpacks `<id>.psd` on demand into the persistent application cache (`%LOCALAPPDATA%\QiTideLangRigStudio\cache\parts\<id>_<hash>\parts\*.png`) and watches `<id>.psd` for live hot-reload whenever you hit `Ctrl+S` in Photoshop / CSP / Krita.

---

## Top-Level Sections

| Section | Purpose | Hot-Reloadable in C++ D3D11 |
|---|---|---|
| `meta` | Character ID, display name, creator, i18n, license metadata | Yes |
| `sourcePsd` | Relative path to the layered RGBA `.psd` artwork source | **Yes (live unpack + cache)** |
| `canvas` | Rig coordinate space `{ width, height }` in pixels | Yes |
| `anchors` | `headPivot`, `neckPivot`, `eyeLCenter`, `eyeRCenter`, `mouthCenter`, `bust`, `faceTurn`, `expressionAxes` | Yes |
| `render` | `bangsShadow`, `collarTop`, `lashBend`, `mouthBend`, `mouthLine`, `eyeGaze` | Yes |
| `kinematics` | Explicit deformation knobs for `neck`, `head`, `hair`, `mouth`, `eyes` | **Yes (live)** |
| `physics` | Coupled 480 Hz spring-pendulum chains, `tanh` soft-limit thresholds, default studio sliders | **Yes (live)** |
| `parameters` | Full parameter list (`ParamAngleX`, `ParamMouthOpenY`, `ParamTailSide`, etc.) | Yes |
| `expressions` | Named presets (`default`, `happy`, `focused`, `amused`, `sleepy`, `shy`, `surprised`, `smug`) | **Yes (live)** |
| `tracking` | Default iPhone VTS ARKit 52 sensitivity / smoothing config | **Yes (live)** |
| `head9AxisRef` | Relative path to external `head9axis.json` (or inline `head9Axis`) | **Yes (live)** |
| `parts` | Ordered artwork layers with `layer` name, bounds, pivots, mesh subdivision, `clipBy`, `grip`, `angleOpacity`, `physicsScale`, `zShiftByAngleX` | Yes |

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

## Agent-Native CLI & Live Studio Remote Control

```powershell
# 1. Validate manifest schema, bounds, clipBy targets, PSD layers, and head9Axis arrays
npm run rig:cli -- validate models/qitide/qitide.l2rig.json

# 2. Compact inspection for AI agents
npm run rig:cli -- inspect models/qitide/qitide.l2rig.json --section kinematics

# 3. Typed dot-path patching (auto-validates before saving; hot-reloads in running Studio!)
npm run rig:cli -- patch models/qitide/qitide.l2rig.json --set kinematics.neck.rollFollow=0.06 --set kinematics.hair.backGravityRelax=0.85

# 4. Semantic diff between two rig revisions
npm run rig:cli -- diff models/qitide/qitide.l2rig.json backup/qitide.l2rig.json

# 5. Live Direct3D 11 pose render via running Flutter Studio (127.0.0.1:17355)
npm run rig:studio -- render --out pose.png --set ParamAngleX=25 --set ParamMouthOpenY=0.75 --transparent
```
