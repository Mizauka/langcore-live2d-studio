# LangRig v2 Specification (`.l2rig` Package & Universal Rig Graph)

- **Spec ID**: `langrig/2.0`
- **Status**: Frozen Contract (Phase 0 Baseline)
- **License**: Open Specification (MIT / Clean-Room)

---

## 1. Design Goals

LangRig v2 evolves the v1 prototype (`*.l2rig.json`) into an open, deterministic, human-editable, and agent-native 2D character standard:

1. **Single-File ZIP & Isomorphic Directory**: A `.l2rig` file is a standard ZIP archive whose internal layout is **100% isomorphic** to an unpacked workspace directory. Engines MUST load both seamlessly.
2. **Artist-Editable PSD Source**: Artwork remains a real multi-layer Photoshop / Clip Studio Paint `.psd` (`artwork/main.psd`) preserving folders, blend modes, opacity, and masks. No opaque baked atlas is required for authoring.
3. **Pure Data-Driven Compute Graph (No Magic Role Enum)**: Rendering and deformation execute a deterministic node graph (`Transform`, `MeshPart`, `WarpDeformer`, `Bone`, `2-Bone IK`, `ClipMask`, `PhysicsChain`) with explicit keyform bindings. Live2D-style mesh deformation and Spine-style skeletal skinning coexist natively in the same tree.
4. **Separate Semantic Layer for AI Agents**: Optional `rig/semantics.json` carries semantic tags, body/face anchors, and auto-rig hints exclusively for AI agents, editors, and cross-format importers—never hardcoded into the real-time render loop.
5. **Deterministic Mixing Pipeline**: Explicit priority stack eliminates conflicts between idle breathing, motion clips, face tracking, stackable expressions, and secondary physics.

---

## 2. Container & Directory Isomorphism

### 2.1 ZIP Rules (`.l2rig`)
- Standard PKZIP (ZIP32 or ZIP64), UTF-8 filenames (`GPBF bit 11`), forward-slash (`/`) separators, relative paths only (no leading `/` or `..` path traversal).
- Compression:
  - JSON/text/shader files: `DEFLATE` (level 6 recommended) or `STORE`.
  - Binary artwork (`artwork/*.psd`, PNG thumbnails): `STORE` recommended for near-zero cold-load latency, `DEFLATE` permitted.
- Atomic Save: Editors/Domain MUST write to `<target>.tmp` and atomically rename over `<target>` so a crash never corrupts the archive.
- Working Copy Rule: When a user opens a `.l2rig` archive for editing in `Workspace`, the Shell unpacks a managed working directory, watches `artwork/*.psd` and JSON files for external edits (e.g. Photoshop `Ctrl+S`), pushes incremental deltas to `langrig-core`, and repacks atomically on Save.

### 2.2 Canonical Package Layout

```text
character.l2rig  (standard ZIP archive OR unpacked folder)
├── manifest.json                 # [REQUIRED] Top-level package metadata & entrypoints
├── preview.png                   # [OPTIONAL] Square/portrait thumbnail for library grids
├── artwork/
│   └── main.psd                  # [REQUIRED*] Primary PSD artwork (*or referenced via manifest.artwork)
├── rig/
│   ├── graph.json                # [REQUIRED] Unified node hierarchy (Group/MeshPart/Warp/Bone/IK/Clip)
│   ├── params.json               # [REQUIRED] Parameter definitions & Keyform/Curve bindings
│   ├── physics.json              # [OPTIONAL] Generic pendulum/spring physics chains & soft limits
│   └── semantics.json            # [OPTIONAL] Agent-facing semantic tags, anchors & compatibility hints
├── animation/
│   ├── expressions/
│   │   └── *.exp.json            # [OPTIONAL] Stackable expression presets (override/add/multiply)
│   └── motions/
│       └── *.motion.json         # [OPTIONAL] Idle, breath, skeletal, and parameter keyframe clips
├── profiles/
│   └── tracking.json             # [OPTIONAL] Input mapping (ARKit/VTS/VMC/Mouse -> Model Params)
├── fx/
│   └── *.fx.json / *.slang       # [OPTIONAL] Model-bundled cross-platform material/postfx shaders
└── cache/                        # [LOCAL ONLY] Never required in distributed .l2rig; ignored on pack by default
```

---

## 3. Core Schemas

All files validate against [`schemas/langrig-v2.schema.json`](../../schemas/langrig-v2.schema.json).

