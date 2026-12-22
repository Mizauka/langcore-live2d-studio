# `langrig-core` IPC & Cross-Platform Shared Surface Protocol (v1)

- **Protocol ID**: `langrig-core-ipc/1.0`
- **Status**: Frozen Contract (Phase 0 Baseline)
- **Architecture**: Option B — Lean C++20 Headless Core Daemon + Thin Shells

---

## 1. Strict Responsibility Boundary

### What `langrig-core` OWNS
1. Runtime loading of `.l2rig` (ZIP archive or directory) and native PSD texture decoding.
2. Deterministic Rig Graph v2 evaluation + 480Hz secondary physics.
3. Cross-platform RHI rendering (`D3D11`, future `Vulkan` & `Metal`), PostFX shader execution, and zero-copy shared GPU surfaces + broadcast outputs (`Spout2` / `Syphon` / offscreen PNG).
4. Low-latency tracking input receiver (built-in VTS UDP + generic `TrackingFrame` ingestion).
5. Minimal local IPC server exposing low-level runtime primitives and frame telemetry.

### Explicit Non-Goals (MUST stay in Shell / `langrig_domain`)
- Project ZIP repacking, file dialogs, recent model history, UI theme/layout preferences.
- Document Undo/Redo history stack and interactive editor Gizmo math.
- Agent performance timelines, lip-sync text synthesis, semantic state machines, MCP stdio server, and LLM adapters.
- Extension marketplace/discovery UI and declarative form rendering.

---

## 2. Transport & Framing

### 2.1 Primary Local Endpoint
- **Windows**: Named Pipe `\\.\pipe\langrig-core-<instanceId>` (default `instanceId = "default"`), security descriptor restricted to current user SID.
- **macOS / Linux**: Unix Domain Socket `$XDG_RUNTIME_DIR/langrig-core-<instanceId>.sock` (fallback `/tmp/langrig-core-<uid>-<instanceId>.sock`, mode `0600`).
- **Discovery Lockfile**: Written atomically on startup to `%LOCALAPPDATA%\QiTideLangRigStudio\core-<instanceId>.json` (or `~/.local/state/langrig/core-<instanceId>.json`) containing `{ pid, protocol, endpoint, token, rhiBackend, startedAt }`.

### 2.2 Wire Framing (Multiplexed Control + High-Frequency Binary Data)
Every packet on the local stream uses an 8-byte little-endian header:

| Offset | Size | Field | Description |
| :--- | :--- | :--- | :--- |
| `0` | `4` | `length` (`uint32`) | Payload byte length (max 16 MiB) |
| `4` | `1` | `channel` (`uint8`) | `0x01` = JSON-RPC 2.0 Control, `0x02` = Binary `ParamFrame`, `0x03` = Binary `TrackingFrame`, `0x04` = Event/Telemetry JSON |
| `5` | `1` | `flags` (`uint8`) | Bit 0: `compressed` (reserved), Bit 1: `urgent` |
| `6` | `2` | `reserved` (`uint16`) | Must be `0` |

> **Latency Target**: Binary `ParamFrame` (`0x02`) and `TrackingFrame` (`0x03`) bypass JSON parsing completely so cursor gaze, gizmo drag, and 60–120Hz tracking incur `< 0.15 ms` IPC overhead with zero heap churn.

---

## 3. Control Plane RPC Methods (`channel = 0x01`)

All control calls follow JSON-RPC 2.0 (`{ "jsonrpc": "2.0", "id": 1, "method": "...", "params": { ... } }`).

### 3.1 Session & Capabilities
| Method | Params | Result |
| :--- | :--- | :--- |
| `core.hello` | `{ clientName, clientVersion, authToken }` | `{ coreVersion, protocol, rhiBackend, gpuName, sharedSurfaceMode, capabilities[] }` |
| `core.metrics` | `{ detailed?: bool }` | `{ fps, frameMs, deformMs, physicsMs, drawMs, presentMs, vramMB, activeParts, droppedFrames }` |
| `core.shutdown` | `{ force?: bool }` | `{ ok: true }` (when `force=false`, refuses if active broadcast output or other attached clients exist) |

### 3.2 Scene Lifecycle & Live Delta Preview
| Method | Params | Result |
| :--- | :--- | :--- |
| `scene.load` | `{ path, variant?: string, preserveCamera?: bool }` | `{ ok, modelId, modelName, schemaVersion, canvas, nodeCount, paramCount, expressionIds[], motionIds[] }` |
| `scene.reload` | `{ scope?: "all" \| "artwork" \| "rig" }` | `{ ok, reloadCount, elapsedMs }` |
| `scene.applyDelta` | `{ revision: int, ops: DeltaOp[] }` | `{ ok, appliedRevision }` — applies real-time in-memory edits (node transform/opacity/blendMode, parameter binding, physics chain, tracking profile) from `Workspace` or Agent without touching disk! |
| `scene.setExpression` | `{ id, active: bool, exclusive?: bool }` | `{ ok, activeExpressions[] }` |
| `scene.controlMotion` | `{ action: "play"\|"pause"\|"resume"\|"stop"\|"seek", id?, loop?, speed?, timeSec? }` | `{ ok, motionState }` |
| `scene.impulse` | `{ type: "ear_twitch"\|"tail_wag"\|"physics_reset", side?, strength? }` | `{ ok }` |

