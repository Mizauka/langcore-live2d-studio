#!/usr/bin/env node
/**
 * CLI Live2D Cubism Layered PSD + Metadata Exporter (Node.js / pngjs straight-alpha).
 *
 * Exports any Studio character pack (`public/characters/<packId>/rig.json` +
 * `src/characters/<packId>/pack.json`) directly to a folder ready for `vts-kit/convert.py`
 * or Live2D Cubism Editor, preserving 100% straight-alpha edge pixels.
 *
 * Usage:
 *   node scripts/export-cubism-cli.mjs [--pack qitide] [--out <outputDir>]
 */
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { PNG } from 'pngjs';
import { writePsd } from '../src/export/psdWriter.ts';
import { PARAM_DEFINITIONS, VOWEL_PRESETS } from '../src/types/live2d.ts';
import { listExpressionPresets } from '../src/characters/expressions.ts';
import { buildPoseChecks } from '../src/export/poseChecks.ts';

const SCRIPT_DIR = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(SCRIPT_DIR, '..');

const STANDARD_CUBISM_PARAMS = new Set([
  'ParamAngleX', 'ParamAngleY', 'ParamAngleZ',
  'ParamEyeLOpen', 'ParamEyeROpen', 'ParamEyeLSmile', 'ParamEyeRSmile',
  'ParamEyeBallX', 'ParamEyeBallY',
  'ParamBrowLY', 'ParamBrowRY', 'ParamBrowLAngle', 'ParamBrowRAngle', 'ParamBrowLForm', 'ParamBrowRForm',
  'ParamMouthOpenY', 'ParamMouthForm', 'ParamCheek',
  'ParamBodyAngleX', 'ParamBodyAngleY', 'ParamBodyAngleZ', 'ParamBreath',
  'ParamArmL', 'ParamArmR', 'ParamHairFront',
]);

const ALTERNATE_STATE_PART =
  /^(eye_[LR]_closed|eye_[LR]_starry|mouth_pout|mouth_cavity|mouth_teeth|mouth_tongue|mouth_lip_open)/;

function round(v, digits = 4) {
  const f = 10 ** digits;
  return Math.round(v * f) / f;
}

function buildExpressionFile(preset, defs) {
  const parameters = [];
  for (const def of defs) {
    const target = preset.params[def.id];
    if (target === undefined) continue;
    const delta = round(target - def.defaultValue);
    if (delta !== 0) parameters.push({ Id: def.id, Value: delta, Blend: 'Add' });
  }
  if (parameters.length === 0) return null;
  return { Type: 'Live2D Expression', FadeInTime: 0.25, FadeOutTime: 0.25, Parameters: parameters };
}

/** Straight-alpha-aware bilinear resampler (weights RGB by alpha so transparent pixels never bleed dark halos). */
function resampleStraightRgba(src, srcW, srcH, dstW, dstH) {
  if (srcW === dstW && srcH === dstH) {
    return new Uint8Array(src.buffer, src.byteOffset, src.byteLength);
  }
  const out = new Uint8Array(dstW * dstH * 4);
  for (let y = 0; y < dstH; y++) {
    const sy = ((y + 0.5) * srcH) / dstH - 0.5;
    const y0 = Math.max(0, Math.min(srcH - 1, Math.floor(sy)));
    const y1 = Math.max(0, Math.min(srcH - 1, y0 + 1));
    const ty = Math.max(0, Math.min(1, sy - y0));
    for (let x = 0; x < dstW; x++) {
      const sx = ((x + 0.5) * srcW) / dstW - 0.5;
      const x0 = Math.max(0, Math.min(srcW - 1, Math.floor(sx)));
      const x1 = Math.max(0, Math.min(srcW - 1, x0 + 1));
      const tx = Math.max(0, Math.min(1, sx - x0));

      const w00 = (1 - tx) * (1 - ty);
      const w10 = tx * (1 - ty);
      const w01 = (1 - tx) * ty;
      const w11 = tx * ty;

      const i00 = (y0 * srcW + x0) * 4;
      const i10 = (y0 * srcW + x1) * 4;
      const i01 = (y1 * srcW + x0) * 4;
      const i11 = (y1 * srcW + x1) * 4;

      const a00 = src[i00 + 3] * w00;
      const a10 = src[i10 + 3] * w10;
      const a01 = src[i01 + 3] * w01;
      const a11 = src[i11 + 3] * w11;
      const aSum = a00 + a10 + a01 + a11;

      const di = (y * dstW + x) * 4;
      if (aSum > 1e-4) {
        out[di] = Math.round((src[i00] * a00 + src[i10] * a10 + src[i01] * a01 + src[i11] * a11) / aSum);
        out[di + 1] = Math.round(
          (src[i00 + 1] * a00 + src[i10 + 1] * a10 + src[i01 + 1] * a01 + src[i11 + 1] * a11) / aSum
        );
        out[di + 2] = Math.round(
          (src[i00 + 2] * a00 + src[i10 + 2] * a10 + src[i01 + 2] * a01 + src[i11 + 2] * a11) / aSum
        );
      } else {
        out[di] = Math.round(src[i00] * w00 + src[i10] * w10 + src[i01] * w01 + src[i11] * w11);
        out[di + 1] = Math.round(
          src[i00 + 1] * w00 + src[i10 + 1] * w10 + src[i01 + 1] * w01 + src[i11 + 1] * w11
        );
        out[di + 2] = Math.round(
          src[i00 + 2] * w00 + src[i10 + 2] * w10 + src[i01 + 2] * w01 + src[i11 + 2] * w11
        );
      }
      out[di + 3] = Math.round(aSum);
    }
  }
  return out;
}