### 3.1 `manifest.json`
Identifies the format (`"schema": "langrig/2.0"`), model `id`, display `name` / `nameZh`, `version`, `authors`, `license`, `canvas` (`width`, `height`, `origin`: `"top-left"` | `"center"`), `entrypoints` pointing to internal relative paths, `artwork` PSD sources (supporting multi-outfit PSDs), and optional `legacyCompat` block when migrated from v1.

### 3.2 `rig/graph.json` — Unified Scene & Deformation Graph
Contains:
- **`nodes[]`**: Flat array with `parentId` (null = root) forming a DAG/tree. Supported `type` values:
  - `group`: Transform grouping node (`x`, `y`, `rotation`, `scaleX`, `scaleY`, `opacity`, `visible`, `blendMode`, optional `clipBy`).
  - `mesh_part`: Textured drawable bound to a PSD layer (`source`: `{ psd, layerPath }` or `{ layerName }`), `zIndex`, `bounds` (`x, y, w, h`), `pivot` (`x, y`), `mesh` (`grid: { cols, rows }` or explicit `vertices[]` + `uvs[]` + `indices[]`), `blendMode` (all 27 Photoshop/CSP modes), `opacity`, `visible`, `clipBy` (single node ID or array of mask node IDs), optional `skinning` (per-vertex up to 4 bone weights or auto-chain), optional `slotId`/`attachmentId`.
  - `warp_deformer`: Parametric cage/grid deformer (`cols`, `rows`, `bounds`) that smoothly warps all descendant `mesh_part` and nested `warp_deformer` nodes via bilinear/bicubic grid interpolation.
  - `bone`: Spine-compatible 2D transform bone (`x`, `y`, `rotation`, `scaleX`, `scaleY`, `shearX`, `shearY`, `length`, `inherit`: `"normal" | "noRotation" | "noScale"`).
- **`ikConstraints[]`**: 1-Bone and 2-Bone analytical IK constraints (`id`, `bones[]`, `targetBoneId`, `mix`, `bendDirection`, `compress`, `stretch`).
- **`transformConstraints[]`**: Bone-to-bone coupled translate/rotate/scale/shear constraints.
- **`slots[]` & `skins[]`**: Optional attachment switching (outfits, hand props, eyes/mouth swaps).

#### Supported `blendMode` Enum (27 Photoshop/CSP Modes + `auto`)
`auto`, `normal`, `darken`, `multiply`, `color_burn`, `linear_burn`, `darker_color`, `lighten`, `screen`, `color_dodge`, `linear_dodge`, `lighter_color`, `glow`, `overlay`, `soft_light`, `hard_light`, `vivid_light`, `linear_light`, `pin_light`, `hard_mix`, `difference`, `exclusion`, `subtract`, `divide`, `hue`, `saturation`, `color`, `luminosity`.

### 3.3 `rig/params.json` — Parameters & Keyform Bindings
- **`parameters[]`**:
  - `id` (case-sensitive, e.g. `ParamAngleX` or custom `TailMood`), `name`, `nameZh`, `group`, `min`, `default`, `max`, `repeat` (optional wrap-around for cyclic params).
- **`bindings[]`**: Explicit parameter-to-node drivers (zero engine guessing!):
  - `targetNodeId`: Any node (`group`, `mesh_part`, `warp_deformer`, `bone`, `ik_constraint`).
  - `property`: `translateX`, `translateY`, `rotation`, `scaleX`, `scaleY`, `opacity`, `zIndexOffset`, `meshDelta`, `warpGrid`, `ikMix`, `slotAttachment`.
  - `inputs[]`: 1 to 3 parameter IDs (supports 1D curves, 2D bilinear grids such as **Head 9-Axis (`ParamAngleX` × `ParamAngleY`)**, and 3D trilinear combinations).
  - `keyforms[]`: `{ coords: number[], value: number | number[] | string }` — for `meshDelta` / `warpGrid`, `value` may inline flat delta floats or reference an external compact data file `assets/meshes/<ref>.json` / `.bin` to keep text JSON clean for humans and agents.
  - `combine`: `"add"` | `"multiply"` | `"override"`.

