/**
 * Zero-dependency Spine (3.8–4.3) JSON + Atlas Importer -> LangRig v1 (.psd + .l2rig.json)
 *
 * Converts a Spine character/prop skeleton into a fully editable, agent-native LangRig v1 asset:
 *   - Pure-JS PNG decoder (`node:zlib`) supporting 8/16-bit Gray/RGB/Indexed/GrayA/RGBA + all 5 PNG filters
 *   - Spine 3.8 & 4.0–4.3 `.atlas` parser (rotated regions 90/180/270, whitespace offsets, PMA -> straight alpha)
 *   - Exact Spine Y-Up -> LangRig Y-Down coordinate, angle, shear, and IK bendDirection conversion
 *   - Region, Mesh, and LinkedMesh attachments rasterized cleanly at setup pose into an editable `<id>.psd`
 *     with folder grouping by Spine bone/slot group
 *   - Preserves full Spine bone hierarchy (`inherit`), 1/2-bone IK (`ikConstraints`), Transform Constraints
 *     (`transformConstraints`), Slots & Skins (`slots`, `skins`), weighted 4-bone LBS meshes (`customMesh` +
 *     `skinning.mode = "explicit"`), and multi-track keyframe animations (`clips` with linear/stepped/Bezier curves)
 */

import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import { DEFAULT_KINEMATICS, DEFAULT_PHYSICS_SPEC, validateLangRig } from './l2rig-core.mjs';
import { writePsdFromLayers } from './psd-codec.mjs';

const DEG2RAD = Math.PI / 180;

// ---------------------------------------------------------------------------
// 1. Zero-Dependency PNG Decoder (8/16-bit, colorType 0/2/3/4/6, filters 0-4)
// ---------------------------------------------------------------------------

function paethPredictor(a, b, c) {
  const p = a + b - c;
  const pa = Math.abs(p - a);
  const pb = Math.abs(p - b);
  const pc = Math.abs(p - c);
  if (pa <= pb && pa <= pc) return a;
  if (pb <= pc) return b;
  return c;
}

export function decodePngRgba(buf) {
  if (!Buffer.isBuffer(buf)) buf = Buffer.from(buf);
  if (
    buf.length < 33 ||
    buf[0] !== 0x89 ||
    buf[1] !== 0x50 ||
    buf[2] !== 0x4e ||
    buf[3] !== 0x47 ||
    buf[4] !== 0x0d ||
    buf[5] !== 0x0a ||
    buf[6] !== 0x1a ||
    buf[7] !== 0x0a
  ) {
    throw new Error('Invalid PNG signature');
  }

  let width = 0;
  let height = 0;
  let bitDepth = 8;
  let colorType = 6;
  let interlace = 0;
  let palette = null;
  let trns = null;
  const idatChunks = [];

  let off = 8;
  while (off + 8 <= buf.length) {
    const len = buf.readUInt32BE(off);
    const type = buf.toString('latin1', off + 4, off + 8);
    const dataStart = off + 8;
    const dataEnd = dataStart + len;
    if (dataEnd > buf.length) break;

    if (type === 'IHDR' && len >= 13) {
      width = buf.readUInt32BE(dataStart);
      height = buf.readUInt32BE(dataStart + 4);
      bitDepth = buf[dataStart + 8];
      colorType = buf[dataStart + 9];
      interlace = buf[dataStart + 12];
    } else if (type === 'PLTE') {
      palette = buf.subarray(dataStart, dataEnd);
    } else if (type === 'tRNS') {
      trns = buf.subarray(dataStart, dataEnd);
    } else if (type === 'IDAT') {
      idatChunks.push(buf.subarray(dataStart, dataEnd));
    } else if (type === 'IEND') {
      break;
    }
    off = dataEnd + 4; // skip CRC
  }

  if (width <= 0 || height <= 0 || idatChunks.length === 0) {
    throw new Error('Incomplete PNG file (missing IHDR/IDAT)');
  }
  if (interlace !== 0) {
    throw new Error('Interlaced Adam7 PNG is not supported');
  }
  if (bitDepth !== 8 && bitDepth !== 16) {
    throw new Error(`Unsupported PNG bitDepth=${bitDepth}`);
  }

  const samplesPerPixel =
    colorType === 0 ? 1 : colorType === 2 ? 3 : colorType === 3 ? 1 : colorType === 4 ? 2 : colorType === 6 ? 4 : 0;
  if (samplesPerPixel === 0) {
    throw new Error(`Unsupported PNG colorType=${colorType}`);
  }

  const bytesPerSample = bitDepth === 16 ? 2 : 1;
  const bpp = samplesPerPixel * bytesPerSample;
  const stride = width * bpp;
  const raw = zlib.inflateSync(Buffer.concat(idatChunks));
  const recon = new Uint8Array(height * stride);

  let inPos = 0;
  for (let y = 0; y < height; y++) {
    const filter = raw[inPos++];
    const rowOff = y * stride;
    const prevOff = (y - 1) * stride;
    for (let x = 0; x < stride; x++) {
      const fByte = raw[inPos++] || 0;
      const a = x >= bpp ? recon[rowOff + x - bpp] : 0;
      const b = y > 0 ? recon[prevOff + x] : 0;
      const c = y > 0 && x >= bpp ? recon[prevOff + x - bpp] : 0;
      let val = fByte;
      if (filter === 1) val = (fByte + a) & 0xff;
      else if (filter === 2) val = (fByte + b) & 0xff;
      else if (filter === 3) val = (fByte + ((a + b) >> 1)) & 0xff;
      else if (filter === 4) val = (fByte + paethPredictor(a, b, c)) & 0xff;
      recon[rowOff + x] = val;
    }
  }

  const rgba = new Uint8Array(width * height * 4);
  for (let i = 0; i < width * height; i++) {
    const si = i * bpp;
    const di = i * 4;
    if (colorType === 6) {
      rgba[di] = recon[si];
      rgba[di + 1] = recon[si + bytesPerSample];
      rgba[di + 2] = recon[si + bytesPerSample * 2];
      rgba[di + 3] = recon[si + bytesPerSample * 3];
    } else if (colorType === 2) {
      rgba[di] = recon[si];
      rgba[di + 1] = recon[si + bytesPerSample];
      rgba[di + 2] = recon[si + bytesPerSample * 2];
      rgba[di + 3] = 255;
    } else if (colorType === 4) {
      const g = recon[si];
      rgba[di] = g;
      rgba[di + 1] = g;
      rgba[di + 2] = g;
      rgba[di + 3] = recon[si + bytesPerSample];
    } else if (colorType === 0) {
      const g = recon[si];
      rgba[di] = g;
      rgba[di + 1] = g;
      rgba[di + 2] = g;
      rgba[di + 3] = 255;
    } else if (colorType === 3) {
      const idx = recon[si];
      const pi = idx * 3;
      rgba[di] = palette && pi + 2 < palette.length ? palette[pi] : 0;
      rgba[di + 1] = palette && pi + 2 < palette.length ? palette[pi + 1] : 0;
      rgba[di + 2] = palette && pi + 2 < palette.length ? palette[pi + 2] : 0;
      rgba[di + 3] = trns && idx < trns.length ? trns[idx] : 255;
    }
  }
  return { width, height, rgba };
}

