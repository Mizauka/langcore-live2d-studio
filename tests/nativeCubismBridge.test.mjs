import test from 'node:test';
import assert from 'node:assert/strict';
import { isNativeCubismHost, nativeCubismBridge } from '../src/native/nativeCubismBridge.ts';
import { IPhoneVtsTracker } from '../src/engine/iphoneTracker.ts';
import { createDefaultParams, createDefaultTrackingConfig } from '../src/types/live2d.ts';

function installMockNativeWebView() {
  const posted = [];
  const listeners = new Set();

  const mockWindow = {
    __QITIDE_NATIVE_CUBISM__: true,
    location: { search: '?native=1' },
    chrome: {
      webview: {
        postMessage(raw) {
          posted.push(JSON.parse(raw));
        },
        addEventListener(type, fn) {
          if (type === 'message') listeners.add(fn);
        },
        removeEventListener(type, fn) {
          if (type === 'message') listeners.delete(fn);
        },
      },
    },
  };

  const prevWindow = globalThis.window;
  globalThis.window = mockWindow;

  return {
    posted,
    emitHost(payload) {
      for (const fn of listeners) {
        fn({ data: JSON.stringify(payload) });
      }
    },
    restore() {
      if (prevWindow === undefined) {
        delete globalThis.window;
      } else {
        globalThis.window = prevWindow;
      }
    },
  };
}

test('isNativeCubismHost returns false in standard web environment and true in C++ WebView2 host', () => {
  assert.equal(isNativeCubismHost(), false);
  const env = installMockNativeWebView();
  try {
    assert.equal(isNativeCubismHost(), true);
    assert.equal(nativeCubismBridge.isAvailable(), true);
  } finally {
    env.restore();
  }
});

test('nativeCubismBridge deduplicates quantized params:frame and syncs view/ear/tail commands', () => {
  const env = installMockNativeWebView();
  try {
    nativeCubismBridge.init();
    const base = createDefaultParams();
    base.ParamAngleX = 12.34561;
    nativeCubismBridge.sendParamsFrame(base);
    const countAfterFirst = env.posted.filter((m) => m.type === 'params:frame').length;
    assert.equal(countAfterFirst, 1);

    // Sub-1e-4 jitter should be deduplicated (zero redundant IPC traffic)
    base.ParamAngleX = 12.34564;
    nativeCubismBridge.sendParamsFrame(base);
    assert.equal(env.posted.filter((m) => m.type === 'params:frame').length, 1);

    // Meaningful change sends a new frame
    base.ParamAngleX = -18.5;
    nativeCubismBridge.sendParamsFrame(base);
    const frames = env.posted.filter((m) => m.type === 'params:frame');
    assert.equal(frames.length, 2);
    assert.equal(frames[1].params.ParamAngleX, -18.5);

    nativeCubismBridge.triggerEarTwitch('L', 1);
    nativeCubismBridge.triggerTailWag(1);
    assert.ok(env.posted.some((m) => m.type === 'ear:twitch' && m.side === 'L'));
    assert.ok(env.posted.some((m) => m.type === 'tail:wag'));
  } finally {
    env.restore();
  }
});

test('IPhoneVtsTracker routes connect, live tracking packets, hotkeys, and disconnect via native C++ bridge', async () => {
  const env = installMockNativeWebView();
  try {
    const tracker = new IPhoneVtsTracker();
    const probed = await tracker.probeBridge();
    assert.ok(probed);
    assert.equal(tracker.isBridgeAvailable(), true);

    let lastStatus = null;
    const hotkeys = [];
    tracker.subscribe({
      onStatus: (st) => {
        lastStatus = st;
      },
      onHotkey: (hk) => {
        hotkeys.push(hk);
      },
    });

    const connectPromise = tracker.connectPhone('192.168.1.66', 21412);
    const connectReq = env.posted.find((m) => m.type === 'vts:connect');
    assert.ok(connectReq);
    assert.equal(connectReq.ip, '192.168.1.66');
    assert.equal(connectReq.port, 21412);

    env.emitHost({
      type: 'vts:status',
      reqId: connectReq.reqId,
      ok: true,
      status: {
        connected: true,
        receiving: true,
        iphoneIp: '192.168.1.66',
        iphonePort: 21412,
        listenPort: 11125,
        pps: 60,
        pcIps: ['192.168.1.10'],
        lastError: null,
      },
    });

    const connectedStatus = await connectPromise;
    assert.equal(connectedStatus.connected, true);
    assert.equal(lastStatus?.iphoneIp, '192.168.1.66');

    env.emitHost({
      type: 'vts:tracking',
      packet: {
        timestamp: 1000,
        hotkey: 3,
        faceFound: true,
        rotation: { x: 10, y: -5, z: 2 },
        position: { x: 0, y: 0, z: -40 },
        eyeLeft: { x: 0, y: 4, z: 0 },
        eyeRight: { x: 0, y: 4, z: 0 },
        blendShapes: { jawOpen: 0.45, mouthSmileLeft: 0.6, mouthSmileRight: 0.6 },
        pps: 60,
      },
    });

    assert.deepEqual(hotkeys, [3]);
    const cfg = createDefaultTrackingConfig();
    const stepped = tracker.step(cfg);
    assert.equal(stepped.telemetry.faceDetected, true);
    assert.ok(stepped.params);
    assert.ok((stepped.params.ParamMouthOpenY ?? 0) > 0.1);
    assert.ok(env.posted.some((m) => m.type === 'vts:config'));

    tracker.calibrateNeutral();
    assert.ok(env.posted.some((m) => m.type === 'vts:calibrate'));

    const discPromise = tracker.disconnectPhone();
    const discReq = env.posted.find((m) => m.type === 'vts:disconnect');
    assert.ok(discReq);
    env.emitHost({
      type: 'vts:status',
      reqId: discReq.reqId,
      ok: true,
      status: {
        connected: false,
        receiving: false,
        iphoneIp: '192.168.1.66',
        iphonePort: 21412,
        listenPort: 11125,
        pps: 0,
        pcIps: ['192.168.1.10'],
        lastError: null,
      },
    });
    const discStatus = await discPromise;
    assert.equal(discStatus.connected, false);
    tracker.unsubscribe();
  } finally {
    env.restore();
  }
});