### 3.4 `rig/physics.json` — Generic Secondary Physics
- Global solver settings (`substepHz`: default `480`, `gravity`: `[0, 1]`, `wind`: `[0, 0]`, `softLimits`: `{ outKnee, outLimit, brakeStart, brakeEnd, springKnee }`).
- **`chains[]`**:
  - `id`, `name`, `enabled`, `stiffnessScale`, `dampingScale`, `asymmetry` (optional inward/outward collision cushion, e.g. side hair resting against neck/cheeks).
  - `inputs[]`: `{ paramId, weight, axis: "x" | "y" | "angle" }` (or head/body acceleration).
  - `pendulums[]`: `[{ length, reaction, damping, stiffness, scale }]`.
  - `outputs[]`: `{ targetType: "param" | "node" | "bone", targetId, property, scale, vertexWeightMode?: "rootToTip" | "tipOnly" }`.

### 3.5 `rig/semantics.json` — Agent & Auto-Rig Semantic Layer (Non-Rendering)
Optional metadata consumed by AI Agents, `Workspace` helpers, and cross-format converters:
- `anchors`: Named normalized/pixel landmarks (`headCenter`, `neckPivot`, `eyeL`, `eyeR`, `mouthCenter`, `chestCenter`, `waistCenter`, `tailRoot`).
- `nodeTags`: Map of `nodeId -> { semanticRole?, side?: "L" | "R" | "center", tags: string[], description? }`.
- `kinematicsHints`: High-level parametric recipe parameters (used by `Workspace` auto-riggers or legacy v1 migration) without coupling the runtime renderer to hardcoded enum switches.

### 3.6 `animation/expressions/*.exp.json` & `animation/motions/*.motion.json`
- **Expression (`*.exp.json`)**:
  - `id`, `name`, `nameZh`, `fadeInSec`, `fadeOutSec`, `exclusiveGroup?` (mutually exclusive vs stackable), `params[]`: `{ id, value, blend: "override" | "add" | "multiply" }`, `nodeVisibility[]`: `{ nodeId, visible, opacity? }`.
- **Motion (`*.motion.json`)**:
  - `id`, `name`, `durationSec`, `loop`, `layer`: `"idle" | "action" | "additive"`, `fadeInSec`, `fadeOutSec`, `tracks[]` (parameter, bone, IK, and slot tracks with `linear` / `bezier` / `stepped` keyframes).

### 3.7 `profiles/tracking.json` — Input & Face-Tracking Profile
Maps standardized external inputs (`ARKit52` / `VTS` / `VMC` / `CursorGaze` / `AudioViseme`) onto model `parameters[]` via `{ source, targetParamId, inMin, inMax, outMin, outMax, smoothing, deadzone, invert, curve }`.

---

## 4. Deterministic Frame Evaluation Order

Every frame in `langrig-core` MUST evaluate in this exact order:

```text
1. Reset parameters to defaults
2. Layer 1 — Idle & Breathing Motion Clips (additive/base)
3. Layer 2 — Active Action Motion Clips (weighted fade)
4. Layer 3 — Tracking Input Frame (mapped via profiles/tracking.json; replaces or blends per channel)
5. Layer 4 — Active Expressions (in activation order: override -> add -> multiply)
6. Layer 5 — Direct API / Manual Overrides (Studio sliders, Agent perform keyframes)
7. Layer 6 — 480Hz Secondary Physics Solver (reads kinematic state, outputs to target params/bones/nodes with soft braking)
8. Clamp parameters to [min, max] (or wrap if repeat=true)
9. Solve Rig Graph: FK Bones -> 1/2-Bone IK -> Transform Constraints -> Warp Deformers -> Mesh Keyforms + LBS Skinning
10. Sort drawables by effective zIndex -> Render with ClipMasks & 27 Blend Modes -> PostFX Chain -> Present Shared Surface & Broadcast Output
```

---

## 5. Lossless Backward Compatibility with LangRig v1 (`*.l2rig.json`)

- `langrig-core` and `langrig_domain` MUST retain a lossless **v1 Upgrader**:
  - Loading an existing `*.l2rig.json` (+ `.psd` + `head9axis.json`) upgrades it in-memory (or via `langrig migrate-v2`) into a valid `langrig/2.0` package.
  - `head9axis.json` per-part 3×3 pose meshes compile directly into 2D `meshDelta` / `warpGrid` bindings on `["ParamAngleX", "ParamAngleY"]`.
  - Legacy `PartRole` + `kinematics` blocks are preserved in `manifest.legacyCompat` + `rig/semantics.json` during transition so QiTide v1 produces pixel-identical motion while gradually compiling procedural rules into explicit graph bindings.
