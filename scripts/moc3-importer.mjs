/**
 * Live2D Cubism (.model3.json / .moc3) -> LangRig v1 (.psd + .l2rig.json)
 * Static Layer-Extraction & Skeleton-Reconstruction Migration Tool.
 *
 * Architecture:
 *   1. Invokes native `moc3_extractor.exe` (which dynamically loads official
 *      `Live2DCubismCore.dll` at runtime — zero proprietary SDK files in repo)
 *      to rasterize every drawable with 2x2 SSAA bilinear UV sampling AND run
 *      live single-parameter probes (`ParamAngleX/Y/Z`, `ParamEyeLOpen/ROpen`,
 *      `ParamEyeBallX/Y`, `ParamBrowLY/RY`, `ParamMouthOpenY/Form`, `ParamCheek`,
 *      `ParamBodyAngleX/Z`, `ParamBreath`, `ParamHair*`, and `.physics3.json` groups).
 *   2. Merges Cubism Skinning chains (e.g. `*_Skinning` / `(スキニング)`) into
 *      continuous seamless RGBA strands so LangRig's mesh bends them with zero cracks.
 *   3. Deduplicates Cubism translucent over-bangs overlay hacks (`opacity <= 0.65`
 *      duplicates masked onto hair/eyes), because LangRig renders over-bangs brows
 *      and lashes natively via `kinematics.eyes.overBangs*Alpha`.
 *   4. Fuses live probe deltas + clipping-mask graph + multi-language EN/JA/ZH
 *      ID/PartDisplayName heuristics + spatial geometry to classify every layer into
 *      canonical LangRig v1 roles, anchors, pivots, mesh grids, blend modes, and
 *      expressions.
 *   5. Writes an artist-editable `<id>.psd`, schema-validated `<id>.l2rig.json`,
 *      and `<id>.migration-report.json`.
 */

import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import {
  DEFAULT_KINEMATICS,
  DEFAULT_PHYSICS_SPEC,
  VALID_BLEND_MODES,
  cloneJson,
  validateLangRig,
} from './l2rig-core.mjs';
import { writePsdFromLayers } from './psd-codec.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, '..');

