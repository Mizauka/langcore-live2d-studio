# QiTide Cubism Native Model Directory (`models/qitide`)

`QiTideNativeStudio.exe` automatically scans `models/qitide/` (and `models/`) on startup and loads the first `.model3.json` + `.moc3` Cubism model it finds:

```text
models/qitide/
├── qitide.model3.json
├── qitide.moc3
├── qitide.physics3.json
├── qitide.cdi3.json
├── qitide.1024/ (or texture_00.png ...)
└── expressions/
    ├── happy.exp3.json
    ├── shock.exp3.json
    └── ...
```

You can also press `Ctrl+O` (or click **加载模型** in the bottom-left native HUD) at any time to hot-swap any `.model3.json` Cubism 3/4/5 model in Direct3D 11.
