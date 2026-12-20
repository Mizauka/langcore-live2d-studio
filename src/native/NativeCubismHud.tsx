import React, { useEffect, useState } from 'react';
import { Cpu, FolderOpen, RefreshCw, CheckCircle2, AlertCircle } from 'lucide-react';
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
        onToast?.(`已加载 LangRig 原生模型：${res.cubism.modelName}`);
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

  const engineReady = Boolean(status?.coreLoaded);
  const modelReady = Boolean(status?.modelLoaded);

  // Compact bottom-left status pill when C++20 D3D11 LangRig model is actively rendering
  if (engineReady && modelReady && status) {
    return (
      <div
        onMouseDown={(e) => e.stopPropagation()}
        className="fixed left-4 bottom-4 z-30 hidden md:flex items-center gap-2 px-3 py-1.5 rounded-full text-[11.5px] hig-material-elevated pointer-events-auto"
      >
        <Cpu className="w-3.5 h-3.5 text-[var(--md-sys-color-primary)] shrink-0" />
        <span className="font-medium text-[var(--md-sys-color-on-surface)]">
          C++20 D3D11 LangRig
        </span>
        <span className="text-[var(--md-sys-color-on-surface-variant)]">
          {status.modelName} · {status.drawableCount} layers · {status.fps} FPS
          {status.hotReloadCount && status.hotReloadCount > 0
            ? ` · reload #${status.hotReloadCount}`
            : ''}
        </span>
        <button
          type="button"
          onClick={() => {
            nativeCubismBridge.reloadRig();
            onToast?.('已触发 LangRig 热重载');
          }}
          className="md3-interactive px-1.5 py-0.5 rounded-full text-[11px] font-medium cursor-pointer inline-flex items-center gap-1"
          style={{
            background: 'var(--md-sys-color-surface-container-highest)',
            color: 'var(--md-sys-color-on-surface)',
          }}
          title="重新加载当前 .l2rig.json"
        >
          <RefreshCw className="w-3 h-3" />
        </button>
        <button
          type="button"
          onClick={() => nativeCubismBridge.openModelDialog()}
          className="md3-interactive px-2 py-0.5 rounded-full text-[11px] font-medium cursor-pointer"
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

  // Setup guide overlay when waiting for a .l2rig.json model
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
            LangRig Native Engine (C++20 / Direct3D 11)
          </h2>
          <span className="text-[12px] text-[var(--md-sys-color-on-surface-variant)]">
            开放 Agent-Native 格式 · 零 Cubism SDK / 零 WebAssembly
          </span>
        </div>
      </div>

      <div className="flex flex-col gap-2.5 text-[12.5px]">
        <div
          className="rounded-2xl p-3 flex items-start gap-2.5"
          style={{ background: 'var(--md-sys-color-surface-container)' }}
        >
          {engineReady ? (
            <CheckCircle2 className="w-4 h-4 mt-0.5 text-emerald-500 shrink-0" />
          ) : (
            <AlertCircle className="w-4 h-4 mt-0.5 text-amber-500 shrink-0" />
          )}
          <div className="flex flex-col gap-1">
            <span className="font-medium text-[var(--md-sys-color-on-surface)]">
              1. LangRig C++20 Direct3D 11 渲染引擎：{engineReady ? '已就绪' : '初始化中'}
            </span>
            <span className="text-[11.5px] leading-relaxed text-[var(--md-sys-color-on-surface-variant)]">
              原生 Direct3D 11 网格变形 + 480Hz 多段物理 + 250ms 热重载 + VTS iOS ARKit 52 接收。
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
              2. LangRig 模型（.l2rig.json）：{modelReady ? '已加载' : '待加载'}
            </span>
            <span className="text-[11.5px] leading-relaxed text-[var(--md-sys-color-on-surface-variant)]">
              默认自动扫描 models/ 目录下的 .l2rig.json，也可点击下方按钮或按 Ctrl+O 直接打开任意 LangRig 模型，并支持实时修改配置文件热更新。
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
          <span>打开 .l2rig.json 模型 (Ctrl+O)</span>
        </button>
      </div>
    </div>
  );
};
