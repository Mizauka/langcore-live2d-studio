import type {
  FaceTrackingConfig,
  IPhoneBridgeStatus,
  ParamValues,
  PhysicsConfig,
} from '../types/live2d.ts';

export interface NativeVtsRawPacket {
  timestamp: number;
  hotkey: number;
  faceFound: boolean;
  rotation: { x: number; y: number; z: number };
  position: { x: number; y: number; z: number };
  eyeLeft: { x: number; y: number; z: number };
  eyeRight: { x: number; y: number; z: number };
  blendShapes: Record<string, number>;
  pps?: number;
}

export interface NativeCubismStatus {
  engine?: string;
  format?: string;
  rigVersion?: string;
  hotReloadCount?: number;
  renderer: string;
  wasm: boolean;
  coreLoaded: boolean;
  coreStaticLinked: boolean;
  coreVersion: number;
  coreDllPath: string;
  message: string;
  modelLoaded: boolean;
  modelPath: string;
  modelName: string;
  parameterCount: number;
  partCount: number;
  drawableCount: number;
  textureCount: number;
  expressions: string[];
  fps: number;
}

export interface NativeViewSyncInput {
  zoom: number;
  panX: number;
  panY: number;
  backgroundStyle: string;
  bgHex?: string | null;
  darkTheme: boolean;
  renderPaused: boolean;
  showMeshWireframe?: boolean;
  head9AxisEnabled?: boolean;
}

interface WebView2ChromeBridge {
  postMessage(message: string): void;
  addEventListener(type: 'message', listener: (ev: MessageEvent) => void): void;
  removeEventListener(type: 'message', listener: (ev: MessageEvent) => void): void;
}

declare global {
  interface Window {
    __QITIDE_NATIVE_CUBISM__?: boolean;
    chrome?: {
      webview?: WebView2ChromeBridge;
    };
  }
}

export function isNativeCubismHost(): boolean {
  if (typeof window === 'undefined') return false;
  if (window.__QITIDE_NATIVE_CUBISM__ === true) return true;
  if (!window.chrome?.webview) return false;
  const sp = new URLSearchParams(window.location.search);
  return sp.get('native') === '1' || sp.get('native') === 'true';
}

type StatusListener = (cubism: NativeCubismStatus, vts: IPhoneBridgeStatus) => void;
type ModelLoadListener = (result: { ok: boolean; error: string; cubism: NativeCubismStatus }) => void;

interface VtsListeners {
  onStatus?: (status: IPhoneBridgeStatus) => void;
  onTracking?: (packet: NativeVtsRawPacket) => void;
  onHotkey?: (hotkey: number) => void;
}

class NativeCubismBridgeClient {
  private boundWebview: WebView2ChromeBridge | null = null;
  private reqSeq = 1;
  private pendingVtsReqs = new Map<
    number,
    { resolve: (st: IPhoneBridgeStatus) => void; reject: (err: Error) => void }
  >();
  private statusListeners = new Set<StatusListener>();
  private modelLoadListeners = new Set<ModelLoadListener>();
  private vtsListeners: VtsListeners | null = null;
  private latestCubismStatus: NativeCubismStatus | null = null;
  private latestVtsStatus: IPhoneBridgeStatus = {
    connected: false,
    receiving: false,
    iphoneIp: '',
    iphonePort: 21412,
    listenPort: 0,
    pps: 0,
    pcIps: [],
    lastError: null,
  };
  private lastSentParamsJson = '';
  private lastSentViewJson = '';
  private lastSentPartsJson = '';
  private lastSentPhysicsJson = '';
  private lastSentVtsConfigJson = '';

  public isAvailable(): boolean {
    return isNativeCubismHost() && Boolean(window.chrome?.webview);
  }

  public init(): void {
    if (!this.isAvailable()) return;
    const wv = window.chrome!.webview!;
    if (this.boundWebview === wv) return;
    if (this.boundWebview) {
      this.boundWebview.removeEventListener('message', this.handleHostMessage);
    }
    this.boundWebview = wv;
    this.lastSentParamsJson = '';
    this.lastSentViewJson = '';
    this.lastSentPartsJson = '';
    this.lastSentPhysicsJson = '';
    this.lastSentVtsConfigJson = '';
    wv.addEventListener('message', this.handleHostMessage);
    this.post({ type: 'ui:ready' });
  }

  public getLatestCubismStatus(): NativeCubismStatus | null {
    return this.latestCubismStatus;
  }