// ---------------------------------------------------------------------------
// 2. Spine 3.8 & 4.0-4.3 `.atlas` Parser + Region Extraction
// ---------------------------------------------------------------------------

export function parseSpineAtlas(text) {
  const lines = String(text || '').replace(/\r\n/g, '\n').replace(/\r/g, '\n').split('\n');
  const pages = [];
  const regions = new Map();

  let curPage = null;
  let curRegion = null;

  for (let i = 0; i < lines.length; i++) {
    const rawLine = lines[i];
    const trimmed = rawLine.trim();
    if (!trimmed) {
      curPage = null;
      curRegion = null;
      continue;
    }

    const colonIdx = trimmed.indexOf(':');
    const isIndented = rawLine.startsWith(' ') || rawLine.startsWith('\t');

    if (!curPage) {
      curPage = {
        file: trimmed,
        width: 0,
        height: 0,
        pma: false,
        scale: 1,
        regions: [],
      };
      pages.push(curPage);
      curRegion = null;
      continue;
    }

    if (colonIdx !== -1 && (isIndented || !curRegion)) {
      const key = trimmed.slice(0, colonIdx).trim().toLowerCase();
      const val = trimmed.slice(colonIdx + 1).trim();
      const nums = val.split(',').map((s) => Number(s.trim()));

      if (!curRegion) {
        if (key === 'size' && nums.length >= 2) {
          curPage.width = nums[0];
          curPage.height = nums[1];
        } else if (key === 'pma') {
          curPage.pma = val === 'true' || val === '1';
        } else if (key === 'scale' && Number.isFinite(nums[0])) {
          curPage.scale = nums[0];
        }
      } else {
        if (key === 'bounds' && nums.length >= 4) {
          curRegion.x = nums[0];
          curRegion.y = nums[1];
          curRegion.width = nums[2];
          curRegion.height = nums[3];
          if (curRegion.origWidth === 0) {
            curRegion.origWidth = nums[2];
            curRegion.origHeight = nums[3];
          }
        } else if (key === 'xy' && nums.length >= 2) {
          curRegion.x = nums[0];
          curRegion.y = nums[1];
        } else if (key === 'size' && nums.length >= 2) {
          curRegion.width = nums[0];
          curRegion.height = nums[1];
          if (curRegion.origWidth === 0) {
            curRegion.origWidth = nums[0];
            curRegion.origHeight = nums[1];
          }
        } else if (key === 'orig' && nums.length >= 2) {
          curRegion.origWidth = nums[0];
          curRegion.origHeight = nums[1];
        } else if (key === 'offset' && nums.length >= 2) {
          curRegion.offsetX = nums[0];
          curRegion.offsetY = nums[1];
        } else if (key === 'offsets' && nums.length >= 4) {
          curRegion.offsetX = nums[0];
          curRegion.offsetY = nums[1];
          curRegion.origWidth = nums[2];
          curRegion.origHeight = nums[3];
        } else if (key === 'rotate') {
          if (val === 'true') curRegion.degrees = 90;
          else if (val === 'false') curRegion.degrees = 0;
          else curRegion.degrees = Number(val) || 0;
        } else if (key === 'index') {
          curRegion.index = Number(val);
        }
      }
      continue;
    }

    // New region entry inside current page
    curRegion = {
      name: trimmed,
      page: curPage,
      x: 0,
      y: 0,
      width: 0,
      height: 0,
      origWidth: 0,
      origHeight: 0,
      offsetX: 0,
      offsetY: 0,
      degrees: 0,
      index: -1,
    };
    curPage.regions.push(curRegion);
    regions.set(curRegion.name, curRegion);
  }

  return { pages, regions };
}

function extractAtlasRegionRgba(region, pageImages) {
  const img = pageImages.get(region.page.file);
  if (!img) return null;
  const origW = Math.max(1, Math.round(region.origWidth || region.width));
  const origH = Math.max(1, Math.round(region.origHeight || region.height));
  const w = Math.max(1, Math.round(region.width));
  const h = Math.max(1, Math.round(region.height));
  const out = new Uint8Array(origW * origH * 4);
  const pma = Boolean(region.page.pma);
  const deg = ((region.degrees % 360) + 360) % 360;

  // Spine offsetY is measured from the BOTTOM of the untrimmed region
  const dstOffX = Math.round(region.offsetX || 0);
  const dstOffY = Math.round(origH - h - (region.offsetY || 0));

  for (let ry = 0; ry < h; ry++) {
    const dy = dstOffY + ry;
    if (dy < 0 || dy >= origH) continue;
    for (let rx = 0; rx < w; rx++) {
      const dx = dstOffX + rx;
      if (dx < 0 || dx >= origW) continue;
      let sx, sy;
      if (deg === 90) {
        // Stored rotated 90° clockwise in atlas (dimensions swapped: h x w)
        sx = region.x + ry;
        sy = region.y + (w - 1 - rx);
      } else if (deg === 180) {
        sx = region.x + (w - 1 - rx);
        sy = region.y + (h - 1 - ry);
      } else if (deg === 270) {
        sx = region.x + (h - 1 - ry);
        sy = region.y + rx;
      } else {
        sx = region.x + rx;
        sy = region.y + ry;
      }
      if (sx < 0 || sy < 0 || sx >= img.width || sy >= img.height) continue;
      const si = (sy * img.width + sx) * 4;
      const di = (dy * origW + dx) * 4;
      const a = img.rgba[si + 3];
      if (pma && a > 0 && a < 255) {
        const inv = 255 / a;
        out[di] = Math.min(255, Math.round(img.rgba[si] * inv));
        out[di + 1] = Math.min(255, Math.round(img.rgba[si + 1] * inv));
        out[di + 2] = Math.min(255, Math.round(img.rgba[si + 2] * inv));
        out[di + 3] = a;
      } else {
        out[di] = img.rgba[si];
        out[di + 1] = img.rgba[si + 1];
        out[di + 2] = img.rgba[si + 2];
        out[di + 3] = a;
      }
    }
  }
  return { width: origW, height: origH, rgba: out };
}

// ---------------------------------------------------------------------------
// 3. 2D Affine Math & Bilinear Triangle/Quad Rasterizer (Setup Pose -> PSD)
// ---------------------------------------------------------------------------

