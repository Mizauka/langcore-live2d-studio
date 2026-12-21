#!/usr/bin/env node
/**
 * Deterministic Live-Streaming Face-Tracking Motion Preset Suite
 *
 * Generates 5 realistic, seeded 60 Hz VTuber face-tracking presets simulating daily live streams:
 *   01_chat_idle      - Reading chat / listening with realistic iPhone TrueDepth sensor micro-noise
 *   02_talk_show      - Rapid conversational dialogue, rich mouth shapes, brows & head gestures
 *   03_gaming_react   - Focused monitor gaze punctuated by sudden dodge/startled/laugh bursts
 *   04_singing_live   - Rhythmic singing sway, sustained vowels with vibrato & full-body physics
 *   05_extreme_stress - Non-stop full-axis high-velocity stress test across all parameter domains
 *
 * Usage:
 *   node benchmarks/stream-motion-presets.mjs list
 *   node benchmarks/stream-motion-presets.mjs export <outDir> [--seconds 10] [--fps 60]
 *   node benchmarks/stream-motion-presets.mjs replay --preset 02_talk_show --port 21412 [--host 127.0.0.1] [--seconds 15] [--fps 60]
 */

import dgram from 'node:dgram';
import fs from 'node:fs';
import path from 'node:path';

export const PARAM_COLUMNS = [
  'ParamAngleX',
  'ParamAngleY',
  'ParamAngleZ',
  'ParamBodyAngleX',
  'ParamBodyAngleY',
  'ParamBodyAngleZ',
  'ParamBodyPosX',
  'ParamBodyPosY',
  'ParamBodyPosZ',
  'ParamEyeLOpen',
  'ParamEyeROpen',
  'ParamEyeLSmile',
  'ParamEyeRSmile',
  'ParamEyeBallX',
  'ParamEyeBallY',
  'ParamBrowLY',
  'ParamBrowRY',
  'ParamMouthOpenY',
  'ParamMouthForm',
  'ParamMouthFunnel',
  'ParamMouthPucker',
  'ParamMouthX',
  'ParamMouthTongueOut',
  'ParamCheek',
];

export const PRESETS = [
  {
    id: '01_chat_idle',
    nameZh: '日常待机 / 读弹幕',
    nameEn: 'Chat Idle & Reading',
    descriptionZh: '模拟看弹幕与轻度互动：真实 iPhone TrueDepth 静止微噪声 + 偶发点头、视线扫屏与自然眨眼',
    descriptionEn: 'Stationary iPhone TrueDepth noise + subtle chat gaze sweeps, micro nods & natural blinks',
  },
  {
    id: '02_talk_show',
    nameZh: '杂谈高语速口播',
    nameEn: 'Fast Talk Show Dialogue',
    descriptionZh: '高频连续说话口型（张嘴/微笑/嘟嘴/圆唇/偶发吐舌）+ 丰富挑眉与自然对话点头摇头',
    descriptionEn: 'Continuous rapid speech mouth shapes, lively brows & natural conversational head gestures',
  },
  {
    id: '03_gaming_react',
    nameZh: '打游戏专注 + 突发反应',
    nameEn: 'Gaming Focus & Burst Reactions',
    descriptionZh: '65% 专注盯屏微动 + 35% 突发大动作（惊吓睁眼张嘴、急转头躲避、大笑晃动）',
    descriptionEn: 'Focused low-motion screen gaze punctuated by sudden startled/dodge/laugh spikes',
  },
  {
    id: '04_singing_live',
    nameZh: '歌回高幅度演出',
    nameEn: 'Singing Live Performance',
    descriptionZh: '韵律性大幅度头身摇摆 + 饱满长音颤音口型 + 闭眼微笑高潮段 + 全身毛发服饰持续物理',
    descriptionEn: 'Rhythmic musical head/body sway, sustained vibrato singing vowels & continuous full-rig physics',
  },
  {
    id: '05_extreme_stress',
    nameZh: '极限全轴狂动压测',
    nameEn: 'Extreme Full-Axis Stress',
    descriptionZh: '全通道高速度同步极限扫频（无静止帧），测试变形、物理与渲染的绝对性能天花板',
    descriptionEn: 'Non-stop simultaneous high-velocity sweeps across every single parameter domain',
  },
];

