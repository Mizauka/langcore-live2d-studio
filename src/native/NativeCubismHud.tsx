import React, { useEffect, useState } from 'react';
import { Cpu, FolderOpen, CheckCircle2, AlertCircle } from 'lucide-react';
import {
  nativeCubismBridge,
  type NativeCubismStatus,
} from './nativeCubismBridge';

interface NativeCubismHudProps {
  chromeHidden?: boolean;
  onToast?: (msg: string) => void;
}

export const NativeCubismHud: React.FC<NativeCubismHudProps> = ({
  chromeHidden = false,
  onToast,
}) => {
  const [status, setStatus] = useState<NativeCubismStatus | null>(() =>
    nativeCubismBridge.getLatestCubismStatus()
  );

  useEffect(() => {
    const unsubStatus = nativeCubismBridge.subscribeStatus((cubism) => {
      setStatus(cubism);
    });
    const unsubLoad = nativeCubismBridge.subscribeModelLoad((res) => {
      setStatus(res.cubism);
      if (res.ok) {
        onToast?.(`已加载 Cubism 原生模型：${res.cubism.modelName}`);
      } else if (res.error) {
        onToast?.(`模型加载失败：${res.error}`);
      }
    });
    nativeCubismBridge.queryStatus();
    return () => {
      unsubStatus();
      unsubLoad();
    };
  }, [onToast]);

  if (chromeHidden) return null;

  const coreReady = Boolean(status?.coreLoaded);
  const modelReady = Boolean(status?.modelLoaded);

  // Compact bottom-left status pill when C++ Cubism model is actively rendering in D3D11
  if (coreReady && modelReady && status) {
    return (
      <div
        onMouseDown={(e) => e.stopPropagation()}
        className="fixed left-4 bottom-4 z-30 hidden md:flex items-center gap-2 px-3 py-1.5 rounded-full text-[11.5px] hig-material-elevated pointer-events-auto"
      >
        <Cpu className="w-3.5 h-3.5 text-[var(--md-sys-color-primary)] shrink-0" />
        <span className="font-medium text-[var(--md-sys-color-on-surface)]">
          C++ D3D11 Cubism
        </span>
        <span className="text-[var(--md-sys-color-on-surface-variant)]">
          {status.modelName} · {status.drawableCount} meshes · {status.fps} FPS
        </span>
        <button
          type="button"
          onClick={() => nativeCubismBridge.openModelDialog()}
          className="md3-interactive ml-1 px-2 py-0.5 rounded-full text-[11px] font-medium cursor-pointer"
          style={{
            background: 'var(--md-sys-color-secondary-container)',
            color: 'var(--md-sys-color-on-secondary-container)',
          }}
          title="Ctrl+O"
        >
          加载模型
        </button>
      </div>
    );
  }

  // Setup guide overlay when waiting for Live2DCubismCore or initial .model3.json/.moc3
  return (
    <div
      onMouseDown={(e) => e.stopPropagation()}
      className="fixed left-1/2 top-1/2 -translate-x-1/2 -translate-y-1/2 z-20 w-[440px] max-w-[92vw] rounded-[24px] hig-material-elevated p-6 flex flex-col gap-4 pointer-events-auto"
    >
      <div className="flex items-center gap-3">
        <div
          className="w-10 h-10 rounded-2xl flex items-center justify-center shrink-0"
          style={{
            background: 'var(--md-sys-color-primary-container)',
            color: 'var(--md-sys-color-on-primary-container)',
          }}
        >
          <Cpu className="w-5 h-5" />
        </div>
        <div className="flex flex-col">
          <h2 className="text-[15.5px] font-semibold text-[var(--md-sys-color-on-surface)]">
            Cubism SDK C++ Native (Direct3D 11)
          </h2>
          <span className="text-[12px] text-[var(--md-sys-color-on-surface-variant)]">
            纯 C++ 原生硬件渲染 · 零 WebAssembly / WebGL
          </span>
        </div>
      </div>

      <div className="flex flex-col gap-2.5 text-[12.5px]">
        <div
          className="rounded-2xl p-3 flex items-start gap-2.5"
          style={{ background: 'var(--md-sys-color-surface-container)' }}
        >
          {coreReady ? (
            <CheckCircle2 className="w-4 h-4 mt-0.5 text-emerald-500 shrink-0" />
          ) : (
            <AlertCircle className="w-4 h-4 mt-0.5 text-amber-500 shrink-0" />
          )}
          <div className="flex flex-col gap-1">
            <span className="font-medium text-[var(--md-sys-color-on-surface)]">
              1. Live2DCubismCore C++ 运行库：{coreReady ? '已就绪' : '待放入'}
            </span>
            <span className="text-[11.5px] leading-relaxed text-[var(--md-sys-color-on-surface-variant)]">
              {coreReady
                ? status?.coreDllPath || 'Official Live2DCubismCore C++ active'
                : '将官网下载的 CubismSdkForNative-5 中的 Core 文件夹放入 native/third_party/Core（或把 Live2DCubismCore.dll 放到 exe 同目录）。'}
            </span>
          </div>
        </div>

        <div
          className="rounded-2xl p-3 flex items-start gap-2.5"
          style={{ background: 'var(--md-sys-color-surface-container)' }}
        >
          {modelReady ? (
            <CheckCircle2 className="w-4 h-4 mt-0.5 text-emerald-500 shrink-0" />
          ) : (
            <AlertCircle className="w-4 h-4 mt-0.5 text-amber-500 shrink-0" />
          )}
          <div className="flex flex-col gap-1">
            <span className="font-medium text-[var(--md-sys-color-on-surface)]">
              2. Cubism 模型（.model3.json + .moc3）：{modelReady ? '已加载' : '待加载'}
            </span>
            <span className="text-[11.5px] leading-relaxed text-[var(--md-sys-color-on-surface-variant)]">
              默认自动扫描 models/ 目录下的 .model3.json，也可点击下方按钮或按 Ctrl+O 直接打开任意 Cubism 模型。
            </span>
          </div>
        </div>
      </div>

      <div className="flex items-center gap-2 pt-1">
        <button
          type="button"
          onClick={() => nativeCubismBridge.openModelDialog()}
          className="md3-interactive flex-1 h-9 rounded-full text-[13px] font-medium inline-flex items-center justify-center gap-1.5 cursor-pointer"
          style={{
            background: 'var(--md-sys-color-primary)',
            color: 'var(--md-sys-color-on-primary)',
          }}
        >
          <FolderOpen className="w-4 h-4" />
          <span>打开 .model3.json 模型 (Ctrl+O)</span>
        </button>
      </div>
    </div>
  );
};