function solveSetupWorldMatrices(bones) {
  const byName = new Map();
  const mats = [];
  for (let i = 0; i < bones.length; i++) {
    const b = bones[i];
    byName.set(b.id, i);
    const rotRad = (b.rotation || 0) * DEG2RAD;
    const shearXRad = (b.shearX || 0) * DEG2RAD;
    const shearYRad = (b.shearY || 0) * DEG2RAD;
    const la = Math.cos(rotRad + shearXRad) * (b.scaleX ?? 1);
    const lc = Math.sin(rotRad + shearXRad) * (b.scaleX ?? 1);
    const lb = -Math.sin(rotRad + shearYRad) * (b.scaleY ?? 1);
    const ld = Math.cos(rotRad + shearYRad) * (b.scaleY ?? 1);

    const pi = b.parent ? byName.get(b.parent) : undefined;
    if (pi === undefined) {
      mats.push({ a: la, b: lb, c: lc, d: ld, tx: b.x || 0, ty: b.y || 0 });
    } else {
      const p = mats[pi];
      const tx = p.a * (b.x || 0) + p.b * (b.y || 0) + p.tx;
      const ty = p.c * (b.x || 0) + p.d * (b.y || 0) + p.ty;
      const inherit = b.inherit || 'normal';
      if (inherit === 'onlyTranslation') {
        mats.push({ a: la, b: lb, c: lc, d: ld, tx, ty });
      } else if (inherit === 'noRotationOrReflection') {
        const s = Math.hypot(p.a, p.c);
        const sy = Math.hypot(p.b, p.d);
        mats.push({ a: la * s, b: lb * s, c: lc * sy, d: ld * sy, tx, ty });
      } else if (inherit === 'noScale' || inherit === 'noScaleOrReflection') {
        const pRot = Math.atan2(p.c, p.a);
        const pc = Math.cos(pRot);
        const ps = Math.sin(pRot);
        const detSign = inherit === 'noScale' && p.a * p.d - p.b * p.c < 0 ? -1 : 1;
        const pa = pc;
        const pb = -ps * detSign;
        const pc2 = ps;
        const pd = pc * detSign;
        mats.push({
          a: pa * la + pb * lc,
          b: pa * lb + pb * ld,
          c: pc2 * la + pd * lc,
          d: pc2 * lb + pd * ld,
          tx,
          ty,
        });
      } else {
        mats.push({
          a: p.a * la + p.b * lc,
          b: p.a * lb + p.b * ld,
          c: p.c * la + p.d * lc,
          d: p.c * lb + p.d * ld,
          tx,
          ty,
        });
      }
    }
  }
  return { byName, mats };
}

function xformPt(m, x, y) {
  return [m.a * x + m.b * y + m.tx, m.c * x + m.d * y + m.ty];
}

function sampleBilinearRgba(src, w, h, u, v, outRgba, dstOff) {
  const fx = Math.max(0, Math.min(w - 1, u * (w - 1)));
  const fy = Math.max(0, Math.min(h - 1, v * (h - 1)));
  const x0 = Math.floor(fx);
  const y0 = Math.floor(fy);
  const x1 = Math.min(w - 1, x0 + 1);
  const y1 = Math.min(h - 1, y0 + 1);
  const tx = fx - x0;
  const ty = fy - y0;

  const i00 = (y0 * w + x0) * 4;
  const i10 = (y0 * w + x1) * 4;
  const i01 = (y1 * w + x0) * 4;
  const i11 = (y1 * w + x1) * 4;

  const w00 = (1 - tx) * (1 - ty);
  const w10 = tx * (1 - ty);
  const w01 = (1 - tx) * ty;
  const w11 = tx * ty;

  const a00 = src[i00 + 3] * w00;
  const a10 = src[i10 + 3] * w10;
  const a01 = src[i01 + 3] * w01;
  const a11 = src[i11 + 3] * w11;
  const aSum = a00 + a10 + a01 + a11;
  if (aSum < 0.5) return;

  const invA = 1 / aSum;
  outRgba[dstOff] = Math.min(255, Math.round((src[i00] * a00 + src[i10] * a10 + src[i01] * a01 + src[i11] * a11) * invA));
  outRgba[dstOff + 1] = Math.min(255, Math.round((src[i00 + 1] * a00 + src[i10 + 1] * a10 + src[i01 + 1] * a01 + src[i11 + 1] * a11) * invA));
  outRgba[dstOff + 2] = Math.min(255, Math.round((src[i00 + 2] * a00 + src[i10 + 2] * a10 + src[i01 + 2] * a01 + src[i11 + 2] * a11) * invA));
  outRgba[dstOff + 3] = Math.min(255, Math.round(aSum));
}

function rasterizeTexturedTriangles(regionImg, worldXY, uvs, indices, canvasW, canvasH) {
  let minX = Infinity;
  let minY = Infinity;
  let maxX = -Infinity;
  let maxY = -Infinity;
  for (let i = 0; i < worldXY.length; i += 2) {
    if (worldXY[i] < minX) minX = worldXY[i];
    if (worldXY[i] > maxX) maxX = worldXY[i];
    if (worldXY[i + 1] < minY) minY = worldXY[i + 1];
    if (worldXY[i + 1] > maxY) maxY = worldXY[i + 1];
  }
  const pad = 2;
  const left = Math.max(0, Math.floor(minX) - pad);
  const top = Math.max(0, Math.floor(minY) - pad);
  const right = Math.min(canvasW, Math.ceil(maxX) + pad);
  const bottom = Math.min(canvasH, Math.ceil(maxY) + pad);
  const w = Math.max(1, right - left);
  const h = Math.max(1, bottom - top);
  const rgba = new Uint8Array(w * h * 4);

  for (let t = 0; t + 2 < indices.length; t += 3) {
    const i0 = indices[t] * 2;
    const i1 = indices[t + 1] * 2;
    const i2 = indices[t + 2] * 2;
    const x0 = worldXY[i0], y0 = worldXY[i0 + 1];
    const x1 = worldXY[i1], y1 = worldXY[i1 + 1];
    const x2 = worldXY[i2], y2 = worldXY[i2 + 1];
    const u0 = uvs[i0], v0 = uvs[i0 + 1];
    const u1 = uvs[i1], v1 = uvs[i1 + 1];
    const u2 = uvs[i2], v2 = uvs[i2 + 1];

    const denom = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2);
    if (Math.abs(denom) < 1e-6) continue;
    const invDenom = 1 / denom;

    const bx0 = Math.max(left, Math.floor(Math.min(x0, x1, x2)));
    const bx1 = Math.min(right - 1, Math.ceil(Math.max(x0, x1, x2)));
    const by0 = Math.max(top, Math.floor(Math.min(y0, y1, y2)));
    const by1 = Math.min(bottom - 1, Math.ceil(Math.max(y0, y1, y2)));

    for (let py = by0; py <= by1; py++) {
      const cy = py + 0.5;
      for (let px = bx0; px <= bx1; px++) {
        const cx = px + 0.5;
        const b0 = ((y1 - y2) * (cx - x2) + (x2 - x1) * (cy - y2)) * invDenom;
        const b1 = ((y2 - y0) * (cx - x2) + (x0 - x2) * (cy - y2)) * invDenom;
        const b2 = 1 - b0 - b1;
        if (b0 < -1e-4 || b1 < -1e-4 || b2 < -1e-4) continue;
        const u = b0 * u0 + b1 * u1 + b2 * u2;
        const v = b0 * v0 + b1 * v1 + b2 * v2;
        const dstOff = ((py - top) * w + (px - left)) * 4;
        sampleBilinearRgba(regionImg.rgba, regionImg.width, regionImg.height, u, v, rgba, dstOff);
      }
    }
  }
  return { left, top, width: w, height: h, rgba };
}

// ---------------------------------------------------------------------------
// 4. Spine BlendMode, Inherit, Curve & Group Mapping
// ---------------------------------------------------------------------------

function mapSpineBlendMode(bm) {
  switch (String(bm || 'normal').toLowerCase()) {
    case 'additive':
      return 'linear_dodge';
    case 'multiply':
      return 'multiply';
    case 'screen':
      return 'screen';
    default:
      return 'normal';
  }
}

