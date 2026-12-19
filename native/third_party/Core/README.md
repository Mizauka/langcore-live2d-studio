# Live2D Cubism SDK for Native (`Core`)

Place the `Core` folder from your official `CubismSdkForNative-5-r.x` download into this directory (`native/third_party/Core`), so the layout looks like:

```text
native/third_party/Core/
├── include/
│   └── Live2DCubismCore.h
├── dll/
│   └── windows/
│       └── x86_64/
│           ├── Live2DCubismCore.dll
│           └── Live2DCubismCore.lib
└── lib/
    └── windows/
        └── x86_64/
            └── 143/  (or 142)
                └── Live2DCubismCore_MD.lib
```

## Two Supported Modes
1. **Compile-time link (automatic when `Core/` is placed here before `npm run native:build`)**:
   CMake automatically detects `native/third_party/Core`, links against `Live2DCubismCore.lib` (or static `Live2DCubismCore_MD.lib`), and copies `Live2DCubismCore.dll` beside `QiTideNativeStudio.exe`.
2. **Zero-rebuild drop-in (`Live2DCubismCore.dll` runtime loader)**:
   Even if `QiTideNativeStudio.exe` was already compiled before downloading the SDK, dropping `Core/` here (or placing `Live2DCubismCore.dll` next to `QiTideNativeStudio.exe`) activates full C++ Cubism `.moc3` rendering immediately on launch without recompiling.

> Note: Proprietary `Live2DCubismCore` binaries are git-ignored per the Live2D Proprietary Software License Agreement.