#### `DeltaOp` Primitives (Used by `Workspace` Live Editing & Undo/Redo)
- `{ op: "node.patch", nodeId, patch: { visible?, opacity?, blendMode?, zIndex?, transform? } }`
- `{ op: "physics.patch", chainId?, patch: { ... } }`
- `{ op: "skeleton.patch", patch: { skin?, slots?, bones?, ik? } }`
- `{ op: "binding.replace", bindingId, binding: { ... } }`

### 3.3 Rendering, View, PostFX & Output
| Method | Params | Result |
| :--- | :--- | :--- |
| `render.setSurface` | `{ surfaceId, width, height, targetFps, perfTier, backdrop }` | `{ ok, surface: SharedSurfaceDescriptor }` |
| `render.setView` | `{ zoom?, panX?, panY?, wireframe?, skeletonOverlay?, head9Axis?, paused? }` | `{ ok }` |
| `render.setPostFx` | `{ enabled?, applyToOutput?, preset?, shaderPath?, params?: number[], reload?: bool }` | `{ ok, postFxState }` |
| `render.capturePng` | `{ width, height, zoom?, panX?, panY?, transparent?, bgHex?, params?, outPath? }` | `{ ok, path?, bytes }` |
| `output.configure` | `{ spoutEnabled?, spoutName?, syphonEnabled?, cleanWindowOpen?, width?, height?, backdrop?, alwaysOnTop?, clickThrough? }` | `{ ok, outputState }` |

### 3.4 Tracking Control
| Method | Params | Result |
| :--- | :--- | :--- |
| `tracking.configure` | `{ provider: "vts_udp"\|"external", enabled?, host?, port?, smoothing?, adaptiveTier?, profile?: TrackingProfile }` | `{ ok, trackingState }` |
| `tracking.calibrate` | `{}` | `{ ok }` |

---

## 4. Cross-Platform Zero-Copy Shared Surface Contract

When a Thin Shell calls `render.setSurface`, `langrig-core` allocates an OS-native cross-process GPU texture and returns a `SharedSurfaceDescriptor`:

```json
{
  "surfaceId": "studio_main",
  "width": 1280,
  "height": 720,
  "pixelFormat": "BGRA8_UNORM",
  "backend": "d3d11",
  "handleType": "dxgi_nt_handle",
  "handleValue": "0x00000000000004A8",
  "syncMode": "keyed_mutex",
  "generation": 3
}
```

### Platform Mapping
| OS | RHI Backend | `handleType` | Synchronization | Broadcast Output |
| :--- | :--- | :--- | :--- | :--- |
| **Windows** | `d3d11` / `vulkan` | `dxgi_nt_handle` (duplicated into client PID via `DuplicateHandle`) | `IDXGIKeyedMutex` (key `0` = Core write, key `1` = Shell read) or Timeline Fence | Spout2 (`ID3D11Texture2D` shared) |
| **macOS** | `metal` | `iosurface_id` (`IOSurfaceID` global lookup) | `MTLSharedEvent` / double-buffered surface pair | Syphon (`MTLTexture` / `IOSurface`) |
| **Linux** | `vulkan` | `dmabuf_fd` (passed via `SCM_RIGHTS` ancillary data) | Vulkan External Semaphore FD (`sync_file`) | OBS Vulkan/PipeWire capture |

> **Non-Blocking Rule**: `langrig-core` MUST NEVER stall its 60–240Hz render/OBS Spout2 loop waiting on a minimized or slow UI shell. If the Shell fails to acquire/release the preview surface within 2ms, Core skips copying to the preview surface while keeping Spout2/Syphon broadcast output at full frame rate.

---

## 5. High-Frequency Binary Frames (`channel = 0x02` / `0x03`)

### 5.1 `ParamFrame` (`0x02`)
```text
[uint64 timestampUs][uint16 flags (bit0=resetOthers)][uint16 count]
Repeated `count` times:
  [uint16 paramIdLen][utf8 paramId][float32 value]
```
(Optionally supports compact numeric slot indices negotiated during `scene.load` for zero-string updates.)

### 5.2 `TrackingFrame` (`0x03`)
Standardized provider-agnostic face/body tracking packet:
```text
[uint64 timestampUs][uint8 faceFound][uint8 flags][uint16 blendShapeCount]
[float32 headPosX, headPosY, headPosZ]
[float32 headRotX, headRotY, headRotZ]
[float32 eyeLRotX, eyeLRotY, eyeRRotX, eyeRRotY]
Repeated `blendShapeCount` times:
  [uint16 keyLen][utf8 arkitKey][float32 value]
```

---

## 6. Event & Telemetry Stream (`channel = 0x04`)

Server-pushed JSON notifications (clients subscribe selectively to avoid waking idle UI threads):
- `scene.loaded` / `scene.reloaded` / `scene.error`
- `surface.resized` (new `generation` + `SharedSurfaceDescriptor`)
- `metrics.sample` (throttled: 1Hz in `Stage` / background, up to 4Hz when Performance panel is visible)
- `tracking.status` (connection state, packet rate, faceFound transitions)
- `output.status` (Spout2/Syphon active, OBS window state)