function mapSpineInherit(raw) {
  const s = String(raw || 'normal');
  if (s === 'onlyTranslation') return 'onlyTranslation';
  if (s === 'noRotationOrReflection') return 'noRotationOrReflection';
  if (s === 'noScale') return 'noScale';
  if (s === 'noScaleOrReflection' || s === 'noFlip') return 'noScaleOrReflection';
  return 'normal';
}

function inferLangRigGroup(name) {
  const s = String(name || '').toLowerCase();
  if (/hair|bang|ponytail|braid|ahoge/.test(s)) return 'hair';
  if (/eye|brow|mouth|lip|nose|cheek|blush|face/.test(s)) return 'face';
  if (/head|ear|horn|skull/.test(s)) return 'head';
  if (/weapon|sword|gun|wand|hat|bow|ribbon|bag|wing|tail|prop|fx|effect|shield/.test(s)) return 'accessory';
  return 'body';
}

function sanitizeId(raw, usedIds, fallbackPrefix = 'part') {
  let clean = String(raw || fallbackPrefix)
    .replace(/[^a-zA-Z0-9_-]+/g, '_')
    .replace(/^_+|_+$/g, '');
  if (!clean) clean = fallbackPrefix;
  if (!usedIds.has(clean)) {
    usedIds.add(clean);
    return clean;
  }
  let n = 2;
  while (usedIds.has(`${clean}_${n}`)) n++;
  const unique = `${clean}_${n}`;
  usedIds.add(unique);
  return unique;
}

function parseSpineCurve(kf, nextKf, valKey) {
  if (!kf || kf.curve === undefined) return undefined;
  if (kf.curve === 'stepped') return 'stepped';
  if (Array.isArray(kf.curve) && kf.curve.length >= 4) {
    // Spine 3.8 uses normalized [cx1, cy1, cx2, cy2] in [0..1]; Spine 4.x uses absolute [t1, v1, t2, v2].
    const [c0, c1, c2, c3] = kf.curve;
    const t0 = kf.time ?? 0;
    const t1 = nextKf ? (nextKf.time ?? t0) : t0;
    const dt = t1 - t0;
    if (
      nextKf &&
      dt > 1e-5 &&
      (c0 > 1.001 || c2 > 1.001 || c0 < -0.001 || c2 < -0.001 || c0 >= t0 - 1e-4 && c2 <= t1 + 1e-4 && t1 > 1.0)
    ) {
      const v0 = valKey ? (kf[valKey] ?? 0) : 0;
      const v1 = valKey ? (nextKf[valKey] ?? 0) : 0;
      const dv = v1 - v0;
      const nx1 = Math.max(0, Math.min(1, (c0 - t0) / dt));
      const nx2 = Math.max(0, Math.min(1, (c2 - t0) / dt));
      const ny1 = Math.abs(dv) > 1e-5 ? (c1 - v0) / dv : c1;
      const ny2 = Math.abs(dv) > 1e-5 ? (c3 - v0) / dv : c3;
      return [nx1, ny1, nx2, ny2];
    }
    return [c0, c1, c2, c3];
  }
  return undefined;
}

function parseSpineSkins(rawSkins) {
  const out = [];
  if (Array.isArray(rawSkins)) {
    for (const sk of rawSkins) {
      if (!sk || typeof sk !== 'object') continue;
      out.push({
        id: String(sk.name || 'default'),
        attachments: sk.attachments && typeof sk.attachments === 'object' ? sk.attachments : {},
      });
    }
  } else if (rawSkins && typeof rawSkins === 'object') {
    for (const [name, attachments] of Object.entries(rawSkins)) {
      if (!attachments || typeof attachments !== 'object') continue;
      out.push({ id: name, attachments });
    }
  }
  return out;
}

// ---------------------------------------------------------------------------
// 5. Main Importer Entry Point
// ---------------------------------------------------------------------------

/**
 * Import a Spine 3.8–4.3 JSON + `.atlas` character into a LangRig v1 model.
 *
 * @param {object} options
 * @param {string} options.inputPath   Path to Spine `.json` skeleton file
 * @param {string} options.outDir      Output directory for `<id>.psd`, `<id>.l2rig.json`, `<id>.migration-report.json`
 * @param {string} [options.atlasPath] Optional explicit `.atlas` path (defaults to `<stem>.atlas` or `<stem>.atlas.txt`)
 * @param {string} [options.imagesDir] Optional folder of loose PNGs if no `.atlas` is present
 * @param {string} [options.id]        Model id
 * @param {string} [options.name]      Display name
 * @param {number} [options.height=1328] Target canvas height
 * @param {boolean} [options.nativeCanvas=false] Keep 1:1 Spine pixel scale
 */