function compositeOver(dst, dstWidth, dstHeight, layer) {
  const src = layer.rgba;
  for (let y = 0; y < layer.height; y++) {
    const dy = layer.top + y;
    if (dy < 0 || dy >= dstHeight) continue;
    for (let x = 0; x < layer.width; x++) {
      const dx = layer.left + x;
      if (dx < 0 || dx >= dstWidth) continue;
      const si = (y * layer.width + x) * 4;
      const sa = (src[si + 3] / 255) * layer.opacity;
      if (sa <= 0) continue;
      const di = (dy * dstWidth + dx) * 4;
      const da = dst[di + 3] / 255;
      const oa = sa + da * (1 - sa);
      for (let c = 0; c < 3; c++) {
        dst[di + c] = Math.round((src[si + c] * sa + dst[di + c] * da * (1 - sa)) / oa);
      }
      dst[di + 3] = Math.round(oa * 255);
    }
  }
}

function parseArgs(argv) {
  let packId = 'qitide';
  let outDir = '';
  for (let i = 2; i < argv.length; i++) {
    if (argv[i] === '--pack' && argv[i + 1]) {
      packId = argv[++i];
    } else if (argv[i] === '--out' && argv[i + 1]) {
      outDir = argv[++i];
    }
  }
  if (!outDir) {
    outDir = path.join(REPO_ROOT, 'native', 'build', 'cubism-export', packId);
  } else {
    outDir = path.resolve(outDir);
  }
  return { packId, outDir };
}

