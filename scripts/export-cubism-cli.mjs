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
  /^(eye_[LR]_closed|eye_[LR]_starry|mouth_pout|mouth_cavity|mouth_teeth|mouth_tongue|mouth_lip_open|tail_left)/;

/** Synthetic WebGL angleOpacity duplicate clones (e.g. hair_side_R_wing_far132) must not be duplicated in Cubism PSDs. */
const SYNTHETIC_FAR_CLONE_PART = /_far\d+$/;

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
  const parts = [...rig.parts]
    .filter((p) => !SYNTHETIC_FAR_CLONE_PART.test(p.id))
    .sort((a, b) => a.zIndex - b.zIndex);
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

  // Sample average opaque crown hair color from hair_bangs_crown_base (if present) so hollow headwear arches
  // sitting behind front hair can seal micro-gaps without exposing dark back_hair or empty background.
  let crownFillRgb = [244, 241, 230];
  const crownPartIdx = parts.findIndex((p) => p.id === 'hair_bangs_crown_base');
  if (crownPartIdx >= 0) {
    const cPng = decoded[crownPartIdx];
    let rSum = 0, gSum = 0, bSum = 0, count = 0;
    for (let i = 0; i < cPng.width * cPng.height; i++) {
      const a = cPng.data[i * 4 + 3];
      if (a >= 240) {
        const r = cPng.data[i * 4], g = cPng.data[i * 4 + 1], b = cPng.data[i * 4 + 2];
        // Sample bright cream-white base pixels (exclude dark outlines / teal streaks)
        if (r > 215 && g > 210 && b > 195) {
          rSum += r;
          gSum += g;
          bSum += b;
          count++;
        }
      }
    }
    if (count > 50) {
      crownFillRgb = [Math.round(rSum / count), Math.round(gSum / count), Math.round(bSum / count)];
    }
  }

  let hasSplitNeckBase = false;
  const neckCutoffCanvasY = Math.round(((rig.neckPivot?.[1] ?? 390) + 120) * scale);

  // Pre-resample all layers once so we can compute exact front-hair occlusion over face_base's hidden upper skull rim.
  const prepared = parts.map((part, i) => {
    const left = Math.round(part.bounds.x * scale);
    const top = Math.round(part.bounds.y * scale);
    const width = Math.max(1, Math.round(part.bounds.w * scale));
    const height = Math.max(1, Math.round(part.bounds.h * scale));
    const rgba = resampleStraightRgba(decoded[i].data, decoded[i].width, decoded[i].height, width, height);
    return { part, left, top, width, height, rgba };
  });

  const eyeRefY = Math.min(rig.eyeLCenter?.[1] ?? 322, rig.eyeRCenter?.[1] ?? 322);

  // Build canvas-space distance field from actual visible forehead/face skin (excluding headwear & 1px crown seam pinholes)
  // so we can remove face_base's entire hidden upper bald-skull cap & temple outline (preventing any skull rim or skin
  // from poking past side hair on +30 deg pitch / +-45 deg yaw) while keeping a >= 14px buffer around real forehead skin.
  const faceBaseIdx = parts.findIndex((p) => p.id === 'face_base');
  let distFromVisibleFace = null;
  if (faceBaseIdx >= 0) {
    const faceL = prepared[faceBaseIdx];
    const occluderAlpha = new Float32Array(docWidth * docHeight);
    for (let i = 0; i < prepared.length; i++) {
      const L = prepared[i];
      if (L.part.visible === false || ALTERNATE_STATE_PART.test(L.part.id)) continue;
      const isFrontOccluder = i > faceBaseIdx && (L.part.group === 'hair' || L.part.group === 'accessory');
      const isHeadwear = L.part.id === 'maid_headdress';
      if (!isFrontOccluder && !isHeadwear) continue;
      for (let y = 0; y < L.height; y++) {
        const cy = L.top + y;
        if (cy < 0 || cy >= docHeight) continue;
        for (let x = 0; x < L.width; x++) {
          const cx = L.left + x;
          if (cx < 0 || cx >= docWidth) continue;
          const sa = L.rgba[(y * L.width + x) * 4 + 3] / 255;
          if (sa <= 0) continue;
          const di = cy * docWidth + cx;
          occluderAlpha[di] = occluderAlpha[di] + sa * (1 - occluderAlpha[di]);
        }
      }
    }
    const minForeheadSeedY = Math.round((eyeRefY - 66) * scale);
    const INF = 30000;
    distFromVisibleFace = new Int16Array(docWidth * docHeight).fill(INF);
    for (let y = 0; y < faceL.height; y++) {
      const cy = faceL.top + y;
      if (cy < minForeheadSeedY || cy >= docHeight) continue;
      for (let x = 0; x < faceL.width; x++) {
        const cx = faceL.left + x;
        if (cx < 0 || cx >= docWidth) continue;
        const fa = faceL.rgba[(y * faceL.width + x) * 4 + 3];
        if (fa >= 5 && occluderAlpha[cy * docWidth + cx] < 0.985) {
          distFromVisibleFace[cy * docWidth + cx] = 0;
        }
      }
    }
    // Two-pass Chamfer (3,4) distance transform (divided by 3 -> ~pixel Euclidean distance from visible face skin)
    for (let y = 0; y < docHeight; y++) {
      for (let x = 0; x < docWidth; x++) {
        const idx = y * docWidth + x;
        let d = distFromVisibleFace[idx];
        if (d === 0) continue;
        if (x > 0) d = Math.min(d, distFromVisibleFace[idx - 1] + 3);
        if (y > 0) {
          d = Math.min(d, distFromVisibleFace[idx - docWidth] + 3);
          if (x > 0) d = Math.min(d, distFromVisibleFace[idx - docWidth - 1] + 4);
          if (x + 1 < docWidth) d = Math.min(d, distFromVisibleFace[idx - docWidth + 1] + 4);
        }
        distFromVisibleFace[idx] = d;
      }
    }
    for (let y = docHeight - 1; y >= 0; y--) {
      for (let x = docWidth - 1; x >= 0; x--) {
        const idx = y * docWidth + x;
        let d = distFromVisibleFace[idx];
        if (d === 0) continue;
        if (x + 1 < docWidth) d = Math.min(d, distFromVisibleFace[idx + 1] + 3);
        if (y + 1 < docHeight) {
          d = Math.min(d, distFromVisibleFace[idx + docWidth] + 3);
          if (x + 1 < docWidth) d = Math.min(d, distFromVisibleFace[idx + docWidth + 1] + 4);
          if (x > 0) d = Math.min(d, distFromVisibleFace[idx + docWidth - 1] + 4);
        }
        distFromVisibleFace[idx] = d;
      }
    }
  }

  const pushExportedLayer = (meta, left, top, width, height, rgba) => {
    const order = exportedParts.length;
    const layer = {
      name: meta.id,
      left,
      top,
      width,
      height,
      rgba,
      visible: true,
      opacity: 1,
    };
    layers.push(layer);
    const hidden = meta.visible === false;
    if (!hidden && !ALTERNATE_STATE_PART.test(meta.id)) {
      compositeOver(composite, docWidth, docHeight, layer);
    }
    let clipBy = meta.clipBy ?? null;
    if (hasSplitNeckBase && clipBy === 'body_inner' && top < neckCutoffCanvasY) {
      clipBy = 'neck_base';
    }
    exportedParts.push({
      id: meta.id,
      name: meta.name,
      nameZh: meta.nameZh,
      group: meta.group,
      order,
      bounds: { x: left, y: top, w: width, h: height },
      pivot: meta.scaledPivot,
      clipBy,
      hidden,
      suggestedMesh: { cols: meta.meshCols ?? 8, rows: meta.meshRows ?? 8 },
    });
  };

  for (let i = 0; i < prepared.length; i++) {
    const { part, left, top, width, height, rgba } = prepared[i];

    // 1. Seal hollow upper crown arch inside maid_headdress (order < face_base & < front hair, > dark back/side hair)
    // down to eyebrow level so extreme head turns/tilts never expose dark back hair or empty background gaps.
    if (part.id === 'maid_headdress' && crownPartIdx >= 0) {
      const crownTopY = Math.round(parts[crownPartIdx].bounds.y * scale);
      const maxFillCanvasY = Math.round((eyeRefY - 45) * scale);
      const midX = Math.floor(width / 2);
      for (let y = 0; y < height; y++) {
        const canvasY = top + y;
        if (canvasY < crownTopY - Math.round(8 * scale) || canvasY > maxFillCanvasY) continue;
        let leftInner = -1;
        for (let x = 0; x < midX; x++) {
          if (rgba[(y * width + x) * 4 + 3] >= 200) leftInner = x;
        }
        let rightInner = -1;
        for (let x = width - 1; x >= midX; x--) {
          if (rgba[(y * width + x) * 4 + 3] >= 200) rightInner = x;
        }
        if (leftInner < 0 || rightInner < 0 || rightInner - leftInner < 6) continue;
        const xStart = Math.max(0, leftInner - Math.round(3 * scale));
        const xEnd = Math.min(width - 1, rightInner + Math.round(3 * scale));
        const fadeDist = maxFillCanvasY - canvasY;
        const fillAlpha = fadeDist < 8 * scale ? Math.max(0, fadeDist / (8 * scale)) : 1.0;
        if (fillAlpha <= 0) continue;
        for (let x = xStart; x <= xEnd; x++) {
          const idx = (y * width + x) * 4;
          const fgA = rgba[idx + 3] / 255;
          if (fgA >= 0.999) continue;
          const bgA = fillAlpha;
          const outA = fgA + bgA * (1 - fgA);
          if (outA <= 0) continue;
          rgba[idx] = Math.round((rgba[idx] * fgA + crownFillRgb[0] * bgA * (1 - fgA)) / outA);
          rgba[idx + 1] = Math.round((rgba[idx + 1] * fgA + crownFillRgb[1] * bgA * (1 - fgA)) / outA);
          rgba[idx + 2] = Math.round((rgba[idx + 2] * fgA + crownFillRgb[2] * bgA * (1 - fgA)) / outA);
          rgba[idx + 3] = Math.round(outA * 255);
        }
      }
    }

    // 1b. Trim face_base's entire hidden upper bald-skull cap & outer temple rim (strictly above eyebrows and
    // >= 14px away from any visible forehead skin), so neither face_base's bald skull outline nor hidden temple
    // skin ever pokes past hair_side_L/R under maid_headdress during +30 deg pitch up or +-45 deg yaw.
    if (part.id === 'face_base' && distFromVisibleFace) {
      const maxTrimCanvasY = Math.round((eyeRefY - 40) * scale);
      const hairSafetyMarginPx = 14 * scale;
      const hairFadeFullPx = 20 * scale;

      for (let y = 0; y < height; y++) {
        const cy = top + y;
        if (cy < 0 || cy >= docHeight || cy >= maxTrimCanvasY) continue;
        const yFade = maxTrimCanvasY - cy < 8 * scale ? (maxTrimCanvasY - cy) / (8 * scale) : 1.0;
        for (let x = 0; x < width; x++) {
          const cx = left + x;
          if (cx < 0 || cx >= docWidth) continue;
          const pi = (y * width + x) * 4;
          if (rgba[pi + 3] === 0) continue;

          const dVisPx = distFromVisibleFace[cy * docWidth + cx] / 3;
          if (dVisPx <= hairSafetyMarginPx) continue;

          const hairOcclStrength =
            dVisPx >= hairFadeFullPx
              ? 1.0
              : (dVisPx - hairSafetyMarginPx) / (hairFadeFullPx - hairSafetyMarginPx);
          const trim = Math.max(0, Math.min(1, hairOcclStrength * yFade));
          if (trim > 0) {
            const nextA = Math.round(rgba[pi + 3] * (1 - trim));
            rgba[pi + 3] = nextA;
            if (nextA === 0) {
              rgba[pi] = 0;
              rgba[pi + 1] = 0;
              rgba[pi + 2] = 0;
            }
          }
        }
      }
    }

    // 2. Automatically split combined neck + legs `body_inner` across empty torso gap (>= 80px transparent band)
    if (part.id === 'body_inner') {
      const rowHasAlpha = new Uint8Array(height);
      for (let y = 0; y < height; y++) {
        for (let x = 0; x < width; x++) {
          if (rgba[(y * width + x) * 4 + 3] > 4) {
            rowHasAlpha[y] = 1;
            break;
          }
        }
      }
      let gapStart = -1, gapEnd = -1;
      let runStart = -1;
      for (let y = 0; y < height; y++) {
        if (!rowHasAlpha[y]) {
          if (runStart < 0) runStart = y;
        } else if (runStart >= 0) {
          if (runStart > 0 && y - runStart >= Math.round(80 * scale) && y - runStart > gapEnd - gapStart) {
            gapStart = runStart;
            gapEnd = y;
          }
          runStart = -1;
        }
      }
      if (gapStart > 0 && gapEnd > gapStart && top + gapStart < neckCutoffCanvasY) {
        hasSplitNeckBase = true;
        const neckH = Math.min(height, gapStart + Math.round(4 * scale));
        const neckRgba = rgba.slice(0, neckH * width * 4);
        pushExportedLayer(
          {
            ...part,
            id: 'neck_base',
            name: 'Neck Base',
            nameZh: '颈部底色',
            group: 'body',
            scaledPivot: [
              round((rig.neckPivot?.[0] ?? part.pivot[0]) * scale, 1),
              round((rig.neckPivot?.[1] ?? part.bounds.y + neckH * 0.5) * scale, 1),
            ],
          },
          left,
          top,
          width,
          neckH,
          neckRgba
        );

        const lowerStart = Math.max(0, gapEnd - Math.round(4 * scale));
        const lowerH = height - lowerStart;
        const lowerRgba = rgba.slice(lowerStart * width * 4);
        pushExportedLayer(
          {
            ...part,
            scaledPivot: [
              round(part.pivot[0] * scale, 1),
              round(Math.max(top + lowerStart, part.pivot[1] * scale), 1),
            ],
          },
          left,
          top + lowerStart,
          width,
          lowerH,
          lowerRgba
        );
        console.log(
          `[export-cubism-cli] Split body_inner into neck_base (h=${neckH}) + lower body_inner (y=${top + lowerStart}, h=${lowerH})`
        );
        continue;
      }
    }

    pushExportedLayer(
      {
        ...part,
        scaledPivot: [round(part.pivot[0] * scale, 1), round(part.pivot[1] * scale, 1)],
      },
      left,
      top,
      width,
      height,
      rgba
    );

    // 3. Emit a horizontally mirrored `tail_left` companion layer across the pelvis centerline so Cubism
    // `ParamTailSide` switches smoothly between right and left sides behind the legs with zero inverted quads.
    if (part.id === 'tail' && !parts.some((p) => p.id === 'tail_left')) {
      const centerX = Math.round((rig.neckPivot?.[0] ?? rig.canvasWidth * 0.5) * scale);
      const mirLeft = Math.max(0, Math.min(docWidth - width, 2 * centerX - (left + width)));
      const mirRgba = new Uint8Array(width * height * 4);
      for (let y = 0; y < height; y++) {
        for (let x = 0; x < width; x++) {
          const si = (y * width + (width - 1 - x)) * 4;
          const di = (y * width + x) * 4;
          mirRgba[di] = rgba[si];
          mirRgba[di + 1] = rgba[si + 1];
          mirRgba[di + 2] = rgba[si + 2];
          mirRgba[di + 3] = rgba[si + 3];
        }
      }
      const mirPivotX = round(2 * centerX - part.pivot[0] * scale, 1);
      pushExportedLayer(
        {
          ...part,
          id: 'tail_left',
          name: 'Mirrored Left Tail',
          nameZh: '毛绒大尾巴（左侧镜像）',
          scaledPivot: [mirPivotX, round(part.pivot[1] * scale, 1)],
        },
        mirLeft,
        top,
        width,
        height,
        mirRgba
      );
      console.log(`[export-cubism-cli] Added mirrored tail_left (x=${mirLeft}, pivotX=${mirPivotX})`);
    }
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