export function importSpineModel(options) {
  const inputPath = path.resolve(options.inputPath);
  if (!fs.existsSync(inputPath)) {
    throw new Error(`Spine JSON file not found: ${inputPath}`);
  }
  const inputDir = path.dirname(inputPath);
  const stem = path.basename(inputPath, path.extname(inputPath));
  const outDir = path.resolve(options.outDir);
  fs.mkdirSync(outDir, { recursive: true });

  const id = (options.id || stem).replace(/[^a-zA-Z0-9_-]+/g, '_').toLowerCase() || 'spine_model';
  const displayName = options.name || stem;
  const spineJson = JSON.parse(fs.readFileSync(inputPath, 'utf8'));
  const skMeta = spineJson.skeleton || {};

  // Locate atlas or loose images folder
  let atlasPath = options.atlasPath ? path.resolve(options.atlasPath) : null;
  if (!atlasPath) {
    for (const cand of [
      path.join(inputDir, `${stem}.atlas`),
      path.join(inputDir, `${stem}.atlas.txt`),
    ]) {
      if (fs.existsSync(cand)) {
        atlasPath = cand;
        break;
      }
    }
  }

  let atlas = null;
  const pageImages = new Map();
  const regionCache = new Map();
  if (atlasPath && fs.existsSync(atlasPath)) {
    atlas = parseSpineAtlas(fs.readFileSync(atlasPath, 'utf8'));
    const atlasDir = path.dirname(atlasPath);
    for (const page of atlas.pages) {
      const imgPath = path.resolve(atlasDir, page.file);
      if (fs.existsSync(imgPath)) {
        pageImages.set(page.file, decodePngRgba(fs.readFileSync(imgPath)));
      }
    }
  }
  const imagesDir = options.imagesDir
    ? path.resolve(options.imagesDir)
    : fs.existsSync(path.join(inputDir, 'images'))
      ? path.join(inputDir, 'images')
      : inputDir;

  function loadAttachmentImage(attName, attPath) {
    const key = attPath || attName;
    if (regionCache.has(key)) return regionCache.get(key);
    if (atlas) {
      const reg = atlas.regions.get(key) || atlas.regions.get(attName);
      if (reg) {
        const extracted = extractAtlasRegionRgba(reg, pageImages);
        if (extracted) {
          regionCache.set(key, extracted);
          return extracted;
        }
      }
    }
    for (const candName of [key, `${key}.png`, attName, `${attName}.png`]) {
      const p = path.join(imagesDir, candName);
      if (fs.existsSync(p) && fs.statSync(p).isFile()) {
        const decoded = decodePngRgba(fs.readFileSync(p));
        regionCache.set(key, decoded);
        return decoded;
      }
    }
    return null;
  }

  // First pass: build raw Spine bones (in Spine Y-Up units) to compute exact bounding box of setup pose!
  const rawBones = Array.isArray(spineJson.bones) ? spineJson.bones : [];
  if (rawBones.length === 0) {
    throw new Error('Spine JSON contains no bones');
  }
  const rawSlots = Array.isArray(spineJson.slots) ? spineJson.slots : [];
  const parsedSkins = parseSpineSkins(spineJson.skins);

  // Preliminary 1:1 Y-Down bones at origin (0, 0) to measure true setup-pose geometry extents
  const rawBonesYDown = rawBones.map((b) => ({
    id: String(b.name),
    parent: b.parent ? String(b.parent) : '',
    x: Number(b.x || 0),
    y: -Number(b.y || 0),
    rotation: -Number(b.rotation || 0),
    scaleX: b.scaleX !== undefined ? Number(b.scaleX) : 1,
    scaleY: b.scaleY !== undefined ? Number(b.scaleY) : 1,
    shearX: -Number(b.shearX || 0),
    shearY: -Number(b.shearY || 0),
    length: Number(b.length || 0),
    inherit: mapSpineInherit(b.inherit || b.transform),
  }));
  const rawSolved = solveSetupWorldMatrices(rawBonesYDown);

  let minX = Infinity;
  let minY = Infinity;
  let maxX = -Infinity;
  let maxY = -Infinity;
  const expandBounds = (x, y) => {
    if (Number.isFinite(x) && Number.isFinite(y)) {
      if (x < minX) minX = x;
      if (x > maxX) maxX = x;
      if (y < minY) minY = y;
      if (y > maxY) maxY = y;
    }
  };

  for (const m of rawSolved.mats) expandBounds(m.tx, m.ty);
  for (const sk of parsedSkins) {
    for (const [slotName, attMap] of Object.entries(sk.attachments)) {
      const slot = rawSlots.find((s) => s.name === slotName);
      if (!slot || !attMap || typeof attMap !== 'object') continue;
      const bi = rawSolved.byName.get(slot.bone);
      if (bi === undefined) continue;
      const bm = rawSolved.mats[bi];
      for (const [attName, att] of Object.entries(attMap)) {
        if (!att || typeof att !== 'object') continue;
        const type = att.type || 'region';
        if (type === 'region') {
          const img = loadAttachmentImage(attName, att.path || att.name);
          const w = Number(att.width || img?.width || 64);
          const h = Number(att.height || img?.height || 64);
          const ax = Number(att.x || 0);
          const ay = -Number(att.y || 0);
          const arot = -Number(att.rotation || 0) * DEG2RAD;
          const asx = att.scaleX !== undefined ? Number(att.scaleX) : 1;
          const asy = att.scaleY !== undefined ? Number(att.scaleY) : 1;
          const ca = Math.cos(arot), sa = Math.sin(arot);
          const corners = [
            [-w * 0.5, -h * 0.5],
            [w * 0.5, -h * 0.5],
            [w * 0.5, h * 0.5],
            [-w * 0.5, h * 0.5],
          ];
          for (const [cx, cy] of corners) {
            const lx = ax + (cx * asx * ca - cy * asy * sa);
            const ly = ay + (cx * asx * sa + cy * asy * ca);
            const [wx, wy] = xformPt(bm, lx, ly);
            expandBounds(wx, wy);
          }
        } else if (type === 'mesh' || type === 'linkedmesh') {
          const uvs = Array.isArray(att.uvs) ? att.uvs : [];
          const verts = Array.isArray(att.vertices) ? att.vertices : [];
          if (verts.length === uvs.length && verts.length >= 6) {
            for (let vi = 0; vi < verts.length; vi += 2) {
              const [wx, wy] = xformPt(bm, Number(verts[vi]), -Number(verts[vi + 1]));
              expandBounds(wx, wy);
            }
          } else if (verts.length > uvs.length) {
            let k = 0;
            while (k < verts.length) {
              const bc = verts[k++] | 0;
              let wx = 0, wy = 0;
              for (let j = 0; j < bc && k + 3 < verts.length; j++) {
                const bIdx = verts[k++] | 0;
                const vx = Number(verts[k++]);
                const vy = -Number(verts[k++]);
                const wt = Number(verts[k++]);
                const m = rawSolved.mats[bIdx] || bm;
                const [px, py] = xformPt(m, vx, vy);
                wx += px * wt;
                wy += py * wt;
              }
              expandBounds(wx, wy);
            }
          }
        }
      }
    }
  }

  if (!Number.isFinite(minX)) {
    minX = Number(skMeta.x || -256);
    maxX = minX + Number(skMeta.width || 512);
    minY = -(Number(skMeta.y || 0) + Number(skMeta.height || 512));
    maxY = -Number(skMeta.y || 0);
  }

  const rawW = Math.max(64, maxX - minX);
  const rawH = Math.max(64, maxY - minY);
  const marginRatio = 0.08;
  const targetH = options.nativeCanvas
    ? Math.max(256, Math.round(rawH * (1 + marginRatio * 2)))
    : Math.max(256, Math.round(options.height || 1328));
  const scale = options.nativeCanvas ? 1.0 : (targetH * (1 - marginRatio * 2)) / rawH;
  const canvasW = Math.max(256, Math.round((rawW * scale) / (1 - marginRatio * 2)));
  const canvasH = targetH;
  const originX = canvasW * 0.5 - (minX + maxX) * 0.5 * scale;
  const originY = canvasH * 0.5 - (minY + maxY) * 0.5 * scale;

  // Build final canvas-space Y-Down bones
  const finalBones = rawBonesYDown.map((b) => {
    const isRoot = !b.parent;
    return {
      id: b.id,
      ...(b.parent ? { parent: b.parent } : {}),
      x: Number((isRoot ? originX + b.x * scale : b.x * scale).toFixed(3)),
      y: Number((isRoot ? originY + b.y * scale : b.y * scale).toFixed(3)),
      rotation: Number(b.rotation.toFixed(4)),
      scaleX: Number(b.scaleX.toFixed(4)),
      scaleY: Number(b.scaleY.toFixed(4)),
      shearX: Number(b.shearX.toFixed(4)),
      shearY: Number(b.shearY.toFixed(4)),
      length: Number((b.length * scale).toFixed(3)),
      ...(b.inherit !== 'normal' ? { inherit: b.inherit } : {}),
    };
  });
  const finalSolved = solveSetupWorldMatrices(finalBones);

  // Convert IK constraints (Y-Up -> Y-Down flips bendDirection!)
  const ikConstraints = [];
  for (const ik of Array.isArray(spineJson.ik) ? spineJson.ik : []) {
    if (!ik || !Array.isArray(ik.bones) || !ik.target) continue;
    const spineBendPos = ik.bendPositive !== false;
    ikConstraints.push({
      id: String(ik.name || `ik_${ikConstraints.length}`),
      bones: ik.bones.map(String),
      target: String(ik.target),
      bendDirection: spineBendPos ? -1 : 1,
      mix: ik.mix !== undefined ? Number(ik.mix) : 1.0,
      softness: Number(((ik.softness || 0) * scale).toFixed(3)),
      compress: Boolean(ik.compress),
      stretch: Boolean(ik.stretch),
      uniform: Boolean(ik.uniform),
      order: Number(ik.order || 0),
    });
  }

  // Convert Transform constraints
  const transformConstraints = [];
  for (const tc of Array.isArray(spineJson.transform) ? spineJson.transform : []) {
    if (!tc || !Array.isArray(tc.bones) || !tc.target) continue;
    transformConstraints.push({
      id: String(tc.name || `tc_${transformConstraints.length}`),
      bones: tc.bones.map(String),
      target: String(tc.target),
      rotateMix: Number(tc.mixRotate ?? tc.rotateMix ?? 0),
      translateMix: Number(tc.mixX ?? tc.translateMix ?? 0),
      scaleMix: Number(tc.mixScaleX ?? tc.scaleMix ?? 0),
      shearMix: Number(tc.mixShearY ?? tc.shearMix ?? 0),
      offsetRotation: Number((-(tc.rotation || 0)).toFixed(4)),
      offsetX: Number(((tc.x || 0) * scale).toFixed(3)),
      offsetY: Number(((-(tc.y || 0)) * scale).toFixed(3)),
      offsetScaleX: Number(tc.scaleX || 0),
      offsetScaleY: Number(tc.scaleY || 0),
      offsetShearY: Number((-(tc.shearY || 0)).toFixed(4)),
      local: Boolean(tc.local),
      relative: Boolean(tc.relative),
      order: Number(tc.order || 0),
    });
  }

  // Index linkedmesh parent templates from default skin
  const defaultSkinObj = parsedSkins.find((s) => s.id === 'default') || parsedSkins[0] || { id: 'default', attachments: {} };

  // Build Slots, Skins, Parts & PSD Layers in slot draw order
  const slotDefs = [];
  const skinMaps = new Map();
  for (const sk of parsedSkins) skinMaps.set(sk.id, {});
  if (!skinMaps.has('default')) skinMaps.set('default', {});

  const parts = [];
  const psdLayers = [];
  const usedPartIds = new Set();
  const warnings = [];
  let weightedMeshCount = 0;
  let regionPartCount = 0;

  for (let slotIdx = 0; slotIdx < rawSlots.length; slotIdx++) {
    const slot = rawSlots[slotIdx];
    const slotId = String(slot.name);
    const slotBone = String(slot.bone || finalBones[0].id);
    const defaultAtt = slot.attachment ? String(slot.attachment) : '';
    const slotBlend = mapSpineBlendMode(slot.blend);
    const slotColorAlpha =
      typeof slot.color === 'string' && slot.color.length >= 8
        ? parseInt(slot.color.slice(6, 8), 16) / 255
        : 1.0;

    // Collect unique attachments across all skins for this slot
    const attEntries = new Map(); // uniqueKey -> { attName, skinId, att }
    for (const sk of parsedSkins) {
      const slotAtts = sk.attachments[slotId];
      if (!slotAtts || typeof slotAtts !== 'object') continue;
      for (const [placeholderName, attData] of Object.entries(slotAtts)) {
        if (!attData || typeof attData !== 'object') continue;
        const type = attData.type || 'region';
        if (type !== 'region' && type !== 'mesh' && type !== 'linkedmesh') continue;
        // Attachment name in LangRig slot: `<placeholder>` for default skin, `<skin>/<placeholder>` if skin overrides it
        const effectiveAttName = sk.id === 'default' ? placeholderName : `${sk.id}::${placeholderName}`;
        if (placeholderName === defaultAtt || sk.id !== 'default') {
          const sm = skinMaps.get(sk.id);
          if (sm && (placeholderName === defaultAtt || sm[slotId] === undefined)) {
            sm[slotId] = effectiveAttName;
          }
        }
        if (!attEntries.has(effectiveAttName)) {
          attEntries.set(effectiveAttName, {
            attName: effectiveAttName,
            placeholderName,
            skinId: sk.id,
            att: attData,
          });
        }
      }
    }

    const attachmentNames = Array.from(attEntries.keys());
    slotDefs.push({
      id: slotId,
      bone: slotBone,
      default: defaultAtt,
      attachments: attachmentNames,
    });

    const boneIdx = finalSolved.byName.get(slotBone) ?? 0;
    const boneMat = finalSolved.mats[boneIdx];

    let attSubIdx = 0;
    for (const entry of attEntries.values()) {
      let att = entry.att;
      const type = att.type || 'region';
      if (type === 'linkedmesh') {
        const parentSkin = parsedSkins.find((s) => s.id === (att.skin || 'default')) || defaultSkinObj;
        const parentAtt = parentSkin.attachments?.[slotId]?.[att.parent];
        if (parentAtt) {
          att = { ...parentAtt, path: att.path || att.name || parentAtt.path, name: att.name || entry.placeholderName };
        }
      }

      const img = loadAttachmentImage(entry.placeholderName, att.path || att.name);
      if (!img) {
        warnings.push(`Missing image for slot "${slotId}" attachment "${entry.attName}"`);
        continue;
      }

      const partId = sanitizeId(
        attEntries.size === 1 ? slotId : `${slotId}_${entry.attName}`,
        usedPartIds,
        'part'
      );
      const group = inferLangRigGroup(`${slotId}_${slotBone}_${entry.attName}`);
      const zIndex = Number((slotIdx * 10 + attSubIdx * 0.1).toFixed(2));
      attSubIdx++;

      if (type === 'mesh' || type === 'linkedmesh') {
        const rawUvs = Array.isArray(att.uvs) ? att.uvs : [];
        const rawVerts = Array.isArray(att.vertices) ? att.vertices : [];
        const triangles = Array.isArray(att.triangles) ? att.triangles : [];
        const nVerts = rawUvs.length >> 1;
        if (nVerts < 3 || triangles.length < 3) continue;

        const worldXY = new Float32Array(nVerts * 2);
        const explicitSkinVerts = [];
        const isWeighted = rawVerts.length > rawUvs.length;

        if (!isWeighted) {
          for (let vi = 0; vi < nVerts; vi++) {
            const lx = Number(rawVerts[vi * 2]) * scale;
            const ly = -Number(rawVerts[vi * 2 + 1]) * scale;
            const [wx, wy] = xformPt(boneMat, lx, ly);
            worldXY[vi * 2] = wx;
            worldXY[vi * 2 + 1] = wy;
            explicitSkinVerts.push([[boneIdx, Number(lx.toFixed(3)), Number(ly.toFixed(3)), 1.0]]);
          }
        } else {
          let k = 0;
          for (let vi = 0; vi < nVerts; vi++) {
            const bc = rawVerts[k++] | 0;
            const infs = [];
            for (let j = 0; j < bc && k + 3 < rawVerts.length; j++) {
              const bIdx = rawVerts[k++] | 0;
              const lx = Number(rawVerts[k++]) * scale;
              const ly = -Number(rawVerts[k++]) * scale;
              const wt = Number(rawVerts[k++]);
              infs.push([bIdx, lx, ly, wt]);
            }
            infs.sort((a, b) => b[3] - a[3]);
            const top4 = infs.slice(0, 4);
            let wSum = 0;
            for (const inf of top4) wSum += inf[3];
            if (wSum <= 1e-6) wSum = 1;
            let wx = 0, wy = 0;
            const packed = [];
            for (const inf of top4) {
              const nw = inf[3] / wSum;
              const m = finalSolved.mats[inf[0]] || boneMat;
              const [px, py] = xformPt(m, inf[1], inf[2]);
              wx += px * nw;
              wy += py * nw;
              packed.push([inf[0], Number(inf[1].toFixed(3)), Number(inf[2].toFixed(3)), Number(nw.toFixed(5))]);
            }
            worldXY[vi * 2] = wx;
            worldXY[vi * 2 + 1] = wy;
            explicitSkinVerts.push(packed);
          }
        }

        const rast = rasterizeTexturedTriangles(img, worldXY, rawUvs, triangles, canvasW, canvasH);
        psdLayers.push({
          name: partId,
          folderPath: [group],
          left: rast.left,
          top: rast.top,
          width: rast.width,
          height: rast.height,
          opacity: slotColorAlpha,
          visible: entry.attName === defaultAtt,
          blendMode: slotBlend,
          rgba: rast.rgba,
        });

        const customVerts = [];
        for (let vi = 0; vi < nVerts; vi++) {
          const wx = worldXY[vi * 2];
          const wy = worldXY[vi * 2 + 1];
          const lu = Math.max(0, Math.min(1, (wx - rast.left) / Math.max(1, rast.width)));
          const lv = Math.max(0, Math.min(1, (wy - rast.top) / Math.max(1, rast.height)));
          customVerts.push([
            Number(wx.toFixed(3)),
            Number(wy.toFixed(3)),
            Number(lu.toFixed(5)),
            Number(lv.toFixed(5)),
          ]);
        }

        parts.push({
          id: partId,
          name: `${slotId} (${entry.attName})`,
          nameZh: `${slotId} (${entry.attName})`,
          layer: partId,
          group,
          zIndex,
          pivot: [Number(boneMat.tx.toFixed(2)), Number(boneMat.ty.toFixed(2))],
          bounds: { x: rast.left, y: rast.top, w: rast.width, h: rast.height },
          meshCols: 4,
          meshRows: 4,
          visible: true,
          opacity: Number(slotColorAlpha.toFixed(3)),
          blendMode: slotBlend,
          bone: slotBone,
          slot: slotId,
          attachment: entry.attName,
          skinning: {
            mode: 'explicit',
            hybrid: false,
            vertices: explicitSkinVerts,
          },
          customMesh: {
            vertices: customVerts,
            indices: triangles.map((idx) => idx | 0),
          },
        });
        weightedMeshCount++;
      } else {
        // Region attachment -> 2-triangle rest-pose rasterized layer + rigid bone skinning
        const w = Number(att.width || img.width) * scale;
        const h = Number(att.height || img.height) * scale;
        const ax = Number(att.x || 0) * scale;
        const ay = -Number(att.y || 0) * scale;
        const arot = -Number(att.rotation || 0) * DEG2RAD;
        const asx = att.scaleX !== undefined ? Number(att.scaleX) : 1;
        const asy = att.scaleY !== undefined ? Number(att.scaleY) : 1;
        const ca = Math.cos(arot), sa = Math.sin(arot);
        const corners = [
          [-w * 0.5, -h * 0.5],
          [w * 0.5, -h * 0.5],
          [w * 0.5, h * 0.5],
          [-w * 0.5, h * 0.5],
        ];
        const worldXY = new Float32Array(8);
        for (let ci = 0; ci < 4; ci++) {
          const [cx, cy] = corners[ci];
          const lx = ax + (cx * asx * ca - cy * asy * sa);
          const ly = ay + (cx * asx * sa + cy * asy * ca);
          const [wx, wy] = xformPt(boneMat, lx, ly);
          worldXY[ci * 2] = wx;
          worldXY[ci * 2 + 1] = wy;
        }
        const quadUvs = [0, 0, 1, 0, 1, 1, 0, 1];
        const quadIndices = [0, 1, 2, 0, 2, 3];
        const rast = rasterizeTexturedTriangles(img, worldXY, quadUvs, quadIndices, canvasW, canvasH);

        psdLayers.push({
          name: partId,
          folderPath: [group],
          left: rast.left,
          top: rast.top,
          width: rast.width,
          height: rast.height,
          opacity: slotColorAlpha,
          visible: entry.attName === defaultAtt,
          blendMode: slotBlend,
          rgba: rast.rgba,
        });

        parts.push({
          id: partId,
          name: `${slotId} (${entry.attName})`,
          nameZh: `${slotId} (${entry.attName})`,
          layer: partId,
          group,
          zIndex,
          pivot: [Number(boneMat.tx.toFixed(2)), Number(boneMat.ty.toFixed(2))],
          bounds: { x: rast.left, y: rast.top, w: rast.width, h: rast.height },
          meshCols: 4,
          meshRows: 4,
          visible: true,
          opacity: Number(slotColorAlpha.toFixed(3)),
          blendMode: slotBlend,
          bone: slotBone,
          slot: slotId,
          attachment: entry.attName,
          skinning: {
            mode: 'rigid',
            bone: slotBone,
            hybrid: false,
          },
        });
        regionPartCount++;
      }
    }
  }

  // Convert Spine animations -> LangRig skeleton.clips
  const clips = [];
  const rawAnims = spineJson.animations && typeof spineJson.animations === 'object' ? spineJson.animations : {};
  for (const [animName, animData] of Object.entries(rawAnims)) {
    if (!animData || typeof animData !== 'object') continue;
    let maxTime = 0.01;
    const bonesTracks = {};
    if (animData.bones && typeof animData.bones === 'object') {
      for (const [bName, timelines] of Object.entries(animData.bones)) {
        if (!timelines || typeof timelines !== 'object') continue;
        const bt = {};
        if (Array.isArray(timelines.rotate) && timelines.rotate.length > 0) {
          bt.rotate = timelines.rotate.map((kf, idx, arr) => {
            const t = Number(kf.time || 0);
            if (t > maxTime) maxTime = t;
            const rawVal = kf.value !== undefined ? kf.value : kf.angle || 0;
            const curve = parseSpineCurve(kf, arr[idx + 1], kf.value !== undefined ? 'value' : 'angle');
            return { t: Number(t.toFixed(4)), v: Number((-rawVal).toFixed(4)), ...(curve ? { curve } : {}) };
          });
        }
        if (Array.isArray(timelines.translate) && timelines.translate.length > 0) {
          bt.translateX = timelines.translate.map((kf, idx, arr) => {
            const t = Number(kf.time || 0);
            if (t > maxTime) maxTime = t;
            const curve = parseSpineCurve(kf, arr[idx + 1], 'x');
            return { t: Number(t.toFixed(4)), v: Number(((kf.x || 0) * scale).toFixed(3)), ...(curve ? { curve } : {}) };
          });
          bt.translateY = timelines.translate.map((kf, idx, arr) => {
            const t = Number(kf.time || 0);
            const curve = parseSpineCurve(kf, arr[idx + 1], 'y');
            return { t: Number(t.toFixed(4)), v: Number(((-(kf.y || 0)) * scale).toFixed(3)), ...(curve ? { curve } : {}) };
          });
        }
        if (Array.isArray(timelines.translatex) && timelines.translatex.length > 0) {
          bt.translateX = timelines.translatex.map((kf, idx, arr) => {
            const t = Number(kf.time || 0);
            if (t > maxTime) maxTime = t;
            const curve = parseSpineCurve(kf, arr[idx + 1], 'value');
            return { t: Number(t.toFixed(4)), v: Number(((kf.value || 0) * scale).toFixed(3)), ...(curve ? { curve } : {}) };
          });
        }
        if (Array.isArray(timelines.translatey) && timelines.translatey.length > 0) {
          bt.translateY = timelines.translatey.map((kf, idx, arr) => {
            const t = Number(kf.time || 0);
            if (t > maxTime) maxTime = t;
            const curve = parseSpineCurve(kf, arr[idx + 1], 'value');
            return { t: Number(t.toFixed(4)), v: Number(((-(kf.value || 0)) * scale).toFixed(3)), ...(curve ? { curve } : {}) };
          });
        }
        if (Array.isArray(timelines.scale) && timelines.scale.length > 0) {
          bt.scaleX = timelines.scale.map((kf, idx, arr) => {
            const t = Number(kf.time || 0);
            if (t > maxTime) maxTime = t;
            const curve = parseSpineCurve(kf, arr[idx + 1], 'x');
            return { t: Number(t.toFixed(4)), v: Number((kf.x ?? 1).toFixed(4)), ...(curve ? { curve } : {}) };
          });
          bt.scaleY = timelines.scale.map((kf, idx, arr) => {
            const t = Number(kf.time || 0);
            const curve = parseSpineCurve(kf, arr[idx + 1], 'y');
            return { t: Number(t.toFixed(4)), v: Number((kf.y ?? 1).toFixed(4)), ...(curve ? { curve } : {}) };
          });
        }
        if (Array.isArray(timelines.shear) && timelines.shear.length > 0) {
          bt.shearX = timelines.shear.map((kf, idx, arr) => {
            const t = Number(kf.time || 0);
            if (t > maxTime) maxTime = t;
            const curve = parseSpineCurve(kf, arr[idx + 1], 'x');
            return { t: Number(t.toFixed(4)), v: Number((-(kf.x || 0)).toFixed(4)), ...(curve ? { curve } : {}) };
          });
          bt.shearY = timelines.shear.map((kf, idx, arr) => {
            const t = Number(kf.time || 0);
            const curve = parseSpineCurve(kf, arr[idx + 1], 'y');
            return { t: Number(t.toFixed(4)), v: Number((-(kf.y || 0)).toFixed(4)), ...(curve ? { curve } : {}) };
          });
        }
        if (Object.keys(bt).length > 0) bonesTracks[bName] = bt;
      }
    }

    const slotsTracks = {};
    if (animData.slots && typeof animData.slots === 'object') {
      for (const [sName, timelines] of Object.entries(animData.slots)) {
        if (Array.isArray(timelines?.attachment) && timelines.attachment.length > 0) {
          slotsTracks[sName] = timelines.attachment.map((kf) => {
            const t = Number(kf.time || 0);
            if (t > maxTime) maxTime = t;
            return { t: Number(t.toFixed(4)), attachment: kf.name ? String(kf.name) : '' };
          });
        }
      }
    }

    clips.push({
      id: animName,
      name: animName,
      duration: Number(Math.max(0.1, maxTime).toFixed(4)),
      loop: true,
      bones: bonesTracks,
      ...(Object.keys(slotsTracks).length > 0 ? { slots: slotsTracks } : {}),
    });
  }

  // Infer facial/body anchors cleanly for LangRig schema compatibility
  const findBonePos = (re) => {
    const idx = finalBones.findIndex((b) => re.test(b.id));
    if (idx >= 0) return [Math.round(finalSolved.mats[idx].tx), Math.round(finalSolved.mats[idx].ty)];
    return null;
  };
  const headPos = findBonePos(/head/i) || [Math.round(canvasW * 0.5), Math.round(canvasH * 0.34)];
  const neckPos = findBonePos(/neck/i) || [headPos[0], Math.round(headPos[1] + canvasH * 0.08)];
  const eyeDist = Math.round(canvasW * 0.08);

  const psdName = `${id}.psd`;
  const psdPath = path.join(outDir, psdName);
  const psdBuf = writePsdFromLayers({ width: canvasW, height: canvasH, layers: psdLayers });
  fs.writeFileSync(psdPath, psdBuf);

  const skinsObj = {};
  for (const [skName, sm] of skinMaps.entries()) {
    skinsObj[skName] = sm;
  }

  const langRig = {
    format: 'langcore-rig',
    version: '1.0.0',
    sourcePsd: psdName,
    meta: {
      id,
      name: displayName,
      rigVersion: '1.0.0-spine-import',
      importedFrom: {
        format: 'spine-json',
        spineVersion: String(skMeta.spine || 'unknown'),
        sourceFile: path.basename(inputPath),
      },
    },
    canvas: { width: canvasW, height: canvasH },
    anchors: {
      headPivot: headPos,
      neckPivot: neckPos,
      eyeLCenter: [headPos[0] - eyeDist, Math.round(headPos[1] - canvasH * 0.03)],
      eyeRCenter: [headPos[0] + eyeDist, Math.round(headPos[1] - canvasH * 0.03)],
      mouthCenter: [headPos[0], Math.round(headPos[1] + canvasH * 0.035)],
    },
    kinematics: JSON.parse(JSON.stringify(DEFAULT_KINEMATICS)),
    physics: JSON.parse(JSON.stringify(DEFAULT_PHYSICS_SPEC)),
    skeleton: {
      defaultSkin: 'default',
      bones: finalBones,
      ikConstraints,
      transformConstraints,
      slots: slotDefs,
      skins: skinsObj,
      clips,
    },
    expressions: [{ id: 'default', name: 'Default', nameZh: '默认', params: {} }],
    parts,
  };

  const validation = validateLangRig(langRig, { baseDir: outDir, checkFiles: true });
  if (!validation.ok) {
    throw new Error(`Generated LangRig failed validation:\n${validation.errors.join('\n')}`);
  }

  const rigPath = path.join(outDir, `${id}.l2rig.json`);
  fs.writeFileSync(rigPath, JSON.stringify(langRig, null, 2) + '\n', 'utf8');

  const report = {
    ok: true,
    id,
    name: displayName,
    spineVersion: String(skMeta.spine || 'unknown'),
    rigPath,
    psdPath,
    canvas: { width: canvasW, height: canvasH, scale: Number(scale.toFixed(5)) },
    counts: {
      bones: finalBones.length,
      ikConstraints: ikConstraints.length,
      transformConstraints: transformConstraints.length,
      slots: slotDefs.length,
      skins: Object.keys(skinsObj).length,
      clips: clips.length,
      parts: parts.length,
      regionParts: regionPartCount,
      weightedMeshParts: weightedMeshCount,
      psdBytes: psdBuf.length,
    },
    warnings,
  };
  const reportPath = path.join(outDir, `${id}.migration-report.json`);
  fs.writeFileSync(reportPath, JSON.stringify(report, null, 2) + '\n', 'utf8');

  return { ...report, reportPath };
}
