# LangRig Studio Unified Extension & Plugin Specification (v1)

- **Spec ID**: `langrig-plugin/1.0`
- **Status**: Frozen Contract (Phase 0 Baseline)
- **Host**: `packages/langrig_domain` Extension Host (shared by Flutter Studio Shell, CLI, and MCP)

---

## 1. Philosophy

1. **Clean Core, Pluggable Ecosystem**: Public `langcore-live2d-studio` ships only open-source, clean-room capabilities. Proprietary format bridges (such as local `.moc3` exporters), custom tracking protocols, broadcast plugins, shaders, and AI/stream triggers plug in cleanly via `plugin.json`.
2. **Process Isolation by Default**: Executable plugins run out-of-process (any language: C++, Rust, Dart, Python, Node, Go). A plugin crash NEVER takes down `langrig-core` or Studio.
3. **Declarative Valance UI**: Plugins declare their settings and export/import parameters in `plugin.json` using a typed UI Schema; Flutter Studio automatically renders native Valance UI controls without hardcoding per-plugin screens.
4. **Dogfooded Interfaces**: Even built-in open codecs (Inochi2D `.inx/.inp`, Spine, PSD) adhere to the same capability contracts as external plugins.

---

## 2. Discovery & Precedence

The Extension Host scans for `plugin.json` (and legacy `exporter.plugin.json` for backward compatibility) in this order; on duplicate `id`, the **first** discovered manifest wins:

1. Explicit `LANGRIG_EXTENSIONS` (or legacy `LANGRIG_EXTERNAL_EXPORTERS`) environment variable (OS path-list delimited folders or manifest file paths).
2. Workspace/repo-local `extensions/*/plugin.json`.
3. Sibling directories of repo/install root (`../*/plugin.json`, e.g. `../langcore-moc3-exporter-private/plugin.json`).
4. User data folder:
   - Windows: `%LOCALAPPDATA%\QiTideLangRigStudio\extensions\*\plugin.json`
   - macOS: `~/Library/Application Support/QiTideLangRigStudio/extensions/*/plugin.json`
   - Linux: `~/.local/share/qitide_langrig_studio/extensions/*/plugin.json`

---

## 3. Five Standard Capability Slots

A single plugin may declare one or more entries in `capabilities[]`:

| Capability Type | Purpose | Runtime Model |
| :--- | :--- | :--- |
| **`codec.import`** | Convert external formats (`.inx`, `.moc3`, Spine, `.psd`, VRM, etc.) into a validated `.l2rig` v2 package | On-demand child process (CLI or JSON-RPC stdio) |
| **`codec.export`** | Export a `.l2rig` v2 package into external formats (`.inx/.inp`, local private `.moc3`, video/sprite sheet, etc.) | On-demand child process (CLI or JSON-RPC stdio) |
| **`tracker`** | Stream standardized `TrackingFrame` (ARKit 52 / head pose / eye gaze / audio) into `langrig-core` | Long-lived child process connecting to Core Tracking Port or stdout frame stream |
| **`fx`** | Cross-platform material or fullscreen post-processing shader bundle (`.slang` / `.hlsl` + presets + sliders) | Declarative asset package loaded directly by `langrig-core` RHI |
| **`output`** | Additional broadcast sinks beyond built-in Spout2/Syphon (e.g. NDI, Virtual Camera, WebRTC) | Long-lived child process consuming shared surface or frame stream |
| **`agent.bridge`** | External AI/LLM, TTS voice/viseme, livestream chat/danmaku, or Webhook trigger adapter | Long-lived child process speaking JSON-RPC to Shell Agent Runtime |

---

## 4. Execution Modes (`runtime.mode`)

### 4.1 `cli-oneshot` (Ideal for `codec.import` & `codec.export`)
- Host spawns `command` with substituted `args` (`{input}`, `{outPath}`, `{outDir}`, `{id}`, `{name}`, `{manifestDir}`) plus declared option flags.
- Progress lines (optional): stderr/stdout lines prefixed with `@langrig:progress ` followed by JSON `{ "percent": 0..100, "message": "..." }` update the Studio progress bar live.
- Final stdout JSON object returns `{ "ok": true, "outPath": "...", "warnings": [...], ...metrics }`.

### 4.2 `jsonrpc-stdio` (Ideal for `tracker`, `agent.bridge`, advanced `codec`)
- Persistent child process speaking newline-delimited JSON-RPC 2.0 over stdin/stdout:
  - Host -> Plugin: `plugin.init`, `plugin.configure`, `plugin.execute`, `plugin.cancel`, `plugin.shutdown`
  - Plugin -> Host notifications: `plugin.progress`, `plugin.log`, `tracking.frame`, `agent.perform`, `agent.state`

### 4.3 `declarative-fx` (For `fx` Shader Packs)
- Zero executable process required. Points to cross-platform shader entrypoints (`shader.source`, optional precompiled `dxbc` / `spirv` / `msl`) plus uniform parameter sliders (`options[]`).

---

## 5. Declarative UI Option Schema

Every capability (or plugin root) can declare `options[]` rendered natively by Valance UI:

| `type` | UI Control | Key Properties |
| :--- | :--- | :--- |
| `bool` | `VlSwitch` | `default`, `flag`, `invertBool` |
| `select` | Segmented buttons / dropdown | `choices[]`, `default`, `flag` |
| `number` | `VlSlider` / numeric input | `min`, `max`, `step`, `default`, `flag`, `uniformIndex` |
| `string` | `VlInput` | `placeholder`, `default`, `flag` |
| `path` | `VlInput` + Browse button | `pathKind: "file"\|"directory"`, `extensions[]`, `flag` |
| `color` | Hex color picker | `default` (`#RRGGBB`), `flag`, `uniformIndex` |

---

## 6. Security & Sandbox Guardrails

- Plugins MUST declare explicit `permissions[]` (`read_model`, `write_output`, `network_local`, `network_internet`, `camera`, `microphone`, `gpu_surface`). Studio surfaces declared permissions clearly in the Extensions Panel before enabling third-party plugins.
- Built-in/local trusted plugins outside user untrusted downloads are labeled `Local` with their manifest path visible.
- Every long-lived plugin process is monitored with clean shutdown (`SIGTERM`/IPC shutdown -> grace timeout -> force terminate) so no zombie processes remain when Studio exits.