  public getLatestVtsStatus(): IPhoneBridgeStatus {
    return this.latestVtsStatus;
  }

  public subscribeStatus(fn: StatusListener): () => void {
    this.init();
    this.statusListeners.add(fn);
    if (this.latestCubismStatus) {
      fn(this.latestCubismStatus, this.latestVtsStatus);
    }
    return () => {
      this.statusListeners.delete(fn);
    };
  }

  public subscribeModelLoad(fn: ModelLoadListener): () => void {
    this.init();
    this.modelLoadListeners.add(fn);
    return () => {
      this.modelLoadListeners.delete(fn);
    };
  }

  public subscribeVts(listeners: VtsListeners | null): void {
    this.init();
    this.vtsListeners = listeners;
    if (listeners?.onStatus) {
      listeners.onStatus(this.latestVtsStatus);
    }
  }

  public sendParamsFrame(params: ParamValues): void {
    if (!this.isAvailable()) return;
    // Quantize to 4 decimals so idle frames do not spam IPC
    const compact: Record<string, number> = {};
    for (const [k, v] of Object.entries(params)) {
      if (typeof v === 'number' && Number.isFinite(v)) {
        compact[k] = Math.round(v * 10000) / 10000;
      }
    }
    const encoded = JSON.stringify(compact);
    if (encoded === this.lastSentParamsJson) return;
    this.lastSentParamsJson = encoded;
    window.chrome!.webview!.postMessage(`{"type":"params:frame","params":${encoded}}`);
  }

  public sendExpression(id: string): void {
    this.post({ type: 'expression:set', id });
  }

  public triggerEarTwitch(side: 'L' | 'R' | 'both', strength = 1): void {
    this.post({ type: 'ear:twitch', side, strength });
  }

  public triggerTailWag(strength = 1): void {
    this.post({ type: 'tail:wag', strength });
  }

  public sendPartStates(parts: Record<string, { visible: boolean; opacity: number }>): void {
    if (!this.isAvailable()) return;
    const encoded = JSON.stringify(parts);
    if (encoded === this.lastSentPartsJson) return;
    this.lastSentPartsJson = encoded;
    window.chrome!.webview!.postMessage(`{"type":"parts:update","parts":${encoded}}`);
  }

  public sendPhysicsConfig(config: PhysicsConfig): void {
    if (!this.isAvailable()) return;
    const encoded = JSON.stringify(config);
    if (encoded === this.lastSentPhysicsJson) return;
    this.lastSentPhysicsJson = encoded;
    this.post({ type: 'physics:config', ...config });
  }

  public resetPhysics(): void {
    this.post({ type: 'physics:reset' });
  }

  public sendViewConfig(view: NativeViewSyncInput): void {
    if (!this.isAvailable()) return;
    const payload = {
      type: 'view:update',
      zoom: Math.round(view.zoom * 1000) / 1000,
      panX: Math.round(view.panX * 1000) / 1000,
      panY: Math.round(view.panY * 1000) / 1000,
      backgroundStyle: view.backgroundStyle,
      ...(view.bgHex ? { bgHex: view.bgHex } : {}),
      darkTheme: view.darkTheme,
      renderPaused: view.renderPaused,
      ...(typeof view.showMeshWireframe === 'boolean'
        ? { showMeshWireframe: view.showMeshWireframe }
        : {}),
      ...(typeof view.head9AxisEnabled === 'boolean'
        ? { head9AxisEnabled: view.head9AxisEnabled }
        : {}),
    };
    const encoded = JSON.stringify(payload);
    if (encoded === this.lastSentViewJson) return;
    this.lastSentViewJson = encoded;
    window.chrome!.webview!.postMessage(encoded);
  }

  public patchRig(path: string, value: unknown, save = false): void {
    this.post({ type: 'rig:patch', path, value, save });
  }

  public reloadRig(): void {
    this.post({ type: 'rig:reload' });
  }

  public openModelDialog(): void {
    this.post({ type: 'model:open-dialog' });
  }

  public queryStatus(): void {
    this.post({ type: 'native:query-status' });
  }