function main() {
  const { packId, outDir } = parseArgs(process.argv);
  const packJsonPath = path.join(REPO_ROOT, 'src', 'characters', packId, 'pack.json');
  if (!fs.existsSync(packJsonPath)) {
    throw new Error(`Character pack not found: ${packJsonPath}`);
  }
  const pack = JSON.parse(fs.readFileSync(packJsonPath, 'utf-8'));
  const assetBaseRel = String(pack.assetBase || `./characters/${packId}`)
    .replace(/^\.\//, '')
    .replace(/\/+$/, '');
  const rigFile = typeof pack.rig === 'string' && pack.rig.length > 0 ? pack.rig : 'rig.json';
  const rigPath = path.join(REPO_ROOT, 'public', assetBaseRel, rigFile);
  if (!fs.existsSync(rigPath)) {
    throw new Error(`Character rig not found: ${rigPath}`);
  }
  const rig = JSON.parse(fs.readFileSync(rigPath, 'utf-8'));
  const parts = [...rig.parts].sort((a, b) => a.zIndex - b.zIndex);
  if (parts.length === 0) {
    throw new Error(`Rig ${rigPath} has 0 parts`);
  }

  console.log(`[export-cubism-cli] Reading ${parts.length} PNG layers for "${packId}"...`);
  const decoded = parts.map((p) => {
    const pngPath = path.join(REPO_ROOT, 'public', String(p.src).replace(/^\.\//, ''));
    if (!fs.existsSync(pngPath)) {
      throw new Error(`Missing part PNG: ${pngPath}`);
    }
    return PNG.sync.read(fs.readFileSync(pngPath));
  });

  const areaByScale = new Map();
  parts.forEach((p, i) => {
    if (p.bounds.w <= 0) return;
    const s = Math.max(1, Math.min(8, Math.round(decoded[i].width / p.bounds.w)));
    areaByScale.set(s, (areaByScale.get(s) ?? 0) + p.bounds.w * p.bounds.h);
  });
  let scale = 1;
  let widest = 0;
  for (const [s, area] of areaByScale) {
    if (area > widest || (area === widest && s > scale)) {
      scale = s;
      widest = area;
    }
  }

  const docWidth = Math.round(rig.canvasWidth * scale);
  const docHeight = Math.round(rig.canvasHeight * scale);
  console.log(`[export-cubism-cli] PSD canvas: ${docWidth}x${docHeight} (scale=${scale}x)`);

  const layers = [];
  const exportedParts = [];
  const composite = new Uint8Array(docWidth * docHeight * 4);

  for (let i = 0; i < parts.length; i++) {
    const part = parts[i];
    const png = decoded[i];
    const width = Math.max(1, Math.round(part.bounds.w * scale));
    const height = Math.max(1, Math.round(part.bounds.h * scale));
    const rgba = resampleStraightRgba(png.data, png.width, png.height, width, height);

    const layer = {
      name: part.id,
      left: Math.round(part.bounds.x * scale),
      top: Math.round(part.bounds.y * scale),
      width,
      height,
      rgba,
      visible: true,
      opacity: 1,
    };
    layers.push(layer);
    const hidden = part.visible === false;
    if (!hidden && !ALTERNATE_STATE_PART.test(part.id)) {
      compositeOver(composite, docWidth, docHeight, layer);
    }

    exportedParts.push({
      id: part.id,
      name: part.name,
      nameZh: part.nameZh,
      group: part.group,
      order: i,
      bounds: { x: layer.left, y: layer.top, w: width, h: height },
      pivot: [round(part.pivot[0] * scale, 1), round(part.pivot[1] * scale, 1)],
      clipBy: part.clipBy ?? null,
      hidden,
      suggestedMesh: { cols: part.meshCols ?? 8, rows: part.meshRows ?? 8 },
    });
  }

  const stem = packId.replace(/[^A-Za-z0-9_-]+/g, '-').replace(/^-+|-+$/g, '') || 'character';
  fs.mkdirSync(path.join(outDir, 'expressions'), { recursive: true });
  fs.mkdirSync(path.join(outDir, 'reference'), { recursive: true });

  const psdBytes = writePsd({ width: docWidth, height: docHeight, layers, composite });
  const psdPath = path.join(outDir, `${stem}.psd`);
  fs.writeFileSync(psdPath, psdBytes);

  const params = PARAM_DEFINITIONS.map((def) => ({
    id: def.id,
    name: def.label,
    nameZh: def.labelZh,
    group: def.group,
    min: def.min,
    max: def.max,
    default: def.defaultValue,
    standard: STANDARD_CUBISM_PARAMS.has(def.id),
    physicsOutput: def.readOnlyPhysics === true,
  }));

  const expressions = [];
  const allPresets = listExpressionPresets(
    Array.isArray(pack.expressions) ? { expressions: pack.expressions } : null
  );
  for (const preset of allPresets) {
    const file = buildExpressionFile(preset, PARAM_DEFINITIONS);
    if (!file) continue;
    const relPath = `expressions/${preset.id}.exp3.json`;
    fs.writeFileSync(path.join(outDir, relPath), JSON.stringify(file, null, 2) + '\n');
    expressions.push({ id: preset.id, name: preset.name, nameZh: preset.nameZh, file: relPath });
  }

  const anchors = {
    headPivot: rig.headPivot.map((v) => round(v * scale, 1)),
    neckPivot: rig.neckPivot.map((v) => round(v * scale, 1)),
    eyeLCenter: rig.eyeLCenter.map((v) => round(v * scale, 1)),
    eyeRCenter: rig.eyeRCenter.map((v) => round(v * scale, 1)),
    mouthCenter: rig.mouthCenter.map((v) => round(v * scale, 1)),
  };

  const characterName = pack.meta?.['zh-CN']?.name || rig.modelName || packId;
  fs.writeFileSync(
    path.join(outDir, 'parts.json'),
    JSON.stringify(
      {
        character: characterName,
        psd: `${stem}.psd`,
        canvas: { width: docWidth, height: docHeight },
        scale,
        anchors,
        parts: exportedParts,
      },
      null,
      2
    ) + '\n'
  );
  fs.writeFileSync(path.join(outDir, 'parameters.json'), JSON.stringify({ parameters: params }, null, 2) + '\n');
  fs.writeFileSync(
    path.join(outDir, 'reference', 'vowels.json'),
    JSON.stringify(
      {
        note: 'Studio mouth poses per vowel, absolute parameter values (not offsets).',
        vowels: VOWEL_PRESETS.map((v) => ({ id: v.id, kana: v.kana, params: v.params })),
      },
      null,
      2
    ) + '\n'
  );
  fs.writeFileSync(
    path.join(outDir, 'reference', 'expressions.json'),
    JSON.stringify({ expressions }, null, 2) + '\n'
  );
  fs.writeFileSync(
    path.join(outDir, 'reference', 'pose-checks.json'),
    JSON.stringify(buildPoseChecks(PARAM_DEFINITIONS), null, 2) + '\n'
  );

  console.log(
    `[export-cubism-cli] Exported ${layers.length} layers (${(psdBytes.byteLength / (1024 * 1024)).toFixed(1)} MB PSD) + ${expressions.length} expressions -> ${outDir}`
  );
}

main();
