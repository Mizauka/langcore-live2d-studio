# AGENTS.md

QiTide LangRig Studio is a standalone **Flutter Desktop (Windows x64) + Pure C++20 Direct3D 11** Live2D native application with zero Web/WebGL/Electron/Cubism SDK dependencies.

## Architecture
- **C++20 Engine (`native/src/`)**: Single-source-of-truth Direct3D 11 renderer (`langrig_engine.cpp`), 2.5D skull projection & deformation math (`langrig_math.cpp`), 480 Hz spring-pendulum physics (`langrig_physics.cpp`), pure C++ PSD/PSB decoder (`psd_reader.cpp`), manifest loader (`langrig_loader.cpp`), and iPhone VTS UDP tracker (`vts_udp_tracker.cpp`).
- **Flutter Desktop Runner & UI (`flutter_studio/`)**: Valance UI (`ValanceUIFlutter`) workbench, high-precision render thread & triple-buffered DXGI texture bridge (`langrig_flutter_bridge.cpp`), Spout2 sender (`spout_sender.cpp`), frameless OBS clean-feed window (`obs_output_window.cpp`), loopback HTTP control server (`studio_control_server.dart`), and persistent preferences (`studio_prefs_store.dart`).
- **Standard Model Format (`models/<id>/`)**: Editable layered `<id>.psd` + `<id>.l2rig.json` + optional `head9axis.json` + `avatar.png`. Never commit extracted loose `parts/` bitmaps into `models/`; parts are unpacked automatically into `%LOCALAPPDATA%\QiTideLangRigStudio\cache\parts\`.
- **Zero-Dependency Tooling (`scripts/`)**: `build-flutter.ps1`, `l2rig-cli.mjs`, `l2rig-core.mjs`, `psd-codec.mjs`, and `agent-mcp-server.mjs` use only Node.js built-ins (no `node_modules` required).

## Build & Verification Commands
Before rebuilding `qitide_studio.exe`, stop any running `qitide_studio` process so MSVC can write the executable:
```powershell
Stop-Process -Name qitide_studio -Force -ErrorAction SilentlyContinue
pwsh -NoProfile -ExecutionPolicy Bypass -File scripts/build-flutter.ps1
```

Run full validation & test checks:
```powershell
npm run rig:validate
npm test
cd flutter_studio && flutter analyze && flutter test
```

## Visual QA via Live Loopback API
When modifying deformation, shaders, physics, or layout, launch `qitide_studio.exe` and capture multi-angle Direct3D 11 snapshots via `POST http://127.0.0.1:17355/api/studio/render` (or `npm run rig:studio -- render ...`) and inspect the rendered PNGs before finishing.