function clamp(v, lo, hi) {
  return v < lo ? lo : v > hi ? hi : v;
}

function smoothstep(edge0, edge1, x) {
  const t = clamp((x - edge0) / (edge1 - edge0), 0, 1);
  return t * t * (3 - 2 * t);
}

// Deterministic Mulberry32 PRNG so every benchmark run is 100% reproducible
function createRng(seed) {
  let a = seed >>> 0;
  return () => {
    a = (a + 0x6d2b79f5) >>> 0;
    let t = Math.imul(a ^ (a >>> 15), 1 | a);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

function pulseBump(t, period, offset, duration) {
  const local = ((t - offset) % period + period) % period;
  if (local < 0 || local > duration) return 0;
  const u = local / duration;
  return Math.sin(u * Math.PI);
}

/**
 * Evaluates a single deterministic frame at time `t` (seconds) for a preset.
 * Returns BOTH canonical Live2D parameter values AND an equivalent iPhone VTS UDP JSON packet.
 */
export function evaluatePresetFrame(presetId, t, rng) {
  const noise = () => (rng() - 0.5) * 2.0;

  let ax = 0, ay = 0, az = 0;
  let bx = 0, by = 0, bz = 0;
  let px = 0, py = 0, pz = 0;
  let eyeL = 1.0, eyeR = 1.0;
  let smileL = 0.0, smileR = 0.0;
  let gazeX = 0.0, gazeY = 0.0;
  let browL = 0.0, browR = 0.0;
  let mouthOpen = 0.0, mouthForm = 0.12, mouthFunnel = 0.0, mouthPucker = 0.0, mouthX = 0.0, tongueOut = 0.0;
  let cheek = 0.0;

  if (presetId === '01_chat_idle') {
    // Realistic iPhone TrueDepth stationary sensor micro-noise + occasional chat glance & blink
    const glance = pulseBump(t, 4.6, 1.4, 0.9);
    const nod = pulseBump(t, 6.2, 3.1, 0.55);
    const blink = pulseBump(t, 3.4, 0.8, 0.19);
    ax = glance * 3.8 + noise() * 0.03;
    ay = -nod * 2.6 + noise() * 0.03;
    az = glance * 1.1 + noise() * 0.025;
    bx = ax * 0.22;
    bz = az * 0.25;
    px = noise() * 0.002;
    py = noise() * 0.002;
    gazeX = clamp(glance * 0.45 + noise() * 0.003, -1, 1);
    gazeY = clamp(-nod * 0.22 + noise() * 0.003, -1, 1);
    eyeL = clamp(1.0 - blink * 0.96 - Math.abs(noise()) * 0.003, 0, 1);
    eyeR = clamp(1.0 - blink * 0.96 - Math.abs(noise()) * 0.003, 0, 1);
    mouthOpen = Math.abs(noise()) * 0.003;
    mouthForm = 0.14 + Math.abs(noise()) * 0.003;
  } else if (presetId === '02_talk_show') {
    // Fast lively dialogue: rich syllables + conversational gestures + playful wink/tongue
    const syll = 0.5 + 0.5 * Math.sin(t * 13.5) * Math.cos(t * 4.7);
    const phrase = 0.25 + 0.75 * smoothstep(0.05, 0.35, 0.5 + 0.5 * Math.sin(t * 2.1));
    const blink = pulseBump(t, 2.9, 0.6, 0.18);
    const playful = pulseBump(t, 7.5, 4.8, 0.65);

    ax = 12.5 * Math.sin(t * 1.65) + 3.2 * Math.sin(t * 4.1) + noise() * 0.04;
    ay = 6.5 * Math.sin(t * 2.35 + 0.7) + 2.0 * Math.cos(t * 5.2) + noise() * 0.04;
    az = 5.5 * Math.sin(t * 1.25 + 0.4) + noise() * 0.03;
    bx = ax * 0.32;
    by = ay * 0.18;
    bz = az * 0.35;
    px = 0.08 * Math.sin(t * 0.95);
    py = 0.05 * Math.cos(t * 1.4);

    mouthOpen = clamp((0.08 + 0.66 * syll * phrase) + playful * 0.32, 0, 1);
    mouthForm = clamp(0.28 + 0.42 * Math.sin(t * 2.7) + playful * 0.25, -1, 1);
    mouthFunnel = clamp(0.38 * (0.5 + 0.5 * Math.cos(t * 8.4)) * phrase, 0, 1);
    mouthPucker = clamp(0.26 * (0.5 + 0.5 * Math.sin(t * 6.3 + 1.2)) * phrase, 0, 1);
    mouthX = clamp(0.25 * Math.sin(t * 5.1) * phrase, -1, 1);
    tongueOut = playful > 0.35 ? clamp((playful - 0.35) * 1.5, 0, 0.85) : 0.0;

    browL = clamp(0.45 * Math.sin(t * 3.1) + 0.25 * phrase, -1, 1);
    browR = clamp(0.45 * Math.sin(t * 3.1 + 0.2) + 0.25 * phrase, -1, 1);
    gazeX = clamp(0.55 * Math.sin(t * 1.9), -1, 1);
    gazeY = clamp(0.28 * Math.cos(t * 2.4), -1, 1);
    smileL = clamp(Math.max(0, mouthForm - 0.25) * 0.75, 0, 1);
    smileR = smileL;
    eyeL = clamp(1.0 - blink * 0.95, 0, 1);
    eyeR = clamp(1.0 - blink * 0.95 - playful * 0.55, 0, 1);
    cheek = clamp(smileL * 0.55 + playful * 0.35, 0, 1);
  } else if (presetId === '03_gaming_react') {
    // 65% focused screen lock + 35% sudden high-energy gaming reactions (dodge / startled / laugh)
    const dodge = pulseBump(t, 4.0, 1.5, 0.75);
    const startle = pulseBump(t, 5.4, 3.2, 0.65);
    const laugh = pulseBump(t, 6.8, 0.4, 0.95);
    const blink = pulseBump(t, 4.1, 2.0, 0.16);
    const dodgeSign = Math.sin(t * 0.8) >= 0 ? 1 : -1;

    ax = dodgeSign * dodge * 23.0 + Math.sin(t * 0.7) * 1.4 + noise() * 0.04;
    ay = startle * 11.5 - dodge * 5.0 + laugh * 4.5 * Math.sin(t * 16.0) + noise() * 0.04;
    az = dodgeSign * dodge * 12.5 + laugh * 5.0 * Math.cos(t * 10.0) + noise() * 0.03;
    bx = ax * 0.36;
    by = ay * 0.25;
    bz = az * 0.42;
    px = dodgeSign * dodge * 0.38;
    py = startle * 0.24 - dodge * 0.14;
    pz = startle * 0.25;

    gazeX = clamp(0.32 * Math.sin(t * 2.8) + dodgeSign * dodge * 0.55, -1, 1);
    gazeY = clamp(-0.18 + 0.16 * Math.cos(t * 3.3) + startle * 0.45, -1, 1);
    eyeL = clamp(1.0 - blink * 0.94 + startle * 0.15 - laugh * 0.45, 0, 1.15);
    eyeR = eyeL;
    smileL = clamp(laugh * 0.92, 0, 1);
    smileR = smileL;
    browL = clamp(-0.18 + startle * 0.95 + laugh * 0.35, -1, 1);
    browR = browL;
    mouthOpen = clamp(startle * 0.88 + laugh * (0.35 + 0.35 * Math.abs(Math.sin(t * 15.0))) + dodge * 0.18, 0, 1);
    mouthForm = clamp(-startle * 0.45 + laugh * 0.82, -1, 1);
    mouthFunnel = clamp(startle * 0.72, 0, 1);
    cheek = clamp(laugh * 0.65, 0, 1);
  } else if (presetId === '04_singing_live') {
    // Rhythmic musical sway + sustained vibrato vocals + eyes-closed happy peaks
    const beat = t * 2.2;
    const chorus = 0.5 + 0.5 * Math.sin(t * 1.15);
    const vibrato = 0.06 * Math.sin(t * 34.0) * chorus;
    const eyeCloseCrescendo = smoothstep(0.68, 0.92, chorus);

    ax = 19.5 * Math.sin(beat) + 4.0 * Math.sin(beat * 2.0);
    ay = 8.5 * Math.sin(beat * 1.5 + 0.5) + 3.0 * chorus;
    az = 12.0 * Math.cos(beat);
    bx = 7.5 * Math.sin(beat - 0.25);
    by = 3.5 * Math.sin(beat * 2.0);
    bz = 7.2 * Math.cos(beat - 0.2);
    px = 0.24 * Math.sin(beat);
    py = 0.14 * Math.abs(Math.sin(beat));
    pz = 0.18 * chorus;

    mouthOpen = clamp(0.28 + 0.58 * (0.5 + 0.5 * Math.sin(t * 3.8)) + vibrato, 0, 1);
    mouthForm = clamp(0.35 + 0.45 * chorus + 0.15 * Math.sin(t * 2.1), -1, 1);
    mouthFunnel = clamp(0.55 * (0.5 + 0.5 * Math.cos(t * 3.8)), 0, 1);
    mouthPucker = clamp(0.25 * (0.5 + 0.5 * Math.sin(t * 2.9)), 0, 1);
    browL = clamp(0.32 + 0.45 * chorus, -1, 1);
    browR = browL;
    gazeX = clamp(0.42 * Math.sin(beat * 0.7), -1, 1);
    gazeY = clamp(0.25 * Math.sin(beat * 1.3), -1, 1);
    smileL = clamp(0.35 + 0.62 * eyeCloseCrescendo, 0, 1);
    smileR = smileL;
    eyeL = clamp(1.0 - eyeCloseCrescendo * 0.92, 0, 1);
    eyeR = eyeL;
    cheek = clamp(0.25 + 0.55 * chorus, 0, 1);
  } else {
    // 05_extreme_stress: full-axis high-velocity continuous sweeps across all domains
    ax = 27.0 * Math.sin(t * 3.4);
    ay = 18.0 * Math.cos(t * 2.9);
    az = 16.0 * Math.sin(t * 2.3 + 0.8);
    bx = 9.5 * Math.sin(t * 2.7);
    by = 6.0 * Math.cos(t * 3.1);
    bz = 9.5 * Math.cos(t * 2.1);
    px = 0.45 * Math.sin(t * 2.5);
    py = 0.35 * Math.cos(t * 3.3);
    pz = 0.35 * Math.sin(t * 1.9);
    gazeX = Math.sin(t * 5.2);
    gazeY = Math.cos(t * 4.7);
    const blk = 0.5 + 0.5 * Math.sin(t * 7.5);
    eyeL = clamp(blk, 0.05, 1.0);
    eyeR = clamp(0.5 + 0.5 * Math.cos(t * 7.5), 0.05, 1.0);
    smileL = 0.5 + 0.5 * Math.sin(t * 4.2);
    smileR = smileL;
    browL = Math.sin(t * 5.8);
    browR = Math.cos(t * 5.5);
    mouthOpen = 0.5 + 0.5 * Math.sin(t * 11.0);
    mouthForm = Math.sin(t * 4.5);
    mouthFunnel = 0.5 + 0.5 * Math.cos(t * 9.5);
    mouthPucker = 0.5 + 0.5 * Math.sin(t * 8.1);
    mouthX = 0.6 * Math.sin(t * 6.4);
    tongueOut = mouthOpen > 0.55 ? (mouthOpen - 0.55) * 1.8 : 0.0;
    cheek = 0.5 + 0.5 * Math.sin(t * 3.9);
  }

  const params = {
    ParamAngleX: ax,
    ParamAngleY: ay,
    ParamAngleZ: az,
    ParamBodyAngleX: bx,
    ParamBodyAngleY: by,
    ParamBodyAngleZ: bz,
    ParamBodyPosX: px,
    ParamBodyPosY: py,
    ParamBodyPosZ: pz,
    ParamEyeLOpen: eyeL,
    ParamEyeROpen: eyeR,
    ParamEyeLSmile: smileL,
    ParamEyeRSmile: smileR,
    ParamEyeBallX: gazeX,
    ParamEyeBallY: gazeY,
    ParamBrowLY: browL,
    ParamBrowRY: browR,
    ParamMouthOpenY: mouthOpen,
    ParamMouthForm: mouthForm,
    ParamMouthFunnel: mouthFunnel,
    ParamMouthPucker: mouthPucker,
    ParamMouthX: mouthX,
    ParamMouthTongueOut: tongueOut,
    ParamCheek: cheek,
  };

  // Equivalent iPhone VTube Studio UDP JSON packet (matching VtsUdpTracker ARKit 52 schema)
  const smilePos = Math.max(0, mouthForm);
  const frownPos = Math.max(0, -mouthForm);
  const vtsPacket = {
    Timestamp: Math.round(t * 1000),
    Hotkey: -1,
    FaceFound: true,
    Rotation: {
      x: Number((ax / 1.15).toFixed(4)),
      y: Number((ay / 1.15).toFixed(4)),
      z: Number((az / 1.15).toFixed(4)),
    },
    Position: {
      x: Number((px * 3.0).toFixed(4)),
      y: Number((py * 3.0).toFixed(4)),
      z: Number((pz * 3.0).toFixed(4)),
    },
    EyeLeft: { x: Number((gazeY * 14.0).toFixed(3)), y: Number((gazeX * 18.0).toFixed(3)), z: 0 },
    EyeRight: { x: Number((gazeY * 14.0).toFixed(3)), y: Number((gazeX * 18.0).toFixed(3)), z: 0 },
    BlendShapes: [
      { k: 'JawOpen', v: Number(mouthOpen.toFixed(4)) },
      { k: 'MouthSmileLeft', v: Number(smilePos.toFixed(4)) },
      { k: 'MouthSmileRight', v: Number(smilePos.toFixed(4)) },
      { k: 'MouthFrownLeft', v: Number(frownPos.toFixed(4)) },
      { k: 'MouthFrownRight', v: Number(frownPos.toFixed(4)) },
      { k: 'MouthFunnel', v: Number(mouthFunnel.toFixed(4)) },
      { k: 'MouthPucker', v: Number(mouthPucker.toFixed(4)) },
      { k: 'MouthLeft', v: Number(Math.max(0, -mouthX).toFixed(4)) },
      { k: 'MouthRight', v: Number(Math.max(0, mouthX).toFixed(4)) },
      { k: 'TongueOut', v: Number(tongueOut.toFixed(4)) },
      { k: 'EyeBlinkLeft', v: Number(clamp(1.0 - eyeL, 0, 1).toFixed(4)) },
      { k: 'EyeBlinkRight', v: Number(clamp(1.0 - eyeR, 0, 1).toFixed(4)) },
      { k: 'EyeSquintLeft', v: Number(smileL.toFixed(4)) },
      { k: 'EyeSquintRight', v: Number(smileR.toFixed(4)) },
      { k: 'BrowInnerUp', v: Number(Math.max(0, (browL + browR) * 0.5).toFixed(4)) },
      { k: 'BrowOuterUpLeft', v: Number(Math.max(0, browL).toFixed(4)) },
      { k: 'BrowOuterUpRight', v: Number(Math.max(0, browR).toFixed(4)) },
      { k: 'BrowDownLeft', v: Number(Math.max(0, -browL).toFixed(4)) },
      { k: 'BrowDownRight', v: Number(Math.max(0, -browR).toFixed(4)) },
      { k: 'CheekPuff', v: Number((cheek * 0.45).toFixed(4)) },
    ],
  };

  return { params, vtsPacket };
}

export function exportAllPresets(outDir, seconds = 10, fps = 60) {
  fs.mkdirSync(outDir, { recursive: true });
  const totalFrames = Math.max(1, Math.round(seconds * fps));
  const summary = [];

  for (let pi = 0; pi < PRESETS.length; ++pi) {
    const preset = PRESETS[pi];
    const rng = createRng(10007 + pi * 7919);
    const csvLines = [`tSec,${PARAM_COLUMNS.join(',')}`];
    const vtsLines = [];

    for (let f = 0; f < totalFrames; ++f) {
      const t = f / fps;
      const { params, vtsPacket } = evaluatePresetFrame(preset.id, t, rng);
      const vals = PARAM_COLUMNS.map((k) => Number(params[k]).toFixed(5));
      csvLines.push(`${t.toFixed(5)},${vals.join(',')}`);
      vtsLines.push(JSON.stringify(vtsPacket));
    }

    const csvPath = path.join(outDir, `${preset.id}.csv`);
    const vtsPath = path.join(outDir, `${preset.id}.vts.ndjson`);
    fs.writeFileSync(csvPath, `${csvLines.join('\n')}\n`, 'utf8');
    fs.writeFileSync(vtsPath, `${vtsLines.join('\n')}\n`, 'utf8');
    summary.push({ ...preset, frames: totalFrames, fps, seconds, csvPath, vtsPath });
  }

  const manifestPath = path.join(outDir, 'presets.manifest.json');
  fs.writeFileSync(manifestPath, `${JSON.stringify({ fps, seconds, presets: summary }, null, 2)}\n`, 'utf8');
  return { manifestPath, presets: summary };
}

async function replayPresetUdp(presetId, host, port, seconds, fps) {
  const preset = PRESETS.find((p) => p.id === presetId);
  if (!preset) {
    throw new Error(`Unknown preset "${presetId}". Available: ${PRESETS.map((p) => p.id).join(', ')}`);
  }
  const sock = dgram.createSocket('udp4');
  const rng = createRng(10007 + PRESETS.indexOf(preset) * 7919);
  const totalFrames = Math.max(1, Math.round(seconds * fps));
  const startNs = process.hrtime.bigint();

  console.log(`[Preset Replay] Streaming "${preset.id}" (${preset.nameZh}) -> udp://${host}:${port} (${fps} Hz, ${seconds}s, ${totalFrames} pkts)`);
  try {
    for (let f = 0; f < totalFrames; ++f) {
      const t = f / fps;
      const { vtsPacket } = evaluatePresetFrame(preset.id, t, rng);
      const buf = Buffer.from(JSON.stringify(vtsPacket), 'utf8');
      sock.send(buf, port, host);
      const targetNs = startNs + BigInt(Math.round(((f + 1) / fps) * 1e9));
      const waitMs = Number(targetNs - process.hrtime.bigint()) / 1e6;
      if (waitMs > 1.0) {
        await new Promise((r) => setTimeout(r, Math.floor(waitMs)));
      }
    }
  } finally {
    sock.close();
  }
  console.log(`[Preset Replay] Completed ${totalFrames} packets.`);
}

// CLI Entrypoint
const isMain = process.argv[1] && path.resolve(process.argv[1]) === path.resolve(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '$1'));
if (isMain) {
  const cmd = process.argv[2] || 'list';
  const getFlag = (name, def) => {
    const idx = process.argv.indexOf(name);
    return idx >= 0 && idx + 1 < process.argv.length ? process.argv[idx + 1] : def;
  };
  if (cmd === 'list') {
    for (const p of PRESETS) {
      console.log(`${p.id.padEnd(20)} | ${p.nameZh} (${p.nameEn}) — ${p.descriptionZh}`);
    }
  } else if (cmd === 'export') {
    const outDir = process.argv[3] || path.join(process.cwd(), 'benchmarks', 'tracks');
    const seconds = Number(getFlag('--seconds', '10'));
    const fps = Number(getFlag('--fps', '60'));
    const res = exportAllPresets(outDir, seconds, fps);
    console.log(JSON.stringify({ ok: true, count: res.presets.length, manifest: res.manifestPath }, null, 2));
  } else if (cmd === 'replay') {
    const preset = getFlag('--preset', '02_talk_show');
    const host = getFlag('--host', '127.0.0.1');
    const port = Number(getFlag('--port', '21412'));
    const seconds = Number(getFlag('--seconds', '15'));
    const fps = Number(getFlag('--fps', '60'));
    await replayPresetUdp(preset, host, port, seconds, fps);
  } else {
    console.error(`Unknown command: ${cmd}. Use list | export | replay.`);
    process.exit(1);
  }
}
