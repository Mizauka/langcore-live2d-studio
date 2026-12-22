# 亓月 QiTide Studio (Flutter Native + C++20 Direct3D 11)

专为 **亓月（QiTide）** 打造的纯原生桌面 Live2D 渲染、面捕与直播工作台。采用 **Flutter Desktop（Valance UI）+ 纯 C++20 Direct3D 11 自研 LangRig v1 引擎**，零 Cubism SDK、零 WebView/Electron、零 Web 前端依赖。

## 核心架构

- **纯 C++20 Direct3D 11 渲染引擎（`native/src/`）**：
  - 独立高精度渲染线程（`CreateWaitableTimerExW` + `QueryPerformanceCounter`）与三缓冲 DXGI 共享纹理输出，支持 30 / 60 / 90 / 120 / 144 / 240 / 无限制帧率设置；
  - 完整 2.5D 颅面透视（`SkullSurface`，非九轴与九轴模式均支持远侧压发与头顶无缝衔接）、480 Hz 固定步长弹簧链物理、连续单嘴变形（`mouthBend`）、独立兽耳/尾巴控制与 iPhone VTS UDP 52 通道 ARKit 面捕。
- **Flutter Desktop 界面（`flutter_studio/`）**：
  - 基于 Valance UI Flutter 构建现代桌面工作台，支持明暗主题、实时部件图层/物理/运动学调校、iPhone VTS IP 记忆与持久化设置（`%LOCALAPPDATA%\QiTideLangRigStudio\studio_prefs.json`）。
- **OBS 直播原生适配**：
  - 零拷贝 **Spout2 GPU 共享画面**；
  - 独立无边框 DirectComposition / SwapChain **OBS 透明纯净副窗**；
  - **纯净舞台模式**（`F11` 切换，`Esc` / `F11` 或悬停右上角退出）；
  - 内置 loopback HTTP **OBS 浏览器源**（`http://127.0.0.1:17355/obs`）。
- **开放模型格式与多格式兼容**：
  - **原生 LangRig v1（`models/qitide/`）**：直接存放人类可编辑的多图层 Photoshop 文件（`qitide.psd`）与清单（`qitide.l2rig.json`、`head9axis.json`），零散位图在运行时自动解包缓存至 `%LOCALAPPDATA%\QiTideLangRigStudio\cache\parts\`，支持 Photoshop / CSP / Krita 保存即热重载；
  - **Inochi2D 开放标准（`.inx` / `.inp`）双向互通**：零依赖完整支持导入与导出 Inochi2D（BSD-2-Clause）容器，保留图层树、蒙版、混色模式、参数绑定与 `SimplePhysics`；
  - **多源模型导入**：支持直接导入 Photoshop `.psd`、Spine 3.8–4.x（`.json` / `.atlas`）以及只读迁移导入已有 `.moc3` 模型（零专有 SDK）。
- **Agent-Native CLI 与零依赖 MCP Server（`scripts/`）**：
  - 无需 `npm install`，直接通过 Node.js 原生内置模块提供完整 CLI 与 stdio MCP 控制能力。

## 目录结构

```text
├── flutter_studio/          # Flutter Windows 桌面应用（Valance UI + C++ Runner / Spout2 / OBS）
├── native/src/              # 纯 C++20 LangRig v1 渲染、物理、PSD 解码与 VTS UDP 引擎
├── models/qitide/           # 亓月标准模型包（qitide.l2rig.json + qitide.psd + head9axis.json）
├── schemas/                 # LangRig v1 JSON Schema（l2rig.schema.json）
├── scripts/                 # 零依赖构建脚本、LangRig CLI、PSD 编解码与 stdio MCP Server
├── docs/                    # LangRig v1 格式文档
└── tests/                   # LangRig / PSD / CLI / MCP 自动化测试
```

## 构建与运行（Windows x64）

前置环境：Flutter SDK（Windows Desktop）、Visual Studio 2022 C++ 工具链、同级目录 `ValanceUIFlutter`、Node.js >= 20（仅用于 CLI/MCP/校验脚本）。

```powershell
# 编译 Release 并同步 models/
npm run flutter:build

# 编译并直接启动
npm run flutter:run
```

## 测试与校验

```powershell
# 校验模型清单与 PSD 图层完整性
npm run rig:validate

# 运行 LangRig / PSD / CLI / MCP 单元测试（零第三方依赖）
npm test

# 运行 Flutter 静态分析与单元测试
npm run flutter:analyze
npm run flutter:test
```

## CLI 与 MCP 远程控制

应用启动后默认监听本地环回端口 `http://127.0.0.1:17355`：

```powershell
# 查询 Studio 状态
npm run rig:studio -- status

# 切换表情 / 设置帧率 / 开启 Spout2
npm run rig:studio -- expr happy
npm run rig:studio -- view --fps 120
npm run rig:studio -- obs spout on --width 1920 --height 1080

# 打包为 LangRig v2 单文件 (.l2rig) 或导入开放格式 Inochi2D (.inx / .inp)
npm run rig:pack-l2rig -- models/qitide/qitide.l2rig.json --out ./qitide.l2rig
npm run rig:import-inx -- ./puppet.inx --out ./imported_puppet

# 启动 stdio MCP Server（可供 AI Agent 直接调用）
npm run mcp:studio
```

## 许可协议与无关联声明

- 引擎代码采用 [AGPL-3.0](LICENSE) 协议，部分底层运动学算法源自开源项目 [Misakago/langcore-live2d-studio](https://github.com/Misakago/langcore-live2d-studio)。
- 亓月（QiTide）角色美术素材版权归原作者 **Mizauka** 所有（详见 [models/qitide/LICENSE.md](models/qitide/LICENSE.md)）。
- **无关联声明（Non-Affiliation）**：本项目为独立开发的开放格式 2D 虚拟形象渲染与直播工作台，不含任何 Live2D Cubism SDK 专有组件或 `.moc3` 导出器，与 Live2D Inc.、Inochi2D 及 Esoteric Software 无任何官方关联或授权关系。