  public connectVts(ip: string, port = 21412): Promise<IPhoneBridgeStatus> {
    this.init();
    if (!this.isAvailable()) {
      return Promise.reject(new Error('BRIDGE_UNAVAILABLE'));
    }
    const reqId = ++this.reqSeq;
    return new Promise<IPhoneBridgeStatus>((resolve, reject) => {
      const timer = globalThis.setTimeout(() => {
        if (this.pendingVtsReqs.delete(reqId)) {
          reject(new Error('CONNECT_TIMEOUT'));
        }
      }, 4000);
      this.pendingVtsReqs.set(reqId, {
        resolve: (st) => {
          globalThis.clearTimeout(timer);
          resolve(st);
        },
        reject: (err) => {
          globalThis.clearTimeout(timer);
          reject(err);
        },
      });
      this.post({ type: 'vts:connect', reqId, ip: ip.trim(), port });
    });
  }

  public disconnectVts(): Promise<IPhoneBridgeStatus> {
    this.init();
    if (!this.isAvailable()) {
      return Promise.resolve(this.latestVtsStatus);
    }
    const reqId = ++this.reqSeq;
    return new Promise<IPhoneBridgeStatus>((resolve) => {
      const timer = globalThis.setTimeout(() => {
        if (this.pendingVtsReqs.delete(reqId)) {
          resolve({ ...this.latestVtsStatus, connected: false, receiving: false, pps: 0 });
        }
      }, 2000);
      this.pendingVtsReqs.set(reqId, {
        resolve: (st) => {
          globalThis.clearTimeout(timer);
          resolve(st);
        },
        reject: () => {
          globalThis.clearTimeout(timer);
          resolve({ ...this.latestVtsStatus, connected: false, receiving: false, pps: 0 });
        },
      });
      this.post({ type: 'vts:disconnect', reqId });
    });
  }

  public calibrateVts(): void {
    this.post({ type: 'vts:calibrate' });
  }

  public sendVtsConfig(cfg: FaceTrackingConfig): void {
    if (!this.isAvailable()) return;
    const payload = {
      type: 'vts:config',
      mirror: cfg.mirror,
      smoothing: cfg.smoothing,
      headSensitivity: cfg.headSensitivity,
      eyeSensitivity: cfg.eyeSensitivity,
      mouthSensitivity: cfg.mouthSensitivity,
    };
    const encoded = JSON.stringify(payload);
    if (encoded === this.lastSentVtsConfigJson) return;
    this.lastSentVtsConfigJson = encoded;
    window.chrome!.webview!.postMessage(encoded);
  }

  private post(obj: Record<string, unknown>): void {
    if (!this.isAvailable()) return;
    window.chrome!.webview!.postMessage(JSON.stringify(obj));
  }

  private handleHostMessage = (ev: MessageEvent): void => {
    const data = typeof ev.data === 'string' ? JSON.parse(ev.data) : ev.data;
    if (!data || typeof data.type !== 'string') return;

    if (data.type === 'native:status') {
      if (data.cubism) this.latestCubismStatus = data.cubism as NativeCubismStatus;
      if (data.vts) {
        this.latestVtsStatus = data.vts as IPhoneBridgeStatus;
        this.vtsListeners?.onStatus?.(this.latestVtsStatus);
      }
      if (this.latestCubismStatus) {
        for (const fn of this.statusListeners) {
          fn(this.latestCubismStatus, this.latestVtsStatus);
        }
      }
      return;
    }

    if (data.type === 'native:model-load-result') {
      if (data.cubism) this.latestCubismStatus = data.cubism as NativeCubismStatus;
      for (const fn of this.modelLoadListeners) {
        fn({
          ok: Boolean(data.ok),
          error: typeof data.error === 'string' ? data.error : '',
          cubism: this.latestCubismStatus!,
        });
      }
      return;
    }

    if (data.type === 'vts:status') {
      if (data.status) {
        this.latestVtsStatus = data.status as IPhoneBridgeStatus;
        this.vtsListeners?.onStatus?.(this.latestVtsStatus);
      }
      const reqId = typeof data.reqId === 'number' ? data.reqId : 0;
      const pending = reqId ? this.pendingVtsReqs.get(reqId) : undefined;
      if (pending) {
        this.pendingVtsReqs.delete(reqId);
        if (data.ok === false) {
          pending.reject(new Error(typeof data.error === 'string' ? data.error : 'CONNECT_FAILED'));
        } else {
          pending.resolve(this.latestVtsStatus);
        }
      }
      return;
    }

    if (data.type === 'vts:tracking' && data.packet) {
      this.vtsListeners?.onTracking?.(data.packet as NativeVtsRawPacket);
      return;
    }

    if (data.type === 'vts:hotkey' && typeof data.hotkey === 'number') {
      this.vtsListeners?.onHotkey?.(data.hotkey);
    }
  };
}

export const nativeCubismBridge = new NativeCubismBridgeClient();