// Standard 68 LangRig v1 parameter metadata (matches native LangRigEngine ParamId table)
const STANDARD_LANGRIG_PARAMS = [
  { id: 'ParamAngleX', label: 'Angle X', labelZh: '左右转 (X)', group: 'head', min: -30, max: 30, defaultValue: 0, step: 0.5, unit: '°' },
  { id: 'ParamAngleY', label: 'Angle Y', labelZh: '上下抬 (Y)', group: 'head', min: -30, max: 30, defaultValue: 0, step: 0.5, unit: '°' },
  { id: 'ParamAngleZ', label: 'Angle Z', labelZh: '倾斜 (Z)', group: 'head', min: -30, max: 30, defaultValue: 0, step: 0.5, unit: '°' },
  { id: 'ParamEyeLOpen', label: 'Left Eye Open', labelZh: '左眼开合', group: 'eyes', min: 0, max: 1.25, defaultValue: 1, step: 0.01 },
  { id: 'ParamEyeROpen', label: 'Right Eye Open', labelZh: '右眼开合', group: 'eyes', min: 0, max: 1.25, defaultValue: 1, step: 0.01 },
  { id: 'ParamEyeLSmile', label: 'Left Eye Smile', labelZh: '左眼微笑', group: 'eyes', min: 0, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamEyeRSmile', label: 'Right Eye Smile', labelZh: '右眼微笑', group: 'eyes', min: 0, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamEyeBallX', label: 'Gaze X', labelZh: '视线水平', group: 'eyes', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamEyeBallY', label: 'Gaze Y', labelZh: '视线垂直', group: 'eyes', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamEyeStarry', label: 'Starry Eyes', labelZh: '星星眼', group: 'eyes', min: 0, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamBrowLY', label: 'Left Brow Y', labelZh: '左眉上下', group: 'brows', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamBrowRY', label: 'Right Brow Y', labelZh: '右眉上下', group: 'brows', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamBrowLAngle', label: 'Left Brow Angle', labelZh: '左眉角度', group: 'brows', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamBrowRAngle', label: 'Right Brow Angle', labelZh: '右眉角度', group: 'brows', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamBrowLForm', label: 'Left Brow Form', labelZh: '左眉变形', group: 'brows', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamBrowRForm', label: 'Right Brow Form', labelZh: '右眉变形', group: 'brows', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamMouthOpenY', label: 'Mouth Open', labelZh: '张嘴', group: 'mouth', min: 0, max: 1.25, defaultValue: 0, step: 0.01 },
  { id: 'ParamMouthForm', label: 'Mouth Form', labelZh: '嘴型笑撇', group: 'mouth', min: -1, max: 1, defaultValue: 0.2, step: 0.01 },
  { id: 'ParamMouthFunnel', label: 'Mouth Funnel', labelZh: '圆唇 O', group: 'mouth', min: 0, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamMouthPucker', label: 'Mouth Pucker', labelZh: '嘟嘴 U', group: 'mouth', min: 0, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamMouthX', label: 'Mouth X', labelZh: '嘴偏移', group: 'mouth', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamMouthTongueOut', label: 'Tongue Out', labelZh: '吐舌', group: 'mouth', min: 0, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamCheek', label: 'Blush', labelZh: '脸红', group: 'face', min: 0, max: 1, defaultValue: 0.15, step: 0.01 },
  { id: 'ParamCheekPuff', label: 'Cheek Puff', labelZh: '鼓腮', group: 'face', min: 0, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamBodyAngleX', label: 'Body X', labelZh: '身体左右', group: 'body', min: -10, max: 10, defaultValue: 0, step: 0.2, unit: '°' },
  { id: 'ParamBodyAngleY', label: 'Body Y', labelZh: '身体上下', group: 'body', min: -10, max: 10, defaultValue: 0, step: 0.2, unit: '°' },
  { id: 'ParamBodyAngleZ', label: 'Body Z', labelZh: '身体倾斜', group: 'body', min: -10, max: 10, defaultValue: 0, step: 0.2, unit: '°' },
  { id: 'ParamBreath', label: 'Breath', labelZh: '呼吸', group: 'body', min: 0, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamArmLA', label: 'Left Arm', labelZh: '左臂动作', group: 'body', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamArmRA', label: 'Right Arm', labelZh: '右臂动作', group: 'body', min: -1, max: 1, defaultValue: 0, step: 0.01 },
];

const KNOWN_LANGRIG_PARAM_IDS = new Set([
  ...STANDARD_LANGRIG_PARAMS.map((p) => p.id),
  'ParamEyeBallDiffX', 'ParamEyeBallDiffY', 'ParamMouthPress', 'ParamMouthShrug',
  'ParamMouthUpperUp', 'ParamMouthLowerDown', 'ParamNoseSneer', 'ParamHeadPosX',
  'ParamHeadPosY', 'ParamHeadPosZ', 'ParamCatEarGlow', 'ParamEarLDroop',
  'ParamEarRDroop', 'ParamTailSide', 'ParamTailPos', 'ParamTailHeight',
  'ParamTailSwayManual', 'ParamHairFront', 'ParamHairSide', 'ParamHairSideL',
  'ParamHairSideR', 'ParamHairBack', 'ParamAhoge', 'ParamEarBounceL',
  'ParamEarBounceR', 'ParamEyeJellyX', 'ParamEyeJellyY', 'ParamLashWiggle',
  'ParamSkirtSway', 'ParamRibbonSway', 'ParamTailSway', 'ParamBustX', 'ParamBustY',
]);

const DEFAULT_EXPRESSIONS = [
  {
    id: 'default',
    name: 'Neutral',
    nameZh: '默认',
    accent: '#2E66E5',
    description: 'Standard neutral idle expression',
    params: {
      ParamEyeLOpen: 1,
      ParamEyeROpen: 1,
      ParamEyeLSmile: 0,
      ParamEyeRSmile: 0,
      ParamBrowLY: 0,
      ParamBrowRY: 0,
      ParamMouthOpenY: 0,
      ParamMouthForm: 0.2,
      ParamCheek: 0.15,
    },
  },
  {
    id: 'happy',
    name: 'Happy',
    nameZh: '开心',
    accent: '#3BA0F2',
    description: 'Cheerful smile',
    params: {
      ParamEyeLOpen: 0.92,
      ParamEyeROpen: 0.92,
      ParamEyeLSmile: 0.72,
      ParamEyeRSmile: 0.72,
      ParamBrowLY: 0.4,
      ParamBrowRY: 0.4,
      ParamMouthOpenY: 0.42,
      ParamMouthForm: 0.92,
      ParamCheek: 0.65,
    },
  },
  {
    id: 'surprised',
    name: 'Surprised',
    nameZh: '惊讶',
    accent: '#F59E0B',
    description: 'Wide eyes and open mouth',
    params: {
      ParamEyeLOpen: 1.2,
      ParamEyeROpen: 1.2,
      ParamBrowLY: 0.85,
      ParamBrowRY: 0.85,
      ParamMouthOpenY: 0.78,
      ParamMouthForm: -0.2,
      ParamMouthFunnel: 0.65,
      ParamCheek: 0.25,
    },
  },
  {
    id: 'shy',
    name: 'Shy',
    nameZh: '害羞',
    accent: '#EC4899',
    description: 'Blushing shy look',
    params: {
      ParamEyeLOpen: 0.82,
      ParamEyeROpen: 0.82,
      ParamEyeLSmile: 0.25,
      ParamEyeRSmile: 0.25,
      ParamBrowLY: -0.25,
      ParamBrowRY: -0.25,
      ParamBrowLAngle: 0.4,
      ParamBrowRAngle: 0.4,
      ParamMouthOpenY: 0.08,
      ParamMouthForm: -0.15,
      ParamCheek: 1.0,
    },
  },
  {
    id: 'sleepy',
    name: 'Sleepy',
    nameZh: '困倦',
    accent: '#8B5CF6',
    description: 'Half-lidded relaxed eyes',
    params: {
      ParamEyeLOpen: 0.48,
      ParamEyeROpen: 0.48,
      ParamBrowLY: -0.3,
      ParamBrowRY: -0.3,
      ParamMouthOpenY: 0.12,
      ParamMouthForm: -0.1,
      ParamCheek: 0.2,
    },
  },
];

// ---------------------------------------------------------------------------
// Tool & DLL Discovery
// ---------------------------------------------------------------------------

export function discoverMoc3Extractor(explicitPath) {
  const candidates = [
    explicitPath,
    process.env.LANGRIG_MOC3_EXTRACTOR,
    path.join(REPO_ROOT, 'flutter_studio', 'build', 'windows', 'x64', 'runner', 'Release', 'moc3_extractor.exe'),
    path.join(REPO_ROOT, 'flutter_studio', 'build', 'windows', 'x64', 'runner', 'Debug', 'moc3_extractor.exe'),
    path.join(REPO_ROOT, 'native', 'build', 'Release', 'moc3_extractor.exe'),
    path.join(REPO_ROOT, 'tools', 'moc3_extractor.exe'),
  ].filter(Boolean);

  for (const cand of candidates) {
    const abs = path.resolve(cand);
    if (fs.existsSync(abs) && fs.statSync(abs).isFile()) return abs;
  }
  return null;
}

export function discoverCubismCoreDll(explicitPath) {
  const candidates = [
    explicitPath,
    process.env.CUBISM_CORE_DLL,
    path.join(REPO_ROOT, 'flutter_studio', 'build', 'windows', 'x64', 'runner', 'Release', 'Live2DCubismCore.dll'),
    path.join(REPO_ROOT, 'tools', 'Live2DCubismCore.dll'),
    path.join(REPO_ROOT, 'Live2DCubismCore.dll'),
  ].filter(Boolean);

  for (const cand of candidates) {
    const abs = path.resolve(cand);
    if (fs.existsSync(abs) && fs.statSync(abs).isFile()) return abs;
  }

  // Scan %USERPROFILE%\Downloads\CubismSdkForNative*
  const home = os.homedir();
  const dlDir = path.join(home, 'Downloads');
  if (fs.existsSync(dlDir)) {
    try {
      for (const entry of fs.readdirSync(dlDir, { withFileTypes: true })) {
        if (!entry.isDirectory() || !entry.name.startsWith('CubismSdkForNative')) continue;
        const dll = path.join(dlDir, entry.name, 'Core', 'dll', 'windows', 'x86_64', 'Live2DCubismCore.dll');
        if (fs.existsSync(dll)) return dll;
      }
    } catch {
      // ignore permission errors
    }
  }
  return null;
}

// ---------------------------------------------------------------------------
// Helpers: Text, Probes, Geometry
// ---------------------------------------------------------------------------

function round2(n) {
  return Math.round(n * 100) / 100;
}

function clamp(v, lo, hi) {
  return Math.max(lo, Math.min(hi, v));
}

function getBoundsCenter(b) {
  return [b.x + b.w * 0.5, b.y + b.h * 0.5];
}

function getBoundsArea(b) {
  return Math.max(0, b.w) * Math.max(0, b.h);
}

function getDrawableText(d) {
  const parts = [
    d.id || '',
    d.parentPartId || '',
    d.parentPartName || '',
    ...(Array.isArray(d.ancestorPartIds) ? d.ancestorPartIds : []),
    ...(Array.isArray(d.ancestorPartNames) ? d.ancestorPartNames : []),
  ];
  return parts.join(' ');
}

function probe(d, key) {
  return d?.probes?.[key] || null;
}

function probeDisp(d, key) {
  return probe(d, key)?.rmsDisp || 0;
}

function isHeadDominantMotion(d) {
  const az = probeDisp(d, 'angleZ_pos');
  const ax = Math.max(probeDisp(d, 'angleX_pos'), probeDisp(d, 'angleX_neg'));
  const ay = Math.max(probeDisp(d, 'angleY_pos'), probeDisp(d, 'angleY_neg'));
  const bz = probeDisp(d, 'bodyZ_pos');
  const bx = probeDisp(d, 'bodyX_pos');
  return Math.max(az, ax, ay) > 1.8 && Math.max(az, ax, ay) >= Math.max(bz, bx) * 0.22;
}

function detectExplicitSide(text) {
  // Check Japanese/Chinese explicit side markers first
  if (/(?:左目|左眉|左腕|左耳|左足|前髪左|サイドアップ左|横髪左|左\(|_左|左侧|左边)/.test(text)) return 'L';
  if (/(?:右目|右眉|右腕|右耳|右足|前髪右|サイドアップ右|横髪右|右\(|_右|右侧|右边)/.test(text)) return 'R';
  if (/左/.test(text) && !/右/.test(text)) return 'L';
  if (/右/.test(text) && !/左/.test(text)) return 'R';
  // Check English explicit side tokens (avoid false positives like "Layer", "Front", "Hair")
  if (/(?:^|[_\-\s])(left|l)(?:$|[_\-\s\d])|([a-z])L(?:$|_|\d)|Left(?:$|[A-Z_\d])/.test(text)) {
    if (!/(?:^|[_\-\s])(right|r)(?:$|[_\-\s\d])|([a-z])R(?:$|_|\d)|Right(?:$|[A-Z_\d])/.test(text)) {
      return 'L';
    }
  }
  if (/(?:^|[_\-\s])(right|r)(?:$|[_\-\s\d])|([a-z])R(?:$|_|\d)|Right(?:$|[A-Z_\d])/.test(text)) {
    return 'R';
  }
  return null;
}

function resolveSide(d, headCenterX) {
  // 1. Live L/R probes are ground truth (character's Left = viewer's Right!)
  const eL = probeDisp(d, 'eyeL_close') + probeDisp(d, 'eyeL_smile') + probeDisp(d, 'browL_y');
  const eR = probeDisp(d, 'eyeR_close') + probeDisp(d, 'eyeR_smile') + probeDisp(d, 'browR_y');
  if (eL > 1.0 && eL > eR * 1.5) return 'L';
  if (eR > 1.0 && eR > eL * 1.5) return 'R';
  // 2. Explicit text hint
  const txtSide = detectExplicitSide(getDrawableText(d));
  if (txtSide) return txtSide;
  // 3. Spatial position relative to head midline (Cubism/LangRig convention: +X = character Left)
  const [cx] = getBoundsCenter(d.bounds);
  return cx >= headCenterX ? 'L' : 'R';
}

function sanitizeId(raw) {
  return String(raw || 'model')
    .toLowerCase()
    .replace(/[^a-z0-9_]+/g, '_')
    .replace(/^_+|_+$/g, '') || 'imported_model';
}

// ---------------------------------------------------------------------------
// Preprocessing 1: Merge Cubism Skinning Chains into Continuous Strands
// ---------------------------------------------------------------------------

function compositeRgbaOver(dst, dstW, dstH, dstLeft, dstTop, src, srcW, srcH, srcLeft, srcTop) {
  const offX = srcLeft - dstLeft;
  const offY = srcTop - dstTop;
  const x0 = Math.max(0, -offX);
  const y0 = Math.max(0, -offY);
  const x1 = Math.min(srcW, dstW - offX);
  const y1 = Math.min(srcH, dstH - offY);

  for (let sy = y0; sy < y1; sy++) {
    const dy = sy + offY;
    for (let sx = x0; sx < x1; sx++) {
      const dx = sx + offX;
      const si = (sy * srcW + sx) * 4;
      const sa = src[si + 3] / 255;
      if (sa <= 0) continue;

      const di = (dy * dstW + dx) * 4;
      const da = dst[di + 3] / 255;
      const outA = sa + da * (1 - sa);
      if (outA <= 1e-6) continue;

      const invOutA = 1 / outA;
      dst[di] = Math.min(255, Math.round(((src[si] * sa) + (dst[di] * da * (1 - sa))) * invOutA));
      dst[di + 1] = Math.min(255, Math.round(((src[si + 1] * sa) + (dst[di + 1] * da * (1 - sa))) * invOutA));
      dst[di + 2] = Math.min(255, Math.round(((src[si + 2] * sa) + (dst[di + 2] * da * (1 - sa))) * invOutA));
      dst[di + 3] = Math.min(255, Math.round(outA * 255));
    }
  }
}

/**
 * Merges segmented Cubism Skinning drawables (e.g. `ArtMesh61_Skinning` / `(スキニング)`)
 * into single seamless RGBA layers so LangRig bends each hair/ribbon strand continuously.
 */
export function mergeSkinningDrawables(extractedDrawables, loadRgbaFn) {
  const skinGroups = new Map();
  const nonSkin = [];

  for (const d of extractedDrawables) {
    const isSkinPart =
      Boolean(d.parentPartId) &&
      (/skinning/i.test(d.parentPartId) || /スキニング|skinning/i.test(d.parentPartName || '')) &&
      d.capturePose === 'default' &&
      (!d.masks || d.masks.length === 0) &&
      d.defaultOpacity >= 0.95;

    if (isSkinPart) {
      const key = `${d.parentPartId}::${d.blendMode || 'normal'}`;
      if (!skinGroups.has(key)) skinGroups.set(key, []);
      skinGroups.get(key).push(d);
    } else {
      nonSkin.push(d);
    }
  }

  const mergedDrawables = [...nonSkin];
  const mergedBuffers = new Map(); // drawable.id -> Uint8Array
  const mergeNotes = [];

  for (const [, list] of skinGroups.entries()) {
    if (list.length <= 1) {
      mergedDrawables.push(...list);
      continue;
    }
    list.sort((a, b) => a.renderOrder - b.renderOrder);

    let minX = Infinity, minY = Infinity, maxX = -Infinity, maxY = -Infinity;
    for (const d of list) {
      minX = Math.min(minX, d.bounds.x);
      minY = Math.min(minY, d.bounds.y);
      maxX = Math.max(maxX, d.bounds.x + d.bounds.w);
      maxY = Math.max(maxY, d.bounds.y + d.bounds.h);
    }
    const mw = Math.max(1, maxX - minX);
    const mh = Math.max(1, maxY - minY);
    const composite = new Uint8Array(mw * mh * 4);

    if (typeof loadRgbaFn === 'function') {
      for (const d of list) {
        const buf = loadRgbaFn(d);
        if (buf && buf.length === d.bounds.w * d.bounds.h * 4) {
          compositeRgbaOver(
            composite, mw, mh, minX, minY,
            buf, d.bounds.w, d.bounds.h, d.bounds.x, d.bounds.y
          );
        }
      }
    }

    // Merge probe signals by taking max displacement across segments
    const mergedProbes = {};
    for (const d of list) {
      for (const [k, v] of Object.entries(d.probes || {})) {
        if (!mergedProbes[k] || (v.rmsDisp || 0) > (mergedProbes[k].rmsDisp || 0)) {
          mergedProbes[k] = { ...v };
        }
      }
    }

    const rep = list[Math.floor(list.length / 2)];
    const mergedId = `${rep.parentPartId}_merged`;
    const mergedDrawable = {
      ...rep,
      id: mergedId,
      renderOrder: list[0].renderOrder,
      drawOrder: list[0].drawOrder,
      bounds: { x: minX, y: minY, w: mw, h: mh },
      baseCenter: [minX + mw * 0.5, minY + mh * 0.5],
      probes: mergedProbes,
      rgbaFile: null,
      _mergedFrom: list.map((x) => x.id),
    };
    mergedBuffers.set(mergedId, composite);
    mergedDrawables.push(mergedDrawable);
    mergeNotes.push({
      mergedId,
      parentPartId: rep.parentPartId,
      parentPartName: rep.parentPartName || '',
      segmentCount: list.length,
      segmentIds: list.map((x) => x.id),
      bounds: mergedDrawable.bounds,
    });
  }

  mergedDrawables.sort((a, b) => a.renderOrder - b.renderOrder);
  return { drawables: mergedDrawables, mergedBuffers, mergeNotes };
}

// ---------------------------------------------------------------------------
// Preprocessing 2: Deduplicate Cubism Over-Bangs Translucent Overlay Hacks
// ---------------------------------------------------------------------------

/**
 * Cubism models commonly duplicate bangs/brows/lashes with `_2` suffix, `opacity ~ 0.50`,
 * and eye/bangs clipping masks to emulate translucent eyebrows/lashes over bangs.
 * LangRig renders over-bangs translucency natively, so importing the duplicate mesh
 * would cause double-drawn layers and broken multi-mask clipping.
 */
export function filterOverBangsDuplicates(drawables) {
  const byId = new Map(drawables.map((d) => [d.id, d]));
  const kept = [];
  const skipped = [];

  for (const d of drawables) {
    const hasMasks = Array.isArray(d.masks) && d.masks.length > 0;
    const isTranslucent = d.defaultOpacity > 0.05 && d.defaultOpacity <= 0.65;
    const isHiddenOverlayDup = d.defaultOpacity < 0.05 && hasMasks && /_2$/.test(d.id);

    let isDupOverlay = false;
    let baseId = null;

    if ((isTranslucent || isHiddenOverlayDup) && hasMasks) {
      // Check explicit `foo_2` -> `foo` twin with matching bounding box
      if (/_2$/.test(d.id)) {
        const stem = d.id.slice(0, -2);
        const twin = byId.get(stem);
        if (twin && twin.bounds && d.bounds) {
          const nearSameRect =
            Math.abs(twin.bounds.x - d.bounds.x) <= 4 &&
            Math.abs(twin.bounds.y - d.bounds.y) <= 4 &&
            Math.abs(twin.bounds.w - d.bounds.w) <= 6 &&
            Math.abs(twin.bounds.h - d.bounds.h) <= 6;
          if (nearSameRect) {
            isDupOverlay = true;
            baseId = twin.id;
          }
        }
      }
      // Also catch unnamed same-rect translucent overlay masked onto hair/eyes
      if (!isDupOverlay && isTranslucent && d.masks.length >= 2) {
        const twin = drawables.find(
          (o) =>
            o !== d &&
            o.defaultOpacity >= 0.85 &&
            o.renderOrder < d.renderOrder &&
            o.bounds &&
            d.bounds &&
            Math.abs(o.bounds.x - d.bounds.x) <= 2 &&
            Math.abs(o.bounds.y - d.bounds.y) <= 2 &&
            Math.abs(o.bounds.w - d.bounds.w) <= 4 &&
            Math.abs(o.bounds.h - d.bounds.h) <= 4
        );
        if (twin) {
          isDupOverlay = true;
          baseId = twin.id;
        }
      }
    }

    if (isDupOverlay) {
      skipped.push({
        id: d.id,
        baseId,
        reason: 'deduplicated_overbangs_overlay',
        defaultOpacity: d.defaultOpacity,
        masks: d.masks,
      });
    } else {
      kept.push(d);
    }
  }

  return { drawables: kept, skipped };
}

// ---------------------------------------------------------------------------
// Core Hybrid Semantic Classifier (Probes + Clip Graph + EN/JA/ZH + Geometry)
// ---------------------------------------------------------------------------

function buildPhysicsParamLookup(extractData) {
  // Map probe key `phys_<id>` -> combined output parameter names (e.g. "ParamSkirt ParamSkirt2")
  const map = new Map();
  for (const pg of extractData.physicsGroups || []) {
    const outStr = (pg.outputParams || []).join(' ');
    map.set(`phys_${pg.id}`, outStr);
  }
  return map;
}

function getPhysicsTagForDrawable(d, physicsLookup) {
  let bestKey = null;
  let bestDisp = 0;
  for (const [k, v] of Object.entries(d.probes || {})) {
    if (!k.startsWith('phys_')) continue;
    if ((v.rmsDisp || 0) > bestDisp) {
      bestDisp = v.rmsDisp || 0;
      bestKey = k;
    }
  }
  if (!bestKey || bestDisp < 1.5) return '';
  return physicsLookup.get(bestKey) || bestKey;
}

export function classifyExtractedDrawables(extractData, drawablesInput) {
  const drawables = [...drawablesInput].sort((a, b) => a.renderOrder - b.renderOrder);
  const canvasW = extractData.outputCanvas?.width || 996;
  const canvasH = extractData.outputCanvas?.height || 1328;
  const byId = new Map(drawables.map((d) => [d.id, d]));
  const physicsLookup = buildPhysicsParamLookup(extractData);

  // Build reverse mask map: maskId -> [drawables clipped by maskId (non-inverted)]
  const maskedChildren = new Map();
  for (const d of drawables) {
    if (d.invertedMask) continue;
    for (const mId of d.masks || []) {
      if (!maskedChildren.has(mId)) maskedChildren.set(mId, []);
      maskedChildren.get(mId).push(d);
    }
  }

  // ---- PHASE 1: Global Landmarks (Sclera, Face Base, Mouth, Neck, Head Midline) ----

  // 1A. Sclera detection (highest confidence: non-inverted mask of eyeball-moving drawables!)
  const scleraCandidates = [];
  for (const d of drawables) {
    const children = maskedChildren.get(d.id) || [];
    const hasEyeballChild = children.some(
      (c) =>
        probeDisp(c, 'eyeball_x') > 0.6 ||
        probeDisp(c, 'eyeball_y') > 0.6 ||
        /eyeball|目玉|iris|pupil|瞳|irides/i.test(getDrawableText(c))
    );
    const collapsesOnBlink =
      (probe(d, 'eyeL_close')?.heightRatio ?? 1) < 0.45 ||
      (probe(d, 'eyeR_close')?.heightRatio ?? 1) < 0.45;
    const namedSclera = /sclera|白目|eye_white|eyewhite/i.test(getDrawableText(d));

    if (hasEyeballChild || namedSclera) {
      scleraCandidates.push({ d, score: (hasEyeballChild ? 10 : 0) + (collapsesOnBlink ? 5 : 0) + (namedSclera ? 6 : 0) });
    } else if (
      collapsesOnBlink &&
      /parteye|目|eye/i.test(getDrawableText(d)) &&
      d.bounds.w >= 14 &&
      d.bounds.h >= 12 &&
      d.bounds.w < canvasW * 0.25
    ) {
      scleraCandidates.push({ d, score: 3 + getBoundsArea(d.bounds) * 1e-4 });
    }
  }

  scleraCandidates.sort((a, b) => b.score - a.score);
  let scleraL = null;
  let scleraR = null;
  const approxMidX = extractData.estimatedHeadPivot?.[0] ?? canvasW * 0.5;

  for (const { d } of scleraCandidates) {
    const [cx] = getBoundsCenter(d.bounds);
    const side =
      probeDisp(d, 'eyeL_close') > probeDisp(d, 'eyeR_close') + 1.0
        ? 'L'
        : probeDisp(d, 'eyeR_close') > probeDisp(d, 'eyeL_close') + 1.0
          ? 'R'
          : cx >= approxMidX
            ? 'L'
            : 'R';
    if (side === 'L' && !scleraL) scleraL = d;
    else if (side === 'R' && !scleraR) scleraR = d;
  }

  // Fallback sclera: pick two horizontally symmetric eye-sized masks if needed
  const scleraIdSet = new Set([scleraL?.id, scleraR?.id].filter(Boolean));

  // 1B. Face base detection
  let faceBase = null;
  let bestFaceScore = -1;
  const eyeMidX =
    scleraL && scleraR
      ? (getBoundsCenter(scleraL.bounds)[0] + getBoundsCenter(scleraR.bounds)[0]) * 0.5
      : approxMidX;
  const eyeMidY =
    scleraL && scleraR
      ? (getBoundsCenter(scleraL.bounds)[1] + getBoundsCenter(scleraR.bounds)[1]) * 0.5
      : canvasH * 0.22;

  for (const d of drawables) {
    if (scleraIdSet.has(d.id)) continue;
    if (d.defaultOpacity < 0.5) continue;
    const txt = getDrawableText(d);
    const b = d.bounds;
    const area = getBoundsArea(b);
    if (b.w < canvasW * 0.1 || b.h < canvasH * 0.06) continue;
    if (b.h > canvasH * 0.42) continue; // exclude full torso/back hair

    let score = 0;
    if (/(?:^|\b)(face_base|artmeshface)(?:$|\b)/i.test(d.id)) score += 30;
    if (/partface|顔|脸|head_base|face/i.test(txt)) score += 15;
    if (/hair|髪|发|mouth|口|eye|目|cheek|頬|brow|眉|body|体|neck|首|arm|腕|accessories|耳/i.test(txt)) {
      if (!/partface|顔/i.test(d.parentPartId + ' ' + d.parentPartName)) score -= 25;
      else if (/mouth|eye|irides|brow|nose|cheek|hair/i.test(d.id)) score -= 25;
    }
    // Face must cover eye region horizontally and sit vertically around/below eyes
    if (b.x <= eyeMidX && b.x + b.w >= eyeMidX) score += 8;
    if (b.y <= eyeMidY && b.y + b.h >= eyeMidY + 15) score += 8;
    if (isHeadDominantMotion(d)) score += 6;
    if (!d.masks || d.masks.length === 0) score += 4;
    score += Math.min(12, area / 2500);

    if (score > bestFaceScore) {
      bestFaceScore = score;
      faceBase = d;
    }
  }

  const headCenterX =
    scleraL && scleraR
      ? (getBoundsCenter(scleraL.bounds)[0] + getBoundsCenter(scleraR.bounds)[0]) * 0.5
      : faceBase
        ? getBoundsCenter(faceBase.bounds)[0]
        : approxMidX;
  const faceBounds = faceBase?.bounds || {
    x: headCenterX - canvasW * 0.16,
    y: eyeMidY - canvasH * 0.08,
    w: canvasW * 0.32,
    h: canvasH * 0.16,
  };
  const faceTopY = faceBounds.y;
  const faceBotY = faceBounds.y + faceBounds.h;

  // 1C. Mouth drawables pre-collection (to compute mouthCenter and assign cavity vs closed vs tongue)
  const mouthCandidates = [];
  for (const d of drawables) {
    if (d === faceBase || scleraIdSet.has(d.id)) continue;
    const txt = getDrawableText(d);
    const mOpen = probe(d, 'mouth_open');
    const mForm = probe(d, 'mouth_form_pos') || probe(d, 'mouth_form_neg');
    const [cx, cy] = getBoundsCenter(d.bounds);
    const nearMouthZone =
      Math.abs(cx - headCenterX) < faceBounds.w * 0.35 &&
      cy > eyeMidY + faceBounds.h * 0.12 &&
      cy < faceBotY + 12 &&
      d.bounds.w < faceBounds.w * 0.55 &&
      d.bounds.h < faceBounds.h * 0.45;

    const strongMouthProbe =
      (mOpen && (mOpen.rmsDisp > 1.2 || mOpen.areaRatio > 1.5 || (d.defaultOpacity < 0.05 && mOpen.opacity > 0.2))) ||
      (mForm && mForm.rmsDisp > 1.0);
    const namedMouth = /partmouth|mouth|口|嘴|tongue|舌|teeth|歯|lip/i.test(txt);

    if ((namedMouth && !/neck|collar|body|arm|hair/i.test(txt)) || (strongMouthProbe && nearMouthZone)) {
      mouthCandidates.push(d);
    }
  }
  const mouthSet = new Set(mouthCandidates.map((d) => d.id));

  // Choose primary mouth_cavity & mouth_closed inside mouthCandidates
  let mouthCavity = null;
  let mouthClosed = null;
  const mouthSubRoles = new Map(); // id -> canonical stem

  if (mouthCandidates.length > 0) {
    // 1) Explicit teeth / tongue_out / pout / tongue
    for (const d of mouthCandidates) {
      const txt = getDrawableText(d);
      if (/teeth|歯|牙/i.test(txt)) {
        mouthSubRoles.set(d.id, 'mouth_teeth');
      } else if (/tongue_out|吐舌/i.test(txt)) {
        mouthSubRoles.set(d.id, 'mouth_tongue_out');
      } else if (/pout|嘟嘴/i.test(txt)) {
        mouthSubRoles.set(d.id, 'mouth_pout');
      } else if (/tongue|舌/i.test(txt)) {
        mouthSubRoles.set(d.id, 'mouth_tongue');
      }
    }

    // 2) Cavity: revealed by mouth_open OR masked by other mouth parts OR largest areaRatio under mouth_open
    const unassigned = () => mouthCandidates.filter((d) => !mouthSubRoles.has(d.id));
    let bestCavScore = -1;
    for (const d of unassigned()) {
      const mOpen = probe(d, 'mouth_open');
      const hasMouthChild = (maskedChildren.get(d.id) || []).some((c) => mouthSet.has(c.id));
      const hiddenOpen = d.defaultOpacity < 0.05 && (mOpen?.opacity ?? 0) >= 0.15;
      const expands = (mOpen?.areaRatio ?? 1) >= 1.5 || (mOpen?.heightRatio ?? 1) >= 1.4;
      let sc = 0;
      if (hasMouthChild) sc += 20;
      if (/cavity|inside|inner|open/i.test(d.id)) sc += 15;
      if (hiddenOpen && !/close/i.test(d.id)) sc += 12;
      if (expands) sc += 10 + Math.min(8, (mOpen?.areaRatio || 1) * 2);
      // Lowest renderOrder among expanding/hidden mouth meshes is typically cavity background
      if (sc > 0) sc += Math.max(0, 5 - mouthCandidates.indexOf(d));
      if (sc > bestCavScore) {
        bestCavScore = sc;
        mouthCavity = d;
      }
    }
    if (mouthCavity && bestCavScore > 0) {
      mouthSubRoles.set(mouthCavity.id, 'mouth_cavity');
    }

    // 3) Tongue: masked by mouthCavity OR second expanding/hidden mouth layer right above cavity
    for (const d of unassigned()) {
      const maskedByCavity = mouthCavity && (d.masks || []).includes(mouthCavity.id);
      const mOpen = probe(d, 'mouth_open');
      const hiddenOpen = d.defaultOpacity < 0.05 && (mOpen?.opacity ?? 0) >= 0.15;
      const expands = (mOpen?.areaRatio ?? 1) >= 1.5;
      if (maskedByCavity || (mouthCavity && (hiddenOpen || expands) && d.renderOrder > mouthCavity.renderOrder)) {
        if (!Array.from(mouthSubRoles.values()).includes('mouth_tongue')) {
          mouthSubRoles.set(d.id, 'mouth_tongue');
        }
      }
    }

    // 4) Closed lip line: default visible, stays thin / moves up on open / named close
    let bestClosedScore = -1;
    for (const d of unassigned()) {
      const mOpen = probe(d, 'mouth_open');
      let sc = 0;
      if (/close|lip_upper|upper_lip/i.test(d.id)) sc += 20;
      if (d.defaultOpacity >= 0.5) sc += 10;
      if (mOpen && mOpen.dy < -1.0) sc += 8; // upper lip moves up when opening
      if (d.bounds.w >= 8 && d.bounds.w >= d.bounds.h) sc += 4;
      if (sc > bestClosedScore) {
        bestClosedScore = sc;
        mouthClosed = d;
      }
    }
    if (mouthClosed && bestClosedScore > 0) {
      mouthSubRoles.set(mouthClosed.id, 'mouth_closed');
    }

    // Remaining mouth pieces (e.g. lower lip line / corner shadow) -> mouth_lip_lower
    for (const d of unassigned()) {
      mouthSubRoles.set(d.id, 'mouth_lip_lower');
    }
  }

  // 1D. Neck / body_inner detection
  let neckPart = null;
  let bestNeckScore = -1;
  for (const d of drawables) {
    if (d === faceBase || scleraIdSet.has(d.id) || mouthSet.has(d.id)) continue;
    const txt = getDrawableText(d);
    const [cx, cy] = getBoundsCenter(d.bounds);
    const belowFace = cy >= faceBotY - faceBounds.h * 0.2 && cy <= faceBotY + faceBounds.h * 0.9;
    const centered = Math.abs(cx - headCenterX) < faceBounds.w * 0.35;
    let sc = 0;
    if (/partneck|(?:\b|_)neck(?:$|\d|_)|首/i.test(txt) && !/neckwear|collar|ribbon|tie/i.test(txt)) {
      sc += 20;
    }
    if ((maskedChildren.get(d.id) || []).length > 0 && /neck/i.test(txt)) sc += 12;
    if (belowFace && centered) sc += 6;
    if (d.masks && d.masks.length > 0) sc -= 12; // neck shadow is masked BY neck, not the neck itself
    if (d.renderOrder < (faceBase?.renderOrder ?? 999)) sc += 3;
    if (sc > bestNeckScore && sc >= 14) {
      bestNeckScore = sc;
      neckPart = d;
    }
  }

  // 1E. Main back_hair canopy detection (largest back-hair drawable behind faceBase)
  let mainBackHair = null;
  let bestBackHairArea = 0;
  for (const d of drawables) {
    if (d === faceBase || d === neckPart) continue;
    const txt = getDrawableText(d);
    const isBack =
      /parthairback|後ろ髪|後髪|backhair|back_hair/i.test(txt) ||
      (probeDisp(d, 'hair_back') > 2.0 && d.renderOrder < (faceBase?.renderOrder ?? 999));
    if (!isBack) continue;
    if (/skinning|スキニング|sideup|サイドアップ|ribbon|リボン/i.test(txt)) continue;
    const area = getBoundsArea(d.bounds);
    if (area > bestBackHairArea) {
      bestBackHairArea = area;
      mainBackHair = d;
    }
  }

  // ---- PHASE 2: Classify Every Drawable into Canonical LangRig ID & Group ----

  const assigned = [];
  const usedIds = new Set();
  const cubismIdToLangRigId = new Map();

  function allocateId(baseId) {
    if (!usedIds.has(baseId)) {
      usedIds.add(baseId);
      return baseId;
    }
    let idx = 2;
    while (usedIds.has(`${baseId}_${idx}`)) idx++;
    const finalId = `${baseId}_${idx}`;
    usedIds.add(finalId);
    return finalId;
  }

  // Identify eyeball children per eye (largest = iris, rest = highlight_main / highlight_sub)
  const eyeballGroups = { L: [], R: [] };
  for (const d of drawables) {
    if (scleraIdSet.has(d.id)) continue;
    const maskedByL = scleraL && !d.invertedMask && (d.masks || []).includes(scleraL.id);
    const maskedByR = scleraR && !d.invertedMask && (d.masks || []).includes(scleraR.id);
    const eyeBallMove = probeDisp(d, 'eyeball_x') > 0.6 || probeDisp(d, 'eyeball_y') > 0.6;
    const namedEyeball = /parteyeball|目玉|pupil|瞳|highlight/i.test(getDrawableText(d));

    if (maskedByL) eyeballGroups.L.push(d);
    else if (maskedByR) eyeballGroups.R.push(d);
    else if (eyeBallMove || namedEyeball) {
      const side = resolveSide(d, headCenterX);
      eyeballGroups[side].push(d);
    }
  }

  const eyeballRoleMap = new Map(); // cubismId -> { stem, side, clipMaskCubismId }
  for (const side of ['L', 'R']) {
    const list = eyeballGroups[side];
    if (list.length === 0) continue;
    const sortedByArea = [...list].sort((a, b) => getBoundsArea(b.bounds) - getBoundsArea(a.bounds));
    const scleraRef = side === 'L' ? scleraL : scleraR;
    let hiMainAssigned = false;

    for (let idx = 0; idx < sortedByArea.length; idx++) {
      const d = sortedByArea[idx];
      const txt = getDrawableText(d);
      let stem;
      if (idx === 0 || /iris/i.test(txt)) {
        stem = `eye_${side}_iris`;
      } else if (/pupil|瞳孔/i.test(txt)) {
        stem = `eye_${side}_pupil`;
      } else if (!hiMainAssigned) {
        stem = `eye_${side}_highlight_main`;
        hiMainAssigned = true;
      } else {
        stem = `eye_${side}_highlight_sub`;
      }
      eyeballRoleMap.set(d.id, { stem, side, clipMaskCubismId: scleraRef?.id || null });
    }
  }

  // Classify every drawable
  for (const d of drawables) {
    const txt = getDrawableText(d);
    const phyTag = getPhysicsTagForDrawable(d, physicsLookup);
    const [cx, cy] = getBoundsCenter(d.bounds);
    const side = resolveSide(d, headCenterX);

    let stem = null;
    let group = 'body';
    let confidence = 0.6;
    let reason = 'geometry_fallback';
    let runtimeOpacity = clamp(d.defaultOpacity, 0, 1);
    let psdVisible = d.defaultOpacity >= 0.05;
    let forcedClipCubismId = null;

    // 1. Sclera
    if (d === scleraL) {
      stem = 'eye_L_sclera'; group = 'face'; confidence = 0.98; reason = 'eye_mask_probe';
    } else if (d === scleraR) {
      stem = 'eye_R_sclera'; group = 'face'; confidence = 0.98; reason = 'eye_mask_probe';
    }
    // 2. Eyeball (iris / pupil / highlights)
    else if (eyeballRoleMap.has(d.id)) {
      const info = eyeballRoleMap.get(d.id);
      stem = info.stem;
      group = 'face';
      confidence = 0.95;
      reason = 'eyeball_probe_and_clip';
      forcedClipCubismId = info.clipMaskCubismId;
    }
    // 3. Closed eye (hidden at rest, revealed by eyeL_close / eyeR_close)
    else if (
      d.defaultOpacity < 0.05 &&
      ((probe(d, 'eyeL_close')?.opacity ?? 0) >= 0.2 ||
        (probe(d, 'eyeR_close')?.opacity ?? 0) >= 0.2 ||
        (probe(d, 'eyeL_smile')?.opacity ?? 0) >= 0.2 ||
        (probe(d, 'eyeR_smile')?.opacity ?? 0) >= 0.2)
    ) {
      const eSide = (probe(d, 'eyeL_close')?.opacity ?? 0) >= (probe(d, 'eyeR_close')?.opacity ?? 0) ? 'L' : 'R';
      stem = `eye_${eSide}_closed`;
      group = 'face';
      confidence = 0.96;
      reason = 'blink_reveal_probe';
      runtimeOpacity = 1.0; // LangRig drives closed-eye opacity dynamically
      psdVisible = false;
    }
    // 4. Face base
    else if (d === faceBase) {
      stem = 'face_base'; group = 'face'; confidence = 0.97; reason = 'face_landmark';
    }
    // 5. Mouth family
    else if (mouthSubRoles.has(d.id)) {
      stem = mouthSubRoles.get(d.id);
      group = 'face';
      confidence = 0.94;
      reason = 'mouth_probe';
      if (stem === 'mouth_cavity' || stem === 'mouth_tongue' || stem === 'mouth_tongue_out') {
        runtimeOpacity = 1.0; // LangRig fades cavity/tongue via ParamMouthOpenY
        psdVisible = d.defaultOpacity >= 0.05 && d.capturePose === 'default';
      }
      if (stem === 'mouth_tongue' && mouthCavity && (d.masks || []).includes(mouthCavity.id)) {
        forcedClipCubismId = mouthCavity.id;
      }
    }
    // 6. Eyebrows
    else if (
      probeDisp(d, 'browL_y') > 0.8 ||
      probeDisp(d, 'browR_y') > 0.8 ||
      /partbrow|まゆ|眉|eyebrow|brow/i.test(txt)
    ) {
      const bSide =
        probeDisp(d, 'browL_y') > probeDisp(d, 'browR_y') + 0.5
          ? 'L'
          : probeDisp(d, 'browR_y') > probeDisp(d, 'browL_y') + 0.5
            ? 'R'
            : side;
      stem = `brow_${bSide}`;
      group = 'face';
      confidence = 0.96;
      reason = 'brow_probe_or_part';
    }
    // 7. Eyelashes & Eyelid Crease (strong blink response OR PartEye)
    else if (
      probeDisp(d, 'eyeL_close') > 1.5 ||
      probeDisp(d, 'eyeR_close') > 1.5 ||
      /parteye|(?:\b|_)eye(?:$|_|\d)|irides|lash|eyelid|まつ毛|二重/i.test(txt)
    ) {
      const eSide =
        probeDisp(d, 'eyeL_close') > probeDisp(d, 'eyeR_close') + 0.8
          ? 'L'
          : probeDisp(d, 'eyeR_close') > probeDisp(d, 'eyeL_close') + 0.8
            ? 'R'
            : side;
      const scleraRef = eSide === 'L' ? scleraL : scleraR;
      const closeProbe = probe(d, eSide === 'L' ? 'eyeL_close' : 'eyeR_close');
      const scleraTop = scleraRef ? scleraRef.bounds.y : eyeMidY - 12;
      const scleraH = scleraRef ? scleraRef.bounds.h : 24;
      const inLowerEye = scleraRef ? cy > scleraTop + scleraH * 0.65 : false;
      const inLowerHalf = scleraRef ? cy > scleraTop + scleraH * 0.50 : false;
      const aboveScleraTop = scleraRef
        ? d.bounds.y + d.bounds.h * 0.60 <= scleraTop + 4 && d.bounds.h <= scleraH * 0.55
        : false;

      if (/lower|下まつ/i.test(txt) || inLowerEye || (inLowerHalf && closeProbe && closeProbe.dy < -0.5)) {
        stem = `eye_${eSide}_lashes_lower`;
      } else if (/crease|二重|eyelid_line/i.test(txt) || aboveScleraTop) {
        stem = `eye_${eSide}_crease`;
      } else {
        stem = `eye_${eSide}_lashes_upper`;
      }
      group = 'face';
      confidence = 0.90;
      reason = 'eye_blink_probe';
    }
    // 8. Nose
    else if (
      /partnose|nose|鼻/i.test(txt) ||
      (d.bounds.w <= 16 &&
        d.bounds.h <= 18 &&
        Math.abs(cx - headCenterX) <= 14 &&
        cy > eyeMidY + 8 &&
        cy < faceBotY - 12 &&
        isHeadDominantMotion(d) &&
        !/cheek|頬/i.test(txt))
    ) {
      stem = 'nose';
      group = 'face';
      confidence = 0.95;
      reason = 'nose_part_or_landmark';
    }
    // 9. Cheek / Blush (distinguish ParamCheek-driven blush vs permanent cheek shading!)
    else if (
      (d.defaultOpacity < 0.05 && (probe(d, 'cheek')?.opacity ?? 0) >= 0.2) ||
      /blush|照れ|赤面/i.test(txt)
    ) {
      stem = Math.abs(cx - headCenterX) > faceBounds.w * 0.12 ? `blush_${side}` : 'blush';
      group = 'face';
      confidence = 0.94;
      reason = 'cheek_probe';
      runtimeOpacity = 1.0; // LangRig multiplies blush opacity by ParamCheek
      psdVisible = false;
    } else if (/partcheek|cheek|頬/i.test(txt)) {
      stem = `face_cheek_${side}`;
      group = 'face';
      confidence = 0.88;
      reason = 'static_cheek_shading';
    }
    // 10. Face extra / forehead bangs shadow (inside PartFace)
    else if (/partface|顔/i.test(d.parentPartId + ' ' + d.parentPartName)) {
      stem = 'face_extra';
      group = 'face';
      confidence = 0.85;
      reason = 'part_face_extra';
    }
    // 11. Human ears vs Animal/Cat ears
    else if (/cat_?ear|kemono|fox_?ear|wolf_?ear|animal_?ear|獣耳|猫耳|狐耳/i.test(txt)) {
      stem = `cat_ear_${side}`;
      group = 'head';
      confidence = 0.93;
      reason = 'animal_ear_name';
    } else if (/partear|(?:\b|_)ear(?:$|_|\d)|耳/i.test(txt)) {
      const aboveHead = cy < eyeMidY - faceBounds.h * 0.35;
      stem = aboveHead ? `cat_ear_${side}` : `ear_${side}`;
      group = 'head';
      confidence = 0.92;
      reason = 'part_ear';
    }
    // 12. Head accessories (headdress, glasses, cat ears in PartHeadAccessories)
    else if (/glasses|眼鏡|眼镜/i.test(txt)) {
      stem = 'glasses';
      group = 'accessory';
      confidence = 0.94;
      reason = 'glasses_name';
    } else if (/partheadaccessories|headdress|maid|カチューシャ|hairpin|hair_bow/i.test(txt)) {
      // Check if laterally perched above head top like cat ears (e.g. QiTide's PartHeadAccessories)
      const isUpperLateral =
        cy < faceTopY + faceBounds.h * 0.25 &&
        Math.abs(cx - headCenterX) > faceBounds.w * 0.32 &&
        d.bounds.w < faceBounds.w * 0.85;
      if (isUpperLateral) {
        stem = `cat_ear_${side}`;
        group = 'head';
        confidence = 0.78;
        reason = 'head_accessory_lateral_ear';
      } else {
        stem = 'maid_headdress';
        group = 'accessory';
        confidence = 0.86;
        reason = 'head_accessory';
      }
    }
    // 13. Hair family (Ahoge, Twintail/Sideup, Back Hair, Side Hair, Bangs)
    else if (
      /ahoge|アホ毛|呆毛/i.test(txt) ||
      (/hair|髪|发/i.test(txt) &&
        d.bounds.y + d.bounds.h < faceTopY + faceBounds.h * 0.22 &&
        d.bounds.w < faceBounds.w * 0.35 &&
        d.renderOrder > (faceBase?.renderOrder ?? 0))
    ) {
      stem = 'ahoge';
      group = 'hair';
      confidence = 0.88;
      reason = 'ahoge_name_or_crown_tip';
    } else if (/twintail|sideup|サイドアップ|ツインテール|双马尾|ponytail|ポニーテール/i.test(txt)) {
      stem = `twintail_${side}`;
      group = 'hair';
      confidence = 0.94;
      reason = 'twintail_sideup_part';
    } else if (d === mainBackHair) {
      stem = 'back_hair';
      group = 'hair';
      confidence = 0.96;
      reason = 'back_hair_canopy';
    } else if (
      /parthairback|後ろ髪|後髪|backhair|back_hair/i.test(txt) ||
      (probeDisp(d, 'hair_back') > 2.0 && d.renderOrder < (faceBase?.renderOrder ?? 999))
    ) {
      stem = Math.abs(cx - headCenterX) > faceBounds.w * 0.18 ? `hair_back_${side}` : 'hair_back_strand';
      group = 'hair';
      confidence = 0.92;
      reason = 'back_hair_part_or_probe';
    } else if (
      /parthairside|横髪|サイド|hair_?side|sidehair/i.test(txt) ||
      ((/parthairfront|前髪|fronthair|bangs/i.test(txt) || probeDisp(d, 'hair_front') > 1.5) &&
        (/skinning|スキニング/i.test(txt) ||
          (Math.abs(cx - headCenterX) > faceBounds.w * 0.22 && d.bounds.y + d.bounds.h > eyeMidY + faceBounds.h * 0.25)))
    ) {
      stem = `hair_side_${side}`;
      group = 'hair';
      confidence = 0.88;
      reason = 'hair_side_geometry_or_part';
    } else if (/parthairfront|前髪|fronthair|bangs|hair/i.test(txt) || probeDisp(d, 'hair_front') > 1.5) {
      stem = 'hair_bangs';
      group = 'hair';
      confidence = 0.90;
      reason = 'hair_front_part_or_probe';
    }
    // 14. Tail
    else if (/(?:\b|_)tail|尻尾|尾巴|しっぽ/i.test(txt)) {
      stem = 'tail';
      group = 'body';
      confidence = 0.95;
      reason = 'tail_name';
    }
    // 15. Neck & Neck Shadow
    else if (d === neckPart) {
      stem = 'body_inner';
      group = 'body';
      confidence = 0.95;
      reason = 'neck_part';
    } else if (neckPart && !d.invertedMask && (d.masks || []).includes(neckPart.id)) {
      stem = 'neck_shadow';
      group = 'body';
      confidence = 0.94;
      reason = 'masked_by_neck';
      forcedClipCubismId = neckPart.id;
    }
    // 16. Arms / Hands / Sleeves
    else if (/partarm|arm|hand|sleeve|腕|手|袖/i.test(txt)) {
      stem = `arm_${side}`;
      group = 'body';
      confidence = 0.93;
      reason = 'arm_part';
    }
    // 17. Skirt / Ribbon / Cloth (via physics3 output param name OR ID!)
    else if (/skirt|スカート|裙|bottomwear/i.test(txt + ' ' + phyTag)) {
      stem = usedIds.has('skirt_pleated') ? 'skirt_layer' : 'skirt_pleated';
      group = 'body';
      confidence = 0.91;
      reason = 'skirt_physics_or_name';
    } else if (/ribbon|リボン|bow|tie|蝶结|领结|飘带/i.test(txt + ' ' + phyTag)) {
      stem = 'ribbon_chest';
      group = 'accessory';
      confidence = 0.90;
      reason = 'ribbon_physics_or_name';
    } else if (/apron|エプロン|围裙/i.test(txt)) {
      stem = 'apron_main';
      group = 'body';
      confidence = 0.90;
      reason = 'apron_name';
    } else if (/collar|neckwear|襟|领/i.test(txt)) {
      stem = 'collar_main';
      group = 'body';
      confidence = 0.88;
      reason = 'collar_name';
    }
    // 18. Lower Body / Legs / Shoes (below ~52% canvas height with low bodyZ motion)
    else if (
      /leg|foot|shoe|boot|sock|thigh|脚|足|靴|腿/i.test(txt) ||
      (cy > faceBotY + (canvasH - faceBotY) * 0.45 &&
        probeDisp(d, 'bodyZ_pos') < 6.0 &&
        probeDisp(d, 'angleZ_pos') < 2.0)
    ) {
      stem = `leg_${side}`;
      group = 'body';
      confidence = 0.84;
      reason = 'lower_body_geometry';
    }
    // 19. Torso / Chest / Generic Body vs Generic Head fallback
    else if (isHeadDominantMotion(d) && cy < faceBotY + faceBounds.h * 0.35) {
      stem = d.renderOrder < (faceBase?.renderOrder ?? 999) ? `hair_back_${side}` : 'face_extra';
      group = d.renderOrder < (faceBase?.renderOrder ?? 999) ? 'hair' : 'head';
      confidence = 0.65;
      reason = 'head_motion_fallback';
    } else if (/topwear|torso|jacket|shirt|dress|chest|bodice/i.test(txt)) {
      stem = usedIds.has('jacket_torso') ? 'bodice_overlay' : 'jacket_torso';
      group = 'body';
      confidence = 0.86;
      reason = 'torso_name';
    } else {
      // Main torso piece in PartBody
      const isLargeTorso =
        !usedIds.has('jacket_torso') &&
        d.bounds.w >= faceBounds.w * 0.7 &&
        d.bounds.h >= faceBounds.h * 0.8 &&
        cy >= faceBotY &&
        cy <= faceBotY + (canvasH - faceBotY) * 0.55;
      stem = isLargeTorso ? 'jacket_torso' : 'body_part';
      group = 'body';
      confidence = isLargeTorso ? 0.82 : 0.65;
      reason = isLargeTorso ? 'body_torso_geometry' : 'body_fallback';
    }

    const langRigId = allocateId(stem);
    cubismIdToLangRigId.set(d.id, langRigId);

    assigned.push({
      drawable: d,
      id: langRigId,
      stem,
      group,
      side,
      confidence,
      reason,
      runtimeOpacity,
      psdVisible,
      forcedClipCubismId,
    });
  }

  // ---- PHASE 3: Resolve Anchors, Pivots, Mesh Grids, Clipping & Render Config ----

  const eyeLCenter = scleraL
    ? getBoundsCenter(scleraL.bounds)
    : [headCenterX + faceBounds.w * 0.22, faceBounds.y + faceBounds.h * 0.52];
  const eyeRCenter = scleraR
    ? getBoundsCenter(scleraR.bounds)
    : [headCenterX - faceBounds.w * 0.22, faceBounds.y + faceBounds.h * 0.52];

  const mouthRef = mouthClosed || mouthCavity || mouthCandidates[0] || null;
  const mouthCenter = mouthRef
    ? getBoundsCenter(mouthRef.bounds)
    : [headCenterX, faceBounds.y + faceBounds.h * 0.80];

  // Head & Neck pivots: fuse empirical AngleZ rotation center with anatomical chin/neck bounds
  let headPivotX = headCenterX;
  let headPivotY = faceBotY + faceBounds.h * 0.04;
  if (Array.isArray(extractData.estimatedHeadPivot) && extractData.estimatedHeadPivot.length === 2) {
    const [ex, ey] = extractData.estimatedHeadPivot;
    if (Number.isFinite(ex) && Math.abs(ex - headCenterX) < faceBounds.w * 0.35) {
      headPivotX = headCenterX * 0.7 + ex * 0.3;
    }
    if (Number.isFinite(ey) && ey >= faceBotY - faceBounds.h * 0.25 && ey <= faceBotY + faceBounds.h * 0.55) {
      headPivotY = ey;
    }
  }
  const neckPivotX = headPivotX;
  const neckPivotY = neckPart
    ? neckPart.bounds.y + neckPart.bounds.h * 0.75
    : headPivotY + Math.max(12, faceBounds.h * 0.12);

  const collarTop = neckPart
    ? clamp((neckPart.bounds.y + neckPart.bounds.h * 0.85) / canvasH, 0.16, 0.55)
    : clamp((neckPivotY + 8) / canvasH, 0.16, 0.55);

  // Measure empirical eye gaze pixel travel from probed iris drawables
  const irisItems = assigned.filter((a) => a.stem === 'eye_L_iris' || a.stem === 'eye_R_iris');
  let gazeX = 4.8;
  let gazeY = 2.6;
  if (irisItems.length > 0) {
    const xs = irisItems.map((a) => Math.abs(probe(a.drawable, 'eyeball_x')?.dx || 0)).filter((v) => v > 0.5);
    const ys = irisItems.map((a) => Math.abs(probe(a.drawable, 'eyeball_y')?.dy || 0)).filter((v) => v > 0.5);
    if (xs.length > 0) gazeX = clamp(xs.reduce((s, v) => s + v, 0) / xs.length, 2.0, 14.0);
    if (ys.length > 0) gazeY = clamp(ys.reduce((s, v) => s + v, 0) / ys.length, 1.5, 10.0);
  }

  // Optional bust anchor if model responds to ParamBustY / ParamBustX
  let bustAnchor = undefined;
  const bustMovers = drawables.filter((d) => probeDisp(d, 'bust_y') > 0.8 || probeDisp(d, 'bust_x') > 0.8);
  if (bustMovers.length > 0) {
    const bustY = bustMovers.reduce((s, d) => s + getBoundsCenter(d.bounds)[1], 0) / bustMovers.length;
    const bustSpread = clamp(faceBounds.w * 0.2, 20, 48);
    bustAnchor = {
      left: [round2(headCenterX + bustSpread), round2(bustY)],
      right: [round2(headCenterX - bustSpread), round2(bustY)],
      radius: [round2(bustSpread * 1.15), round2(bustSpread * 1.1)],
      amount: 0.75,
    };
  }

  function computePivot(item) {
    const b = item.drawable.bounds;
    const s = item.stem;
    if (/^(hair_bangs|hair_side|back_hair|hair_back|twintail|skirt|apron|ribbon|waist_ribbon)/.test(s)) {
      return [round2(b.x + b.w * 0.5), round2(b.y + b.h * 0.08)];
    }
    if (s.startsWith('ahoge')) {
      return [round2(b.x + b.w * 0.5), round2(b.y + b.h * 0.92)];
    }
    if (s.startsWith('cat_ear_')) {
      const fx = item.side === 'L' ? 0.25 : 0.75;
      return [round2(b.x + b.w * fx), round2(b.y + b.h * 0.85)];
    }
    if (s.startsWith('arm_')) {
      const fx = item.side === 'L' ? 0.2 : 0.8;
      return [round2(b.x + b.w * fx), round2(b.y + b.h * 0.12)];
    }
    if (s.startsWith('tail')) {
      const fx = getBoundsCenter(b)[0] >= headCenterX ? 0.12 : 0.88;
      return [round2(b.x + b.w * fx), round2(b.y + b.h * 0.25)];
    }
    return [round2(b.x + b.w * 0.5), round2(b.y + b.h * 0.5)];
  }

  function computeMeshGrid(item) {
    const b = item.drawable.bounds;
    const s = item.stem;
    if (s === 'face_base') return [12, 12];
    if (s === 'back_hair') return [10, 12];
    if (/^(hair_back|hair_side|twintail|hair_bangs)/.test(s)) {
      return [b.w < 36 ? 6 : 8, b.h < 48 ? 6 : 12];
    }
    if (s === 'mouth_closed') return [16, 4];
    if (s.startsWith('mouth_')) return [10, 8];
    if (s.startsWith('brow_')) return [8, 2];
    if (s.includes('sclera') || s.includes('lashes_upper')) return [8, 6];
    if (s === 'body_inner' || s === 'jacket_torso' || s.startsWith('skirt_')) return [10, 10];
    if (Math.max(b.w, b.h) < 24) return [4, 4];
    return [6, 6];
  }

  const validBlendSet = new Set(VALID_BLEND_MODES);
  const warnings = [];
  const reportParts = [];
  const manifestParts = [];

  for (let idx = 0; idx < assigned.length; idx++) {
    const item = assigned[idx];
    const d = item.drawable;
    const [meshCols, meshRows] = computeMeshGrid(item);
    const pivot = computePivot(item);

    // Clipping mask resolution (NEVER map inverted Cubism masks to non-inverted LangRig clipBy!)
    let clipBy = undefined;
    let clipNote = null;
    if (item.forcedClipCubismId && cubismIdToLangRigId.has(item.forcedClipCubismId)) {
      clipBy = cubismIdToLangRigId.get(item.forcedClipCubismId);
    } else if (d.masks && d.masks.length > 0) {
      if (d.invertedMask) {
        clipNote = `ignored_inverted_mask(${d.masks.join(',')})`;
        warnings.push(`${item.id} (${d.id}): inverted Cubism mask [${d.masks.join(', ')}] is not clipped in LangRig v1.`);
      } else {
        const mappedMasks = d.masks
          .map((mId) => cubismIdToLangRigId.get(mId))
          .filter((id) => id && id !== item.id);
        if (mappedMasks.length > 0) {
          clipBy = mappedMasks[0];
          if (mappedMasks.length > 1) {
            clipNote = `multi_mask_primary_used(${mappedMasks.join(',')})`;
            warnings.push(`${item.id} (${d.id}): multiple masks [${mappedMasks.join(', ')}]; mapped primary clipBy="${clipBy}".`);
          }
        }
      }
    }

    const blendMode =
      d.blendMode && d.blendMode !== 'normal' && validBlendSet.has(d.blendMode)
        ? d.blendMode
        : undefined;

    const displayName = d.parentPartName
      ? `${d.parentPartName} · ${d.id}`
      : d.parentPartId
        ? `${d.parentPartId} · ${d.id}`
        : d.id;

    const partObj = {
      id: item.id,
      name: displayName,
      nameZh: displayName,
      group: item.group,
      layer: item.id,
      zIndex: idx,
      pivot,
      bounds: {
        x: Math.round(d.bounds.x),
        y: Math.round(d.bounds.y),
        w: Math.max(1, Math.round(d.bounds.w)),
        h: Math.max(1, Math.round(d.bounds.h)),
      },
      meshCols,
      meshRows,
      visible: true,
      opacity: round2(item.runtimeOpacity),
      ...(blendMode ? { blendMode } : {}),
      ...(clipBy ? { clipBy } : {}),
    };

    manifestParts.push(partObj);
    reportParts.push({
      langRigId: item.id,
      cubismId: d.id,
      parentPartId: d.parentPartId || '',
      parentPartName: d.parentPartName || '',
      group: item.group,
      zIndex: idx,
      confidence: round2(item.confidence),
      reason: item.reason,
      capturePose: d.capturePose || 'default',
      blendMode: blendMode || 'normal',
      clipBy: clipBy || null,
      clipNote,
      mergedFrom: d._mergedFrom || null,
      bounds: partObj.bounds,
    });
  }

  return {
    parts: manifestParts,
    assigned,
    anchors: {
      headPivot: [round2(headPivotX), round2(headPivotY)],
      neckPivot: [round2(neckPivotX), round2(neckPivotY)],
      eyeLCenter: [round2(eyeLCenter[0]), round2(eyeLCenter[1])],
      eyeRCenter: [round2(eyeRCenter[0]), round2(eyeRCenter[1])],
      mouthCenter: [round2(mouthCenter[0]), round2(mouthCenter[1])],
      ...(bustAnchor ? { bust: bustAnchor } : {}),
      faceTurn: { chinHeight: 1.0 },
    },
    render: {
      bangsShadow: { alpha: 0.12, offsetY: 6 },
      collarTop: round2(collarTop),
      lashBend: true,
      mouthBend: true,
      eyeGaze: {
        irisX: round2(gazeX),
        irisUpY: round2(gazeY * 0.85),
        irisDownY: round2(gazeY * 1.1),
        pupilX: round2(gazeX),
        pupilUpY: round2(gazeY * 0.85),
        pupilDownY: round2(gazeY * 1.1),
        highlightMainX: round2(gazeX * 1.05),
        highlightMainY: round2(gazeY),
        highlightSubX: round2(gazeX * 0.92),
        highlightSubY: round2(gazeY * 0.9),
      },
    },
    reportParts,
    warnings,
  };
}

// ---------------------------------------------------------------------------
// Convert Cubism .exp3.json Expressions into LangRig Expressions
// ---------------------------------------------------------------------------

function buildMoc3Parameters(extractData) {
  const stdById = new Map(STANDARD_LANGRIG_PARAMS.map((p) => [p.id, p]));
  const rawParams = Array.isArray(extractData.parameters) ? extractData.parameters : [];
  if (rawParams.length === 0) return cloneJson(STANDARD_LANGRIG_PARAMS);

  const out = [];
  const seen = new Set();
  for (const rp of rawParams) {
    if (!rp || typeof rp.id !== 'string' || !rp.id || seen.has(rp.id)) continue;
    seen.add(rp.id);
    const std = stdById.get(rp.id);
    const min = Number.isFinite(rp.min) ? round2(rp.min) : (std?.min ?? -1);
    const max = Number.isFinite(rp.max) ? round2(rp.max) : (std?.max ?? 1);
    const def = Number.isFinite(rp.defaultValue) ? round2(rp.defaultValue) : (std?.defaultValue ?? 0);
    const span = Math.abs(max - min);
    const step = std?.step ?? (span >= 20 ? 0.5 : span >= 5 ? 0.1 : 0.01);
    const lower = rp.id.toLowerCase();
    let group = std?.group || 'custom';
    if (!std) {
      if (/angle|head/i.test(lower)) group = 'head';
      else if (/eye/i.test(lower)) group = 'eyes';
      else if (/brow/i.test(lower)) group = 'brows';
      else if (/mouth|lip|tongue/i.test(lower)) group = 'mouth';
      else if (/cheek|blush|face/i.test(lower)) group = 'face';
      else if (/body|breath|arm|leg|bust/i.test(lower)) group = 'body';
      else if (/hair|ear|tail|skirt|ribbon|sway|phys/i.test(lower)) group = 'physics';
    }
    out.push({
      id: rp.id,
      label: rp.displayName || std?.label || rp.id,
      labelZh: std?.labelZh || rp.displayName || rp.id,
      group,
      min,
      max,
      defaultValue: def,
      step,
      ...(std?.unit ? { unit: std.unit } : {}),
    });
  }
  return out.length > 0 ? out : cloneJson(STANDARD_LANGRIG_PARAMS);
}

function stripFileSuffix(name, suffix) {
  return name.toLowerCase().endsWith(suffix.toLowerCase())
    ? name.slice(0, -suffix.length)
    : name;
}

function scanFilesRecursive(rootDir, suffixLower, maxDepth = 3) {
  const results = [];
  const walk = (dir, depth) => {
    if (depth > maxDepth) return;
    let entries;
    try {
      entries = fs.readdirSync(dir, { withFileTypes: true });
    } catch {
      return;
    }
    for (const ent of entries) {
      const full = path.join(dir, ent.name);
      if (ent.isDirectory()) {
        walk(full, depth + 1);
      } else if (ent.isFile() && ent.name.toLowerCase().endsWith(suffixLower)) {
        results.push(full);
      }
    }
  };
  walk(rootDir, 0);
  results.sort((a, b) => a.localeCompare(b));
  return results;
}

function readJsonSafe(filePath) {
  try {
    let raw = fs.readFileSync(filePath, 'utf8');
    if (raw.charCodeAt(0) === 0xfeff) raw = raw.slice(1);
    return JSON.parse(raw);
  } catch {
    return null;
  }
}

function parseVtubeMetadata(srcDir, stem) {
  const info = {
    idleAnimation: '',
    physicsFps: 0,
    physicsStrengthScale: 1,
    positionMovement: null,
    paramBindings: [],
    exprNamesByFile: new Map(), // lowercase basename -> friendly hotkey name
    motionNamesByFile: new Map(),
    fadeByFile: new Map(),
  };
  let vtubePath = path.join(srcDir, `${stem}.vtube.json`);
  if (!fs.existsSync(vtubePath)) {
    try {
      const cand = fs.readdirSync(srcDir).find((f) => f.toLowerCase().endsWith('.vtube.json'));
      if (cand) vtubePath = path.join(srcDir, cand);
    } catch {
      return info;
    }
  }
  const doc = fs.existsSync(vtubePath) ? readJsonSafe(vtubePath) : null;
  if (!doc || typeof doc !== 'object') return info;

  if (typeof doc.FileReferences?.IdleAnimation === 'string' && doc.FileReferences.IdleAnimation) {
    info.idleAnimation = path.basename(doc.FileReferences.IdleAnimation).toLowerCase();
  }
  if (doc.PhysicsSettings && typeof doc.PhysicsSettings === 'object') {
    const ps = doc.PhysicsSettings;
    // VTS Live2DPhysicsFPS enum: 1=15, 2=24, 3=30, 4=60, 5=120
    const fpsMap = { 1: 15, 2: 24, 3: 30, 4: 60, 5: 120 };
    if (typeof ps.Live2DPhysicsFPS === 'number' && fpsMap[ps.Live2DPhysicsFPS]) {
      info.physicsFps = fpsMap[ps.Live2DPhysicsFPS];
    }
    if (typeof ps.PhysicsStrength === 'number' && Number.isFinite(ps.PhysicsStrength)) {
      info.physicsStrengthScale = round2(clamp(ps.PhysicsStrength / 50, 0, 2));
    }
  }
  if (doc.ModelPositionMovement && typeof doc.ModelPositionMovement === 'object') {
    const pm = doc.ModelPositionMovement;
    info.positionMovement = {
      use: Boolean(pm.Use),
      x: typeof pm.X === 'number' && Number.isFinite(pm.X) ? round2(pm.X) : 0,
      y: typeof pm.Y === 'number' && Number.isFinite(pm.Y) ? round2(pm.Y) : 0,
      z: typeof pm.Z === 'number' && Number.isFinite(pm.Z) ? round2(pm.Z) : 0,
    };
  }
  if (Array.isArray(doc.ParameterSettings)) {
    for (const ps of doc.ParameterSettings) {
      if (!ps || typeof ps !== 'object') continue;
      const input = typeof ps.Input === 'string' ? ps.Input.trim() : '';
      const outputLive2D = typeof ps.OutputLive2D === 'string' ? ps.OutputLive2D.trim() : '';
      const useBreathing = Boolean(ps.UseBreathing);
      const useBlinking = Boolean(ps.UseBlinking);
      if (!outputLive2D || (!input && !useBreathing && !useBlinking)) continue;
      const inputMin = typeof ps.InputRangeLower === 'number' && Number.isFinite(ps.InputRangeLower) ? round2(ps.InputRangeLower) : -1;
      const inputMax = typeof ps.InputRangeUpper === 'number' && Number.isFinite(ps.InputRangeUpper) ? round2(ps.InputRangeUpper) : 1;
      const outputMin = typeof ps.OutputRangeLower === 'number' && Number.isFinite(ps.OutputRangeLower) ? round2(ps.OutputRangeLower) : -1;
      const outputMax = typeof ps.OutputRangeUpper === 'number' && Number.isFinite(ps.OutputRangeUpper) ? round2(ps.OutputRangeUpper) : 1;
      info.paramBindings.push({
        input,
        outputLive2D,
        inputMin,
        inputMax,
        outputMin,
        outputMax,
        clampInput: Boolean(ps.ClampInput),
        clampOutput: Boolean(ps.ClampOutput),
        ...(useBreathing ? { useBreathing: true } : {}),
        ...(useBlinking ? { useBlinking: true } : {}),
      });
    }
  }
  if (Array.isArray(doc.Hotkeys)) {
    for (const hk of doc.Hotkeys) {
      if (!hk || typeof hk !== 'object') continue;
      const file = typeof hk.File === 'string' ? path.basename(hk.File).toLowerCase() : '';
      const hkName = typeof hk.Name === 'string' ? hk.Name.trim() : '';
      if (!file) continue;
      if (file.endsWith('.exp3.json') && hkName) {
        info.exprNamesByFile.set(file, hkName);
      } else if (file.endsWith('.motion3.json') && hkName) {
        info.motionNamesByFile.set(file, hkName);
      }
      if (typeof hk.FadeSecondsAmount === 'number' && Number.isFinite(hk.FadeSecondsAmount) && hk.FadeSecondsAmount >= 0) {
        info.fadeByFile.set(file, hk.FadeSecondsAmount);
      }
    }
  }
  return info;
}

const EXPR_ACCENT_PALETTE = [
  '#18B8A8',
  '#3B82F6',
  '#EC4899',
  '#F59E0B',
  '#8B5CF6',
  '#10B981',
  '#EF4444',
  '#06B6D4',
];

function buildExpressions(extractData, vtubeMeta = null) {
  // Always keep a clean neutral 'default' reset entry (with empty params = model's native defaults!)
  // and populate ONLY the model's REAL imported .exp3.json expressions — never hardcoded QiTide presets!
  const expressions = [
    {
      id: 'default',
      name: 'Default',
      nameZh: '默认',
      accent: '#2E66E5',
      description: 'Model resting neutral state',
      params: {},
    },
  ];
  const existingIds = new Set(['default']);
  let accentIdx = 0;

  for (const exp of extractData.expressions || []) {
    const params = {};
    for (const p of exp.parameters || []) {
      if (!p || typeof p.Id !== 'string' || !p.Id) continue;
      if (typeof p.Value !== 'number' || !Number.isFinite(p.Value)) continue;
      const blend = p.Blend || 'Add';
      if (blend === 'Overwrite') {
        params[p.Id] = round2(p.Value);
      } else if (blend === 'Add' || blend === 'Multiply') {
        params[p.Id] = { value: round2(p.Value), blend };
      }
    }
    if (Object.keys(params).length === 0) continue;

    const baseFile = exp.file ? path.basename(exp.file).toLowerCase() : '';
    const vtsFriendly = baseFile && vtubeMeta?.exprNamesByFile?.get(baseFile);
    const rawName = vtsFriendly || stripFileSuffix(exp.name || (exp.file ? path.basename(exp.file) : 'expr'), '.exp3.json');
    const cleanName = stripFileSuffix(rawName, '.exp3') || 'Expression';

    let id = sanitizeId(stripFileSuffix(exp.name || baseFile || 'expr', '.exp3.json'));
    if (existingIds.has(id)) id = `expr_${id}`;
    let uniq = id;
    let n = 2;
    while (existingIds.has(uniq)) uniq = `${id}_${n++}`;
    existingIds.add(uniq);

    expressions.push({
      id: uniq,
      name: cleanName,
      nameZh: cleanName,
      accent: EXPR_ACCENT_PALETTE[accentIdx++ % EXPR_ACCENT_PALETTE.length],
      description: `Imported from ${exp.file || 'Cubism exp3.json'}`,
      params,
    });
  }
  return expressions;
}

// ---------------------------------------------------------------------------
// Assemble Complete LangRig v1 Manifest + PSD Layer Payload
// ---------------------------------------------------------------------------

export function buildLangRigFromExtract(extractData, options = {}) {
  const loadRgbaFn = options.loadRgbaFn || null;
  const modelId = sanitizeId(options.id || extractData.modelName || 'imported_model');
  const displayName = options.name || extractData.modelName || modelId;
  const psdFileName = `${modelId}.psd`;

  const extractedOnly = (extractData.drawables || []).filter((d) => d.extracted && d.bounds);
  if (extractedOnly.length === 0) {
    throw new Error('No extracted drawables found in moc3_extractor output.');
  }

  const { drawables: afterSkin, mergedBuffers, mergeNotes } = mergeSkinningDrawables(
    extractedOnly,
    loadRgbaFn
  );
  const { drawables: cleanDrawables, skipped: skippedDuplicates } = filterOverBangsDuplicates(afterSkin);
  const classified = classifyExtractedDrawables(extractData, cleanDrawables);

  // Check if model has teeth layers so mouth.noTeeth matches reality.
  // Keep procedural fallback kinematics conservative (no QiTide-specific skull3D/chinLock distortion).
  const hasTeeth = classified.parts.some((p) => p.id.startsWith('mouth_teeth'));
  const kinematics = cloneJson(DEFAULT_KINEMATICS);
  kinematics.mouth.noTeeth = !hasTeeth;
  kinematics.mouth.mode = 'classic';
  kinematics.head.skull3D = false;
  kinematics.head.chinLockStrength = 0;
  kinematics.head.noseProfileShadow = false;
  kinematics.head.faceTurnPlaneShade = false;

  const langRig = {
    format: 'langcore-rig',
    version: '1.0.0',
    meta: {
      id: modelId,
      name: displayName,
      rigVersion: '1.0.0-moc3-import',
      accent: '#18B8A8',
      order: 10,
      moc3Origin: {
        source: path.basename(extractData.inputPath || ''),
        mocVersion: extractData.mocVersion ?? null,
        cubismCoreVersion: extractData.cubismCoreVersion ?? null,
        importedAt: new Date().toISOString(),
      },
    },
    sourcePsd: psdFileName,
    canvas: {
      width: extractData.outputCanvas.width,
      height: extractData.outputCanvas.height,
    },
    anchors: classified.anchors,
    render: classified.render,
    kinematics,
    physics: cloneJson(DEFAULT_PHYSICS_SPEC),
    parameters: buildMoc3Parameters(extractData),
    expressions: buildExpressions(extractData, options.vtubeMeta || null),
    parts: classified.parts,
  };

  // Build bottom-to-top PSD layer array with Cubism Part folder hierarchy + native Photoshop Layer User Masks
  const allDrawableById = new Map(extractedOnly.map((d) => [d.id, d]));
  const rgbaCache = new Map();
  const getDrawableRgba = (d) => {
    if (!d) return null;
    if (mergedBuffers.has(d.id)) return mergedBuffers.get(d.id);
    if (rgbaCache.has(d.id)) return rgbaCache.get(d.id);
    const buf = typeof loadRgbaFn === 'function' ? loadRgbaFn(d) : null;
    rgbaCache.set(d.id, buf);
    return buf;
  };

  // Detect redundant root folder shared by almost all drawables (e.g. "Core" / "PartCore")
  const topRootCounts = new Map();
  for (const item of classified.assigned) {
    const d = item.drawable;
    const rawAnc =
      Array.isArray(d.ancestorPartNames) && d.ancestorPartNames.length > 0
        ? d.ancestorPartNames
        : Array.isArray(d.ancestorPartIds)
          ? d.ancestorPartIds
          : [];
    const outer = rawAnc.length > 0 ? String(rawAnc[rawAnc.length - 1] || '').trim() : '';
    if (outer) topRootCounts.set(outer, (topRootCounts.get(outer) || 0) + 1);
  }
  const redundantRoots = new Set();
  for (const [name, cnt] of topRootCounts.entries()) {
    if (cnt >= classified.assigned.length * 0.85 && /^(part_?)?core|root|model/i.test(name)) {
      redundantRoots.add(name);
    }
  }

  const groupFallbackFolder = {
    hair: 'Hair',
    head: 'Head',
    face: 'Face',
    accessory: 'Accessory',
    body: 'Body',
  };

  let userMaskCount = 0;
  const folderSet = new Set();

  const psdLayers = classified.assigned.map((item, idx) => {
    const d = item.drawable;
    const part = classified.parts[idx];
    let rgba = getDrawableRgba(d);
    if (!rgba) {
      rgba = new Uint8Array(part.bounds.w * part.bounds.h * 4);
    }

    // Derive artist-friendly Photoshop folder hierarchy from Cubism Part ancestor chain (outer -> inner)
    const ancNames = Array.isArray(d.ancestorPartNames) ? d.ancestorPartNames : [];
    const ancIds = Array.isArray(d.ancestorPartIds) ? d.ancestorPartIds : [];
    const chainLen = Math.max(ancNames.length, ancIds.length);
    const folderPath = [];
    for (let k = chainLen - 1; k >= 0; k--) {
      const label = String((ancNames[k] || ancIds[k] || '')).trim();
      if (!label || redundantRoots.has(label)) continue;
      if (folderPath[folderPath.length - 1] !== label) folderPath.push(label);
    }
    if (folderPath.length === 0) {
      folderPath.push(groupFallbackFolder[part.group] || 'Body');
    }
    folderSet.add(folderPath.join('/'));

    // Build Photoshop Native Layer User Mask (channel -2) for inverted masks or multi-mask layers
    let userMask = undefined;
    if (Array.isArray(d.masks) && d.masks.length > 0 && (d.invertedMask || d.masks.length >= 2)) {
      const mw = part.bounds.w;
      const mh = part.bounds.h;
      const mLeft = part.bounds.x;
      const mTop = part.bounds.y;
      const maskPlane = new Uint8Array(mw * mh);
      let anyMaskPixel = false;

      for (const maskCubismId of d.masks) {
        const md = allDrawableById.get(maskCubismId);
        if (!md || !md.bounds) continue;
        const mRgba = getDrawableRgba(md);
        if (!mRgba || mRgba.length < md.bounds.w * md.bounds.h * 4) continue;
        const x0 = Math.max(mLeft, md.bounds.x);
        const y0 = Math.max(mTop, md.bounds.y);
        const x1 = Math.min(mLeft + mw, md.bounds.x + md.bounds.w);
        const y1 = Math.min(mTop + mh, md.bounds.y + md.bounds.h);
        for (let cy = y0; cy < y1; cy++) {
          const sRow = (cy - md.bounds.y) * md.bounds.w;
          const dRow = (cy - mTop) * mw;
          for (let cx = x0; cx < x1; cx++) {
            const a = mRgba[(sRow + (cx - md.bounds.x)) * 4 + 3];
            if (a > maskPlane[dRow + (cx - mLeft)]) {
              maskPlane[dRow + (cx - mLeft)] = a;
              if (a > 0) anyMaskPixel = true;
            }
          }
        }
      }

      if (anyMaskPixel) {
        userMask = {
          left: mLeft,
          top: mTop,
          width: mw,
          height: mh,
          defaultColor: d.invertedMask ? 255 : 0,
          invert: Boolean(d.invertedMask),
          data: maskPlane,
        };
        userMaskCount++;
      }
    }

    return {
      name: part.layer,
      folderPath,
      left: part.bounds.x,
      top: part.bounds.y,
      width: part.bounds.w,
      height: part.bounds.h,
      opacity: item.psdVisible ? clamp(d.defaultOpacity, 0, 1) : 1.0,
      visible: item.psdVisible,
      blendMode: part.blendMode || 'normal',
      ...(userMask ? { userMask } : {}),
      rgba,
    };
  });

  const migrationReport = {
    tool: 'moc3-to-langrig',
    version: '1.1.0',
    source: {
      inputPath: extractData.inputPath || null,
      extractorBackend: extractData.backend || 'native',
      mocVersion: extractData.mocVersion ?? null,
      cubismCoreVersion: extractData.cubismCoreVersion ?? null,
      rawCanvas: extractData.rawCanvas,
      outputCanvas: extractData.outputCanvas,
      estimatedHeadPivot: extractData.estimatedHeadPivot || null,
    },
    summary: {
      totalCubismDrawables: extractData.stats?.totalDrawables ?? (extractData.drawables || []).length,
      extractedCubismDrawables: extractedOnly.length,
      mergedSkinningGroups: mergeNotes.length,
      deduplicatedOverBangsOverlays: skippedDuplicates.length,
      finalLangRigParts: classified.parts.length,
      psdFolderGroups: folderSet.size,
      psdUserMasks: userMaskCount,
      expressionsImported: langRig.expressions.length,
      warningCount: classified.warnings.length,
      averageConfidence: round2(
        classified.reportParts.reduce((s, r) => s + r.confidence, 0) /
          Math.max(1, classified.reportParts.length)
      ),
    },
    anchors: classified.anchors,
    mergedSkinningGroups: mergeNotes,
    skippedDuplicates,
    warnings: classified.warnings,
    parts: classified.reportParts,
  };

  return { langRig, psdLayers, migrationReport, modelId, psdFileName };
}

// ---------------------------------------------------------------------------
// End-to-End File Pipeline: .model3.json/.moc3 -> .psd + .l2rig.json + report
// ---------------------------------------------------------------------------

function bundleNativeMoc3Assets(inputPath, outDir, modelId, vtubeMeta = null) {
  const srcDir = path.dirname(inputPath);
  const lower = inputPath.toLowerCase();
  const baseStem = stripFileSuffix(
    stripFileSuffix(path.basename(inputPath, path.extname(inputPath)), '.model3'),
    '.vtube'
  );

  // Always resolve sibling .model3.json even when the user picked .moc3 directly!
  let model3Path = null;
  if (lower.endsWith('.model3.json') || (lower.endsWith('.json') && !lower.endsWith('.vtube.json'))) {
    model3Path = inputPath;
  } else {
    const exactModel3 = path.join(srcDir, `${baseStem}.model3.json`);
    if (fs.existsSync(exactModel3)) {
      model3Path = exactModel3;
    } else {
      try {
        const anyModel3 = fs.readdirSync(srcDir).find((f) => f.toLowerCase().endsWith('.model3.json'));
        if (anyModel3) model3Path = path.join(srcDir, anyModel3);
      } catch {
        // ignore
      }
    }
  }

  let mocSrc = lower.endsWith('.moc3') ? inputPath : null;
  let texSrcs = [];
  let physSrc = null;
  let poseSrc = null;
  let eyeBlinkParams = [];
  let lipSyncParams = [];
  const discoveredMotions = []; // { srcPath, group, name, fadeInSec, fadeOutSec }
  const seenMotionPaths = new Set();

  const addMotionCand = (srcPath, group, name, fadeInSec = 0.35, fadeOutSec = 0.35) => {
    if (!srcPath || !fs.existsSync(srcPath)) return;
    const key = path.resolve(srcPath).toLowerCase();
    if (seenMotionPaths.has(key)) return;
    seenMotionPaths.add(key);
    discoveredMotions.push({ srcPath, group, name, fadeInSec, fadeOutSec });
  };

  if (model3Path && fs.existsSync(model3Path)) {
    const m3 = readJsonSafe(model3Path);
    if (m3 && typeof m3 === 'object') {
      const refs = m3.FileReferences || {};
      if (!mocSrc && typeof refs.Moc === 'string' && refs.Moc) {
        const cand = path.resolve(srcDir, refs.Moc);
        if (fs.existsSync(cand)) mocSrc = cand;
      }
      if (Array.isArray(refs.Textures)) {
        for (const t of refs.Textures) {
          if (typeof t !== 'string' || !t) continue;
          const cand = path.resolve(srcDir, t);
          if (fs.existsSync(cand)) texSrcs.push(cand);
        }
      }
      if (typeof refs.Physics === 'string' && refs.Physics) {
        const cand = path.resolve(srcDir, refs.Physics);
        if (fs.existsSync(cand)) physSrc = cand;
      }
      if (typeof refs.Pose === 'string' && refs.Pose) {
        const cand = path.resolve(srcDir, refs.Pose);
        if (fs.existsSync(cand)) poseSrc = cand;
      }
      if (refs.Motions && typeof refs.Motions === 'object') {
        for (const [grpName, items] of Object.entries(refs.Motions)) {
          if (!Array.isArray(items)) continue;
          for (const it of items) {
            if (!it || typeof it.File !== 'string' || !it.File) continue;
            const cand = path.resolve(srcDir, it.File);
            const rawBase = stripFileSuffix(path.basename(it.File), '.motion3.json');
            addMotionCand(
              cand,
              grpName || 'Animations',
              rawBase,
              typeof it.FadeInTime === 'number' && it.FadeInTime >= 0 ? it.FadeInTime : 0.35,
              typeof it.FadeOutTime === 'number' && it.FadeOutTime >= 0 ? it.FadeOutTime : 0.35
            );
          }
        }
      }
      if (Array.isArray(m3.Groups)) {
        for (const g of m3.Groups) {
          if (!g || g.Target !== 'Parameter' || !Array.isArray(g.Ids)) continue;
          if (g.Name === 'EyeBlink') eyeBlinkParams = g.Ids.filter((s) => typeof s === 'string');
          if (g.Name === 'LipSync') lipSyncParams = g.Ids.filter((s) => typeof s === 'string');
        }
      }
    }
  }

  // Fallback texture/physics/pose discovery when no model3.json or incomplete refs
  if (texSrcs.length === 0) {
    try {
      for (const ent of fs.readdirSync(srcDir, { withFileTypes: true })) {
        if (ent.isDirectory() && (ent.name.startsWith(baseStem) || /^textures?$/i.test(ent.name))) {
          const sub = path.join(srcDir, ent.name);
          const pngs = fs
            .readdirSync(sub)
            .filter((f) => f.toLowerCase().endsWith('.png'))
            .sort()
            .map((f) => path.join(sub, f));
          if (pngs.length > 0) {
            texSrcs = pngs;
            break;
          }
        }
      }
    } catch {
      // ignore
    }
  }
  if (!physSrc) {
    const physCand = path.join(srcDir, `${baseStem}.physics3.json`);
    if (fs.existsSync(physCand)) physSrc = physCand;
  }
  if (!poseSrc) {
    const poseCand = path.join(srcDir, `${baseStem}.pose3.json`);
    if (fs.existsSync(poseCand)) {
      poseSrc = poseCand;
    } else {
      try {
        const anyPose = fs.readdirSync(srcDir).find((f) => f.toLowerCase().endsWith('.pose3.json'));
        if (anyPose) poseSrc = path.join(srcDir, anyPose);
      } catch {
        // ignore
      }
    }
  }

  // Also recursively discover VTube Studio / loose *.motion3.json files (e.g. animations/*.motion3.json)
  const looseMotions = scanFilesRecursive(srcDir, '.motion3.json', 3);
  const hasNamedIdleFile = looseMotions.some((mp) => /(?:^|[_\-\s])idle/i.test(path.basename(mp)));
  const vtsIdleIsEmote = Boolean(vtubeMeta?.idleAnimation && /(?:shock|angry|cry|surpris|mad)/i.test(vtubeMeta.idleAnimation));
  for (const mPath of looseMotions) {
    const rel = path.relative(srcDir, mPath);
    const parentFolder = path.dirname(rel);
    const fileBase = path.basename(mPath);
    const fileLow = fileBase.toLowerCase();
    const isNamedIdle = /(?:^|[_\-\s])idle/i.test(fileBase);
    const isVtsIdle = Boolean(vtubeMeta?.idleAnimation && fileLow === vtubeMeta.idleAnimation && !(vtsIdleIsEmote && hasNamedIdleFile));
    const isIdle = isNamedIdle || isVtsIdle;
    const grp = isIdle
      ? 'Idle'
      : (parentFolder && parentFolder !== '.' ? path.basename(parentFolder) : 'Animations');
    const friendly =
      vtubeMeta?.motionNamesByFile?.get(fileLow) || stripFileSuffix(fileBase, '.motion3.json');
    const fadeSec = vtubeMeta?.fadeByFile?.get(fileLow) ?? 0.35;
    addMotionCand(mPath, grp, friendly, fadeSec, fadeSec);
  }

  if (!mocSrc || texSrcs.length === 0) return null;

  const assetsDir = path.join(outDir, 'moc3_assets');
  fs.mkdirSync(assetsDir, { recursive: true });

  const mocFileName = `${modelId}.moc3`;
  fs.copyFileSync(mocSrc, path.join(assetsDir, mocFileName));

  const relTextures = [];
  for (let i = 0; i < texSrcs.length; i++) {
    const ext = path.extname(texSrcs[i]) || '.png';
    const texFileName = `texture_${String(i).padStart(2, '0')}${ext}`;
    fs.copyFileSync(texSrcs[i], path.join(assetsDir, texFileName));
    relTextures.push(`moc3_assets/${texFileName}`);
  }

  let relPhysics = '';
  if (physSrc && fs.existsSync(physSrc)) {
    const physFileName = `${modelId}.physics3.json`;
    fs.copyFileSync(physSrc, path.join(assetsDir, physFileName));
    relPhysics = `moc3_assets/${physFileName}`;
  }

  let relPose = '';
  if (poseSrc && fs.existsSync(poseSrc)) {
    const poseFileName = `${modelId}.pose3.json`;
    fs.copyFileSync(poseSrc, path.join(assetsDir, poseFileName));
    relPose = `moc3_assets/${poseFileName}`;
  }

  // Copy & index discovered .motion3.json files
  const bundledMotions = [];
  if (discoveredMotions.length > 0) {
    const motionsDir = path.join(assetsDir, 'motions');
    fs.mkdirSync(motionsDir, { recursive: true });
    const usedIds = new Set();
    const usedFiles = new Set();
    for (const dm of discoveredMotions) {
      const mDoc = readJsonSafe(dm.srcPath);
      const mMeta = (mDoc && typeof mDoc === 'object' && mDoc.Meta) ? mDoc.Meta : {};
      const duration = typeof mMeta.Duration === 'number' && Number.isFinite(mMeta.Duration) ? round2(mMeta.Duration) : 0;
      const fps = typeof mMeta.Fps === 'number' && Number.isFinite(mMeta.Fps) ? round2(mMeta.Fps) : 30;
      const isIdle = dm.group.toLowerCase() === 'idle';
      const loop = typeof mMeta.Loop === 'boolean' ? mMeta.Loop : isIdle;

      const stemId = sanitizeId(stripFileSuffix(path.basename(dm.srcPath), '.motion3.json'));
      let uniqId = stemId;
      let n = 2;
      while (usedIds.has(uniqId)) uniqId = `${stemId}_${n++}`;
      usedIds.add(uniqId);

      let outName = `${uniqId}.motion3.json`;
      let fn = 2;
      while (usedFiles.has(outName)) outName = `${uniqId}_${fn++}.motion3.json`;
      usedFiles.add(outName);

      fs.copyFileSync(dm.srcPath, path.join(motionsDir, outName));
      bundledMotions.push({
        id: uniqId,
        name: dm.name || uniqId,
        group: dm.group || 'Animations',
        file: `moc3_assets/motions/${outName}`,
        duration,
        fps,
        loop,
        fadeInSec: round2(dm.fadeInSec),
        fadeOutSec: round2(dm.fadeOutSec),
      });
    }
  }

  let idleMotionId = '';
  for (const bm of bundledMotions) {
    if (bm.group.toLowerCase() === 'idle') {
      idleMotionId = bm.id;
      break;
    }
  }

  return {
    useNativeRuntime: true,
    moc3: `moc3_assets/${mocFileName}`,
    textures: relTextures,
    ...(relPhysics ? { physics3: relPhysics } : {}),
    ...(relPose ? { pose3: relPose } : {}),
    ...(idleMotionId ? { idleMotion: idleMotionId } : {}),
    ...(vtubeMeta?.physicsFps > 0 ? { physicsFps: vtubeMeta.physicsFps } : {}),
    ...(vtubeMeta && vtubeMeta.physicsStrengthScale !== 1
      ? { physicsStrengthScale: vtubeMeta.physicsStrengthScale }
      : {}),
    ...(vtubeMeta?.positionMovement ? { positionMovement: vtubeMeta.positionMovement } : {}),
    ...(eyeBlinkParams.length > 0 ? { eyeBlinkParams } : {}),
    ...(lipSyncParams.length > 0 ? { lipSyncParams } : {}),
    ...(bundledMotions.length > 0 ? { motions: bundledMotions } : {}),
    ...(vtubeMeta?.paramBindings?.length > 0 ? { vtubeParamBindings: vtubeMeta.paramBindings } : {}),
  };
}

export function importMoc3Model(options) {
  const inputPath = path.resolve(options.inputPath);
  if (!fs.existsSync(inputPath)) {
    throw new Error(`Input file not found: ${inputPath}`);
  }

  const outDir = path.resolve(options.outDir);
  fs.mkdirSync(outDir, { recursive: true });

  const extractorPath = discoverMoc3Extractor(options.extractorPath);
  if (!extractorPath) {
    throw new Error(
      'moc3_extractor.exe not found. Build native tools first via `npm run flutter:build`.'
    );
  }

  const backend = options.backend || 'auto';
  if (!['auto', 'native', 'cubism-core'].includes(backend)) {
    throw new Error(`Invalid moc3 backend "${backend}" (expected auto, native, or cubism-core).`);
  }

  const wantsCubismCore = backend === 'cubism-core' || (backend === 'auto' && Boolean(options.cubismCorePath));
  let cubismCorePath = null;
  if (wantsCubismCore) {
    cubismCorePath = discoverCubismCoreDll(options.cubismCorePath);
    if (!cubismCorePath) {
      throw new Error(
        'Live2DCubismCore.dll not found for --backend cubism-core. Pass --cubism-core <path/to/Live2DCubismCore.dll>, ' +
          'set CUBISM_CORE_DLL, or omit --backend to use the zero-DLL native parser.'
      );
    }
  }

  const tempDir = fs.mkdtempSync(path.join(os.tmpdir(), 'langrig-moc3-'));
  try {
    const extArgs = [
      '--input', inputPath,
      '--out-dir', tempDir,
      '--backend', backend,
      '--height', String(options.height || 1328),
    ];
    if (cubismCorePath) {
      extArgs.push('--cubism-core', cubismCorePath);
    }
    if (options.nativeCanvas) extArgs.push('--native-canvas');
    if (options.includeHidden) extArgs.push('--include-hidden');

    const res = spawnSync(extractorPath, extArgs, { encoding: 'utf8' });
    if (res.status !== 0) {
      const detail = (res.stderr || res.stdout || '').trim();
      throw new Error(`moc3_extractor failed (exit ${res.status}): ${detail}`);
    }

    const extractJsonPath = path.join(tempDir, 'extract.json');
    const extractData = JSON.parse(fs.readFileSync(extractJsonPath, 'utf8'));

    const loadRgbaFn = (d) => {
      if (!d.rgbaFile) return null;
      const fp = path.join(tempDir, d.rgbaFile);
      if (!fs.existsSync(fp)) return null;
      const buf = fs.readFileSync(fp);
      return new Uint8Array(buf.buffer, buf.byteOffset, buf.byteLength);
    };

    const srcStem = stripFileSuffix(
      stripFileSuffix(path.basename(inputPath, path.extname(inputPath)), '.model3'),
      '.vtube'
    );
    const vtubeMeta = parseVtubeMetadata(path.dirname(inputPath), srcStem);

    // Also merge any loose *.exp3.json files from model directory if extractor missed them
    const existingExpFiles = new Set(
      (extractData.expressions || []).map((e) => path.basename(String(e.file || '')).toLowerCase())
    );
    for (const expPath of scanFilesRecursive(path.dirname(inputPath), '.exp3.json', 3)) {
      const bn = path.basename(expPath).toLowerCase();
      if (existingExpFiles.has(bn)) continue;
      const expDoc = readJsonSafe(expPath);
      if (expDoc && Array.isArray(expDoc.Parameters) && expDoc.Parameters.length > 0) {
        if (!Array.isArray(extractData.expressions)) extractData.expressions = [];
        extractData.expressions.push({
          name: stripFileSuffix(path.basename(expPath), '.exp3.json'),
          file: path.relative(path.dirname(inputPath), expPath).replace(/\\/g, '/'),
          parameters: expDoc.Parameters,
        });
        existingExpFiles.add(bn);
      }
    }

    const { langRig, psdLayers, migrationReport, modelId, psdFileName } = buildLangRigFromExtract(
      extractData,
      {
        id: options.id,
        name: options.name,
        loadRgbaFn,
        vtubeMeta,
      }
    );

    const psdPath = path.join(outDir, psdFileName);
    const rigPath = path.join(outDir, `${modelId}.l2rig.json`);
    const reportPath = path.join(outDir, `${modelId}.migration-report.json`);

    // Bundle exact .moc3 + texture atlases + .physics3.json + .pose3.json + .motion3.json clips
    // so LangRigEngine evaluates original Cubism deformers, blendshapes, physics & motions natively (Zero-DLL!)
    const moc3Runtime = bundleNativeMoc3Assets(inputPath, outDir, modelId, vtubeMeta);
    if (moc3Runtime) {
      langRig.moc3Runtime = moc3Runtime;
      migrationReport.summary.nativeMoc3Runtime = true;
      migrationReport.summary.hasPhysics3 = Boolean(moc3Runtime.physics3);
      migrationReport.summary.hasPose3 = Boolean(moc3Runtime.pose3);
      migrationReport.summary.motionsImported = Array.isArray(moc3Runtime.motions)
        ? moc3Runtime.motions.length
        : 0;
    }

    const psdBuf = writePsdFromLayers({
      width: langRig.canvas.width,
      height: langRig.canvas.height,
      layers: psdLayers,
    });
    fs.writeFileSync(psdPath, psdBuf);
    fs.writeFileSync(rigPath, JSON.stringify(langRig, null, 2) + '\n', 'utf8');
    fs.writeFileSync(reportPath, JSON.stringify(migrationReport, null, 2) + '\n', 'utf8');

    const validation = validateLangRig(langRig, { baseDir: outDir, checkFiles: true });
    if (!validation.ok) {
      throw new Error(`Generated LangRig failed validation:\n${validation.errors.join('\n')}`);
    }

    return {
      ok: true,
      backend: extractData.backend || 'native',
      modelId,
      rigPath,
      psdPath,
      reportPath,
      psdBytes: psdBuf.length,
      canvas: langRig.canvas,
      summary: migrationReport.summary,
      warnings: migrationReport.warnings,
      tempDir: options.keepTemp ? tempDir : null,
    };
  } finally {
    if (!options.keepTemp) {
      fs.rmSync(tempDir, { recursive: true, force: true });
    }
  }
}
