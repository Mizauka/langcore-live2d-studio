/**
 * Zero-dependency Inochi2D (.inx / .inp) Bidirectional Codec for LangRig v1
 *
 * Implements the open BSD-2-Clause Inochi2D v0.8/1.0 binary container format:
 *   - Header:   "TRNSRTS\0" (8 bytes) + UInt32BE jsonLength + UTF-8 puppet JSON
 *   - Textures: "TEX_SECT"  (8 bytes) + UInt32BE count + [UInt32BE len + UInt8 enc (0=PNG, 1=TGA, 2=BC7) + bytes]*
 *   - Vendor:   "EXT_SECT"  (8 bytes, optional) + UInt32BE count + [UInt32BE nameLen + name + UInt32BE dataLen + json]*
 *
 * Capabilities:
 *   1. `parseInochiBuffer(buf)`  — parses any `.inx` (Inochi Creator project) or `.inp` (Inochi Session puppet)
 *   2. `writeInochiBuffer(data)` — serializes spec-compliant `.inx` / `.inp` binary containers
 *   3. `importInochiModel(opts)` — imports `.inx`/`.inp` -> standard PSD-backed LangRig v1 (`.l2rig.json` + `.psd`)
 *   4. `exportInochiModel(opts)` — exports LangRig v1 (`.l2rig.json` + `.psd`) -> `.inx` or `.inp`
 */

import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import {
  DEFAULT_KINEMATICS,
  DEFAULT_PHYSICS_SPEC,
  VALID_BLEND_MODES,
  cloneJson,
  validateLangRig,
} from './l2rig-core.mjs';
import { readPsdLayers, writePsdFromLayers } from './psd-codec.mjs';
import { decodePngRgba } from './spine-importer.mjs';

const INOCHI_MAGIC = Buffer.from('TRNSRTS\0', 'ascii');
const TEX_SECT_MAGIC = Buffer.from('TEX_SECT', 'ascii');
const EXT_SECT_MAGIC = Buffer.from('EXT_SECT', 'ascii');

export const INOCHI_TEX_PNG = 0;
export const INOCHI_TEX_TGA = 1;
export const INOCHI_TEX_BC7 = 2;
export const INOCHI_NO_TEXTURE = 4294967295; // uint.max (NO_TEXTURE sentinel in inochi2d)

// ---------------------------------------------------------------------------
// 1. Zero-Dependency Lossless PNG Encoder (RGBA8) & TGA Decoder (24/32-bit)
// ---------------------------------------------------------------------------

const CRC32_TABLE = (() => {
  const table = new Uint32Array(256);
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) {
      c = (c & 1) !== 0 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    }
    table[n] = c >>> 0;
  }
  return table;
})();

function crc32(buf) {
  let c = 0xffffffff;
  for (let i = 0; i < buf.length; i++) {
    c = CRC32_TABLE[(c ^ buf[i]) & 0xff] ^ (c >>> 8);
  }
  return (c ^ 0xffffffff) >>> 0;
}

function makePngChunk(type, data) {
  const typeBuf = Buffer.from(type, 'ascii');
  const lenBuf = Buffer.alloc(4);
  lenBuf.writeUInt32BE(data.length, 0);
  const crcInput = Buffer.concat([typeBuf, data]);
  const crcBuf = Buffer.alloc(4);
  crcBuf.writeUInt32BE(crc32(crcInput), 0);
  return Buffer.concat([lenBuf, typeBuf, data, crcBuf]);
}

export function encodePngRgba(rgba, width, height) {
  const w = Math.max(1, Math.round(width));
  const h = Math.max(1, Math.round(height));
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(w, 0);
  ihdr.writeUInt32BE(h, 4);
  ihdr[8] = 8; // bit depth
  ihdr[9] = 6; // RGBA
  ihdr[10] = 0;
  ihdr[11] = 0;
  ihdr[12] = 0;

  const stride = w * 4;
  const raw = Buffer.alloc(h * (1 + stride));
  for (let y = 0; y < h; y++) {
    const rowStart = y * (1 + stride);
    raw[rowStart] = 1; // Sub filter for fast, compact anime lineart compression
    const srcOff = y * stride;
    for (let x = 0; x < stride; x++) {
      const cur = rgba[srcOff + x] || 0;
      const left = x >= 4 ? rgba[srcOff + x - 4] || 0 : 0;
      raw[rowStart + 1 + x] = (cur - left) & 0xff;
    }
  }
  const idat = zlib.deflateSync(raw, { level: 6 });
  return Buffer.concat([
    Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
    makePngChunk('IHDR', ihdr),
    makePngChunk('IDAT', idat),
    makePngChunk('IEND', Buffer.alloc(0)),
  ]);
}

export function decodeTgaRgba(buf) {
  if (!Buffer.isBuffer(buf)) buf = Buffer.from(buf);
  if (buf.length < 18) throw new Error('Invalid TGA header (too short)');
  const idLen = buf[0];
  const colorMapType = buf[1];
  const imageType = buf[2];
  const colorMapLen = buf.readUInt16LE(5);
  const colorMapDepth = buf[7];
  const width = buf.readUInt16LE(12);
  const height = buf.readUInt16LE(14);
  const bpp = buf[16];
  const desc = buf[17];

  if (width <= 0 || height <= 0) throw new Error('Invalid TGA dimensions');
  if (imageType !== 2 && imageType !== 10) {
    throw new Error(`Unsupported TGA imageType=${imageType} (expected 2 or 10)`);
  }
  if (bpp !== 24 && bpp !== 32) {
    throw new Error(`Unsupported TGA bpp=${bpp} (expected 24 or 32)`);
  }

  const bytesPerPx = bpp / 8;
  const colorMapBytes = colorMapType ? colorMapLen * Math.ceil(colorMapDepth / 8) : 0;
  let off = 18 + idLen + colorMapBytes;
  const pixelCount = width * height;
  const raw = new Uint8Array(pixelCount * 4);

  let pxIdx = 0;
  if (imageType === 2) {
    while (pxIdx < pixelCount && off + bytesPerPx <= buf.length) {
      const b = buf[off++];
      const g = buf[off++];
      const r = buf[off++];
      const a = bytesPerPx === 4 ? buf[off++] : 255;
      const di = pxIdx * 4;
      raw[di] = r;
      raw[di + 1] = g;
      raw[di + 2] = b;
      raw[di + 3] = a;
      pxIdx++;
    }
  } else {
    // RLE compressed
    while (pxIdx < pixelCount && off < buf.length) {
      const hdr = buf[off++];
      const count = (hdr & 0x7f) + 1;
      if ((hdr & 0x80) !== 0) {
        if (off + bytesPerPx > buf.length) break;
        const b = buf[off++];
        const g = buf[off++];
        const r = buf[off++];
        const a = bytesPerPx === 4 ? buf[off++] : 255;
        for (let k = 0; k < count && pxIdx < pixelCount; k++) {
          const di = pxIdx * 4;
          raw[di] = r;
          raw[di + 1] = g;
          raw[di + 2] = b;
          raw[di + 3] = a;
          pxIdx++;
        }
      } else {
        for (let k = 0; k < count && pxIdx < pixelCount && off + bytesPerPx <= buf.length; k++) {
          const b = buf[off++];
          const g = buf[off++];
          const r = buf[off++];
          const a = bytesPerPx === 4 ? buf[off++] : 255;
          const di = pxIdx * 4;
          raw[di] = r;
          raw[di + 1] = g;
          raw[di + 2] = b;
          raw[di + 3] = a;
          pxIdx++;
        }
      }
    }
  }

  const topOrigin = (desc & 0x20) !== 0;
  if (topOrigin) {
    return { width, height, rgba: raw };
  }
  const flipped = new Uint8Array(pixelCount * 4);
  const rowBytes = width * 4;
  for (let y = 0; y < height; y++) {
    const srcOff = (height - 1 - y) * rowBytes;
    flipped.set(raw.subarray(srcOff, srcOff + rowBytes), y * rowBytes);
  }
  return { width, height, rgba: flipped };
}

// ---------------------------------------------------------------------------
// 2. Inochi2D Binary Container Parser & Writer (.inx / .inp)
// ---------------------------------------------------------------------------

export function parseInochiBuffer(buf) {
  if (!Buffer.isBuffer(buf)) buf = Buffer.from(buf);
  if (buf.length < 24 || !buf.subarray(0, 8).equals(INOCHI_MAGIC)) {
    throw new Error('Invalid Inochi2D file: missing "TRNSRTS\\0" magic header.');
  }

  let off = 8;
  const jsonLen = buf.readUInt32BE(off);
  off += 4;
  if (off + jsonLen > buf.length) {
    throw new Error(`Truncated Inochi2D JSON payload (expected ${jsonLen} bytes).`);
  }
  const jsonStr = buf.subarray(off, off + jsonLen).toString('utf8');
  off += jsonLen;
  const puppet = JSON.parse(jsonStr);

  const textures = [];
  if (off + 12 <= buf.length && buf.subarray(off, off + 8).equals(TEX_SECT_MAGIC)) {
    off += 8;
    const texCount = buf.readUInt32BE(off);
    off += 4;
    for (let i = 0; i < texCount; i++) {
      if (off + 5 > buf.length) break;
      const texLen = buf.readUInt32BE(off);
      off += 4;
      const encoding = buf[off++];
      if (off + texLen > buf.length) {
        throw new Error(`Truncated Inochi2D texture #${i} (expected ${texLen} bytes).`);
      }
      const data = Buffer.from(buf.subarray(off, off + texLen));
      off += texLen;
      textures.push({ index: i, encoding, data });
    }
  }

  const extensions = {};
  if (off + 12 <= buf.length && buf.subarray(off, off + 8).equals(EXT_SECT_MAGIC)) {
    off += 8;
    const extCount = buf.readUInt32BE(off);
    off += 4;
    for (let i = 0; i < extCount; i++) {
      if (off + 4 > buf.length) break;
      const nameLen = buf.readUInt32BE(off);
      off += 4;
      if (off + nameLen + 4 > buf.length) break;
      const name = buf.subarray(off, off + nameLen).toString('utf8');
      off += nameLen;
      const dataLen = buf.readUInt32BE(off);
      off += 4;
      if (off + dataLen > buf.length) break;
      const rawExt = buf.subarray(off, off + dataLen).toString('utf8');
      off += dataLen;
      try {
        extensions[name] = JSON.parse(rawExt);
      } catch {
        extensions[name] = rawExt;
      }
    }
  }

  return { puppet, textures, extensions };
}

export function writeInochiBuffer({ puppet, textures = [], extensions = {} }) {
  const chunks = [];
  const jsonBuf = Buffer.from(JSON.stringify(puppet), 'utf8');
  const jsonLenBuf = Buffer.alloc(4);
  jsonLenBuf.writeUInt32BE(jsonBuf.length, 0);
  chunks.push(INOCHI_MAGIC, jsonLenBuf, jsonBuf);

  const texCountBuf = Buffer.alloc(4);
  texCountBuf.writeUInt32BE(textures.length, 0);
  chunks.push(TEX_SECT_MAGIC, texCountBuf);
  for (const tex of textures) {
    const data = Buffer.isBuffer(tex.data) ? tex.data : Buffer.from(tex.data);
    const hdr = Buffer.alloc(5);
    hdr.writeUInt32BE(data.length, 0);
    hdr[4] = tex.encoding ?? INOCHI_TEX_PNG;
    chunks.push(hdr, data);
  }

  const extEntries = Object.entries(extensions || {});
  if (extEntries.length > 0) {
    const extCountBuf = Buffer.alloc(4);
    extCountBuf.writeUInt32BE(extEntries.length, 0);
    chunks.push(EXT_SECT_MAGIC, extCountBuf);
    for (const [name, payload] of extEntries) {
      const nameBuf = Buffer.from(String(name), 'utf8');
      const dataBuf = Buffer.from(
        typeof payload === 'string' ? payload : JSON.stringify(payload),
        'utf8'
      );
      const nLen = Buffer.alloc(4);
      nLen.writeUInt32BE(nameBuf.length, 0);
      const dLen = Buffer.alloc(4);
      dLen.writeUInt32BE(dataBuf.length, 0);
      chunks.push(nLen, nameBuf, dLen, dataBuf);
    }
  }

  return Buffer.concat(chunks);
}

// ---------------------------------------------------------------------------
// 3. Shared Helpers: Blend Modes, Cropping, Resampling, Classification
// ---------------------------------------------------------------------------

const INOCHI_TO_LANGRIG_BLEND = {
  Normal: 'normal',
  Multiply: 'multiply',
  Screen: 'screen',
  Overlay: 'overlay',
  Darken: 'darken',
  Lighten: 'lighten',
  ColorDodge: 'color_dodge',
  ColorBurn: 'color_burn',
  LinearDodge: 'linear_dodge',
  AddGlow: 'linear_dodge',
  Add: 'linear_dodge',
  HardLight: 'hard_light',
  SoftLight: 'soft_light',
  Difference: 'difference',
  Exclusion: 'exclusion',
  Subtract: 'subtract',
  Inverse: 'difference',
};

const LANGRIG_TO_INOCHI_BLEND = {
  normal: 'Normal',
  multiply: 'Multiply',
  screen: 'Screen',
  overlay: 'Overlay',
  darken: 'Darken',
  lighten: 'Lighten',
  color_dodge: 'ColorDodge',
  color_burn: 'ColorBurn',
  linear_dodge: 'LinearDodge',
  lighter_color: 'Lighten',
  darker_color: 'Darken',
  linear_burn: 'ColorBurn',
  hard_light: 'HardLight',
  soft_light: 'SoftLight',
  vivid_light: 'HardLight',
  linear_light: 'LinearDodge',
  pin_light: 'Overlay',
  hard_mix: 'HardLight',
  difference: 'Difference',
  exclusion: 'Exclusion',
  subtract: 'Subtract',
  divide: 'Screen',
};

function sanitizeId(raw, fallback = 'inochi_model') {
  const cleaned = String(raw || '')
    .toLowerCase()
    .replace(/[^a-z0-9_]+/g, '_')
    .replace(/^_+|_+$/g, '');
  return cleaned || fallback;
}

function sanitizePartIdPreserveCase(raw, fallback = 'part') {
  const cleaned = String(raw || '')
    .replace(/[^A-Za-z0-9_]+/g, '_')
    .replace(/^_+|_+$/g, '');
  return cleaned || fallback;
}

function round2(n) {
  return Math.round(n * 100) / 100;
}

function round3(n) {
  return Math.round(n * 1000) / 1000;
}

function clamp(v, lo, hi) {
  return Math.max(lo, Math.min(hi, v));
}

function buildProceduralBlushLayer(rig, faceLayer, canvasW, canvasH) {
  const fLeft = faceLayer.left || 0;
  const fTop = faceLayer.top || 0;
  const fw = Math.max(32, faceLayer.width || canvasW * 0.18);
  const fh = Math.max(32, faceLayer.height || canvasH * 0.16);

  const eyeR = Array.isArray(rig.anchors?.eyeRCenter) && rig.anchors.eyeRCenter.length >= 2
    ? rig.anchors.eyeRCenter
    : [fLeft + fw * 0.3, fTop + fh * 0.58];
  const eyeL = Array.isArray(rig.anchors?.eyeLCenter) && rig.anchors.eyeLCenter.length >= 2
    ? rig.anchors.eyeLCenter
    : [fLeft + fw * 0.7, fTop + fh * 0.58];
  const mouth = Array.isArray(rig.anchors?.mouthCenter) && rig.anchors.mouthCenter.length >= 2
    ? rig.anchors.mouthCenter
    : [fLeft + fw * 0.5, fTop + fh * 0.83];

  const leftEyeX = Math.min(eyeR[0], eyeL[0]);
  const rightEyeX = Math.max(eyeR[0], eyeL[0]);
  const eyeMidY = (eyeR[1] + eyeL[1]) * 0.5;
  const eyeSpan = Math.max(24, rightEyeX - leftEyeX);

  const cheekY = eyeMidY + Math.max(12, (mouth[1] - eyeMidY) * 0.56);
  const cheekLX = leftEyeX - eyeSpan * 0.14;
  const cheekRX = rightEyeX + eyeSpan * 0.14;
  const rx = Math.max(12, eyeSpan * 0.38);
  const ry = Math.max(8, eyeSpan * 0.22);

  const left = Math.max(0, Math.floor(cheekLX - rx * 1.65));
  const right = Math.min(canvasW, Math.ceil(cheekRX + rx * 1.65));
  const top = Math.max(0, Math.floor(cheekY - ry * 1.75));
  const bottom = Math.min(canvasH, Math.ceil(cheekY + ry * 1.75));
  const width = Math.max(4, right - left);
  const height = Math.max(4, bottom - top);

  const rgba = new Uint8Array(width * height * 4);
  const centers = [cheekLX, cheekRX];
  const slashOffsets = [-0.36, 0.0, 0.36];

  for (let y = 0; y < height; y++) {
    const wy = top + y + 0.5;
    for (let x = 0; x < width; x++) {
      const wx = left + x + 0.5;
      let softA = 0;
      let lineA = 0;
      for (const cx of centers) {
        const dx = (wx - cx) / rx;
        const dy = (wy - cheekY) / ry;
        const d2 = dx * dx + dy * dy;
        if (d2 < 2.4) {
          const edgeFade = clamp(1 - (Math.sqrt(d2) - 1.15) / 0.4, 0, 1);
          const g = Math.exp(-1.95 * d2) * edgeFade * 0.68;
          if (g > softA) softA = g;
          if (d2 < 0.58) {
            const env = Math.max(0, 1 - d2 / 0.58);
            for (const so of slashOffsets) {
              // Subtle 35-deg anime cheek blush strokes inside the soft glow
              const distLine = Math.abs((dx - so) * 0.82 + dy * 0.48);
              const stroke = Math.exp(-(distLine * distLine) / (2 * 0.055 * 0.055)) * env * 0.38;
              if (stroke > lineA) lineA = stroke;
            }
          }
        }
      }
      const totalA = clamp(softA + lineA * (1 - softA * 0.4), 0, 0.88);
      if (totalA > 0.004) {
        const di = (y * width + x) * 4;
        const lineMix = clamp(lineA / Math.max(0.01, totalA), 0, 1);
        rgba[di] = Math.round(255 - lineMix * 12);
        rgba[di + 1] = Math.round(114 - lineMix * 24);
        rgba[di + 2] = Math.round(128 - lineMix * 14);
        rgba[di + 3] = Math.round(totalA * 255);
      }
    }
  }
  return { left, top, width, height, rgba };
}

export function premultiplyRgba(rgba) {
  const out = new Uint8Array(rgba.length);
  for (let i = 0; i < rgba.length; i += 4) {
    const a = rgba[i + 3];
    if (a === 0) {
      out[i] = 0;
      out[i + 1] = 0;
      out[i + 2] = 0;
      out[i + 3] = 0;
    } else if (a === 255) {
      out[i] = rgba[i];
      out[i + 1] = rgba[i + 1];
      out[i + 2] = rgba[i + 2];
      out[i + 3] = 255;
    } else {
      out[i] = Math.round((rgba[i] * a) / 255);
      out[i + 1] = Math.round((rgba[i + 1] * a) / 255);
      out[i + 2] = Math.round((rgba[i + 2] * a) / 255);
      out[i + 3] = a;
    }
  }
  return out;
}

export function unpremultiplyRgba(rgba) {
  const out = new Uint8Array(rgba.length);
  for (let i = 0; i < rgba.length; i += 4) {
    const a = rgba[i + 3];
    if (a === 0) {
      out[i] = 0;
      out[i + 1] = 0;
      out[i + 2] = 0;
      out[i + 3] = 0;
    } else if (a === 255) {
      out[i] = rgba[i];
      out[i + 1] = rgba[i + 1];
      out[i + 2] = rgba[i + 2];
      out[i + 3] = 255;
    } else {
      out[i] = Math.min(255, Math.round((rgba[i] * 255) / a));
      out[i + 1] = Math.min(255, Math.round((rgba[i + 1] * 255) / a));
      out[i + 2] = Math.min(255, Math.round((rgba[i + 2] * 255) / a));
      out[i + 3] = a;
    }
  }
  return out;
}

function smoothStep01(edge0, edge1, x) {
  if (Math.abs(edge1 - edge0) < 1e-6) return x >= edge1 ? 1 : 0;
  const t = clamp((x - edge0) / (edge1 - edge0), 0, 1);
  return t * t * (3 - 2 * t);
}

function evalAxisAngleOpacity(axisRule, angleDeg) {
  if (!axisRule || typeof axisRule !== 'object') return 1;
  let factor = 1;
  if (typeof axisRule.fadeInStart === 'number' && typeof axisRule.fadeInEnd === 'number') {
    factor *= smoothStep01(axisRule.fadeInStart, axisRule.fadeInEnd, angleDeg);
  }
  if (typeof axisRule.fadeOutStart === 'number' && typeof axisRule.fadeOutEnd === 'number') {
    factor *= 1 - smoothStep01(axisRule.fadeOutStart, axisRule.fadeOutEnd, angleDeg);
  }
  const minOp = typeof axisRule.minOpacity === 'number' ? axisRule.minOpacity : 0;
  const maxOp = typeof axisRule.maxOpacity === 'number' ? axisRule.maxOpacity : 1;
  return clamp(minOp + (maxOp - minOp) * factor, 0, 1);
}

function evaluatePartAngleOpacity(rule, angleXDeg, angleYDeg) {
  if (!rule || typeof rule !== 'object') return 1;
  let mult = 1;
  if (rule.x) mult *= evalAxisAngleOpacity(rule.x, angleXDeg);
  if (rule.y) mult *= evalAxisAngleOpacity(rule.y, angleYDeg);
  return clamp(mult, 0, 1);
}

function cropRgbaTight(rgba, width, height) {
  let minX = width;
  let minY = height;
  let maxX = -1;
  let maxY = -1;
  for (let y = 0; y < height; y++) {
    const row = y * width * 4;
    for (let x = 0; x < width; x++) {
      if (rgba[row + x * 4 + 3] > 2) {
        if (x < minX) minX = x;
        if (x > maxX) maxX = x;
        if (y < minY) minY = y;
        if (y > maxY) maxY = y;
      }
    }
  }
  if (maxX < minX || maxY < minY) return null;
  const pad = 2;
  const x0 = Math.max(0, minX - pad);
  const y0 = Math.max(0, minY - pad);
  const x1 = Math.min(width - 1, maxX + pad);
  const y1 = Math.min(height - 1, maxY + pad);
  const cw = x1 - x0 + 1;
  const ch = y1 - y0 + 1;
  const out = new Uint8Array(cw * ch * 4);
  for (let y = 0; y < ch; y++) {
    const srcOff = ((y0 + y) * width + x0) * 4;
    out.set(rgba.subarray(srcOff, srcOff + cw * 4), y * cw * 4);
  }
  return { x: x0, y: y0, width: cw, height: ch, rgba: out };
}

function blitTransformedRgba(dst, dstW, dstH, src, srcW, srcH, cx, cy, scaleX, scaleY, rotRad) {
  if (srcW <= 0 || srcH <= 0) return;
  const halfW = srcW * 0.5;
  const halfH = srcH * 0.5;
  const cos = Math.cos(rotRad);
  const sin = Math.sin(rotRad);
  const sx = Math.abs(scaleX) < 1e-4 ? 1e-4 : scaleX;
  const sy = Math.abs(scaleY) < 1e-4 ? 1e-4 : scaleY;

  const corners = [
    [-halfW * sx, -halfH * sy],
    [halfW * sx, -halfH * sy],
    [halfW * sx, halfH * sy],
    [-halfW * sx, halfH * sy],
  ].map(([lx, ly]) => [cx + lx * cos - ly * sin, cy + lx * sin + ly * cos]);

  const minX = Math.max(0, Math.floor(Math.min(...corners.map((c) => c[0]))));
  const maxX = Math.min(dstW - 1, Math.ceil(Math.max(...corners.map((c) => c[0]))));
  const minY = Math.max(0, Math.floor(Math.min(...corners.map((c) => c[1]))));
  const maxY = Math.min(dstH - 1, Math.ceil(Math.max(...corners.map((c) => c[1]))));

  for (let dy = minY; dy <= maxY; dy++) {
    const ry = dy + 0.5 - cy;
    for (let dx = minX; dx <= maxX; dx++) {
      const rx = dx + 0.5 - cx;
      const lx = (rx * cos + ry * sin) / sx + halfW;
      const ly = (-rx * sin + ry * cos) / sy + halfH;
      if (lx < 0 || ly < 0 || lx >= srcW || ly >= srcH) continue;
      const x0 = Math.floor(lx);
      const y0 = Math.floor(ly);
      const x1 = Math.min(srcW - 1, x0 + 1);
      const y1 = Math.min(srcH - 1, y0 + 1);
      const fx = lx - x0;
      const fy = ly - y0;
      const i00 = (y0 * srcW + x0) * 4;
      const i10 = (y0 * srcW + x1) * 4;
      const i01 = (y1 * srcW + x0) * 4;
      const i11 = (y1 * srcW + x1) * 4;
      const w00 = (1 - fx) * (1 - fy);
      const w10 = fx * (1 - fy);
      const w01 = (1 - fx) * fy;
      const w11 = fx * fy;
      const di = (dy * dstW + dx) * 4;
      dst[di] = Math.round(src[i00] * w00 + src[i10] * w10 + src[i01] * w01 + src[i11] * w11);
      dst[di + 1] = Math.round(src[i00 + 1] * w00 + src[i10 + 1] * w10 + src[i01 + 1] * w01 + src[i11 + 1] * w11);
      dst[di + 2] = Math.round(src[i00 + 2] * w00 + src[i10 + 2] * w10 + src[i01 + 2] * w01 + src[i11 + 2] * w11);
      dst[di + 3] = Math.round(src[i00 + 3] * w00 + src[i10 + 3] * w10 + src[i01 + 3] * w01 + src[i11 + 3] * w11);
    }
  }
}

function classifyInochiPart(name, groupPath, bbox, canvasW, canvasH) {
  const full = `${groupPath}/${name}`.toLowerCase();
  const inHeadTree = /(?:^|\/)(?:head|face|eyes?|brows?|mouth|hair|ears?)(?:$|\/)/i.test(groupPath || '');
  const cx = bbox.x + bbox.w * 0.5;
  const cy = bbox.y + bbox.h * 0.5;
  const side = /(?:^|[_\s\-\/])(?:l|left)(?:$|[_\s\-\/\d])|左/i.test(full)
    ? 'L'
    : /(?:^|[_\s\-\/])(?:r|right)(?:$|[_\s\-\/\d])|右/i.test(full)
      ? 'R'
      : cx >= canvasW * 0.5
        ? 'L'
        : 'R';

  if (/tail|尾巴|しっぽ/.test(full) && !/twintail/.test(full)) return { role: 'TAIL', group: 'accessory', parent: 'body', side: 'C' };
  if (/twintail|双马尾/.test(full)) return { role: 'TWINTAIL', group: 'hair', parent: 'head', side };
  if (/ahoge|呆毛|アホ毛/.test(full)) return { role: 'AHOGE', group: 'hair', parent: 'head', side: 'C' };
  if (/headdress|headband|maid.*head|发箍|头饰|カチューシャ/.test(full)) return { role: 'MAID_HEADDRESS', group: 'accessory', parent: 'head', side: 'C' };
  if (/head_fin|cat_?ear|kemonomimi|ear|耳|ケモ耳/.test(full)) return { role: 'HEAD_FIN', group: 'accessory', parent: 'head', side };
  if (/brow|眉/.test(full)) return { role: 'BROW', group: 'face', parent: 'head', side };
  if (/eye.*closed|closed.*eye|闭眼/.test(full)) return { role: 'EYE_CLOSED', group: 'face', parent: 'head', side };
  if (/highlight.*sub|sub.*highlight/.test(full)) return { role: 'EYE_HIGHLIGHT_SUB', group: 'face', parent: 'head', side };
  if (/highlight|高光/.test(full)) return { role: 'EYE_HIGHLIGHT_MAIN', group: 'face', parent: 'head', side };
  if (/iris|pupil|瞳|黑眼珠/.test(full)) return { role: 'EYE_IRIS', group: 'face', parent: 'head', side };
  if (/sclera|eye.*white|眼白/.test(full)) return { role: 'EYE_SCLERA', group: 'face', parent: 'head', side };
  if (/lash.*lower|lower.*lash|下睫/.test(full)) return { role: 'EYE_LASHES_LOWER', group: 'face', parent: 'head', side };
  if (/crease|双眼皮/.test(full)) return { role: 'EYE_CREASE', group: 'face', parent: 'head', side };
  if (/lash|eyelid|眼睫|眼皮|眼线|eye|目|眼/.test(full)) return { role: 'EYE_LASHES_UPPER', group: 'face', parent: 'head', side };
  if (/tongue.*out|吐舌/.test(full)) return { role: 'MOUTH_TONGUE_OUT', group: 'face', parent: 'head', side: 'C' };
  if (/tongue|舌/.test(full)) return { role: 'MOUTH_TONGUE', group: 'face', parent: 'head', side: 'C' };
  if (/pout|嘟嘴/.test(full)) return { role: 'MOUTH_POUT', group: 'face', parent: 'head', side: 'C' };
  if (/mouth.*closed|closed.*mouth|闭嘴/.test(full)) return { role: 'MOUTH_CLOSED', group: 'face', parent: 'head', side: 'C' };
  if (/mouth|lip|口|嘴/.test(full)) return { role: 'MOUTH_CAVITY', group: 'face', parent: 'head', side: 'C' };
  if (/nose|鼻/.test(full)) return { role: 'NOSE', group: 'face', parent: 'head', side: 'C' };
  if (/blush|cheek|腮红|脸红|頬/.test(full)) return { role: 'FACE_BASE', group: 'face', parent: 'head', side: 'C' };
  if (/bang|fringe|front.*hair|刘海|前发|前髪/.test(full)) return { role: 'HAIR_BANGS', group: 'hair', parent: 'head', side: 'C' };
  if (/side.*hair|hair.*side|侧发|鬓角|横髪/.test(full)) return { role: 'HAIR_SIDE', group: 'hair', parent: 'head', side };
  if (/back.*hair|hair.*back|后发|後髪|长发/.test(full)) return { role: 'BACK_HAIR_WARP', group: 'hair', parent: 'head', side: 'C' };
  if (/hair|发|髪/.test(full)) return { role: cy < canvasH * 0.35 ? 'HAIR_BANGS' : 'BACK_HAIR_WARP', group: 'hair', parent: 'head', side: 'C' };
  if (/face|head|脸|顔/.test(full)) return { role: 'FACE_BASE', group: 'head', parent: 'head', side: 'C' };
  if (/neck.*shadow|脖.*影/.test(full)) return { role: 'NECK_SHADOW', group: 'body', parent: 'body', side: 'C' };
  if (/neck|脖|首/.test(full)) return { role: 'BODY_INNER', group: 'body', parent: 'body', side: 'C' };
  if (/arm|hand|sleeve|手|袖|腕/.test(full)) return { role: 'ARM_LIMB', group: 'body', parent: 'body', side };
  if (/skirt|apron|裙|围裙/.test(full)) return { role: 'SKIRT_PLEATED', group: 'body', parent: 'body', side: 'C' };
  if (/chest|badge|ribbon.*chest|领结|胸/.test(full)) return { role: 'CHEST_ACCESSORY', group: 'accessory', parent: 'body', side: 'C' };
  if (/body|torso|jacket|shirt|dress|身|衣|服/.test(full)) return { role: 'JACKET_TORSO', group: 'body', parent: 'body', side: 'C' };
  if (inHeadTree || cy < canvasH * 0.36) return { role: 'MAID_HEADDRESS', group: 'head', parent: 'head', side: 'C' };
  return { role: 'CLOTH_SWAY', group: 'body', parent: 'body', side: 'C' };
}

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
  { id: 'ParamBrowLY', label: 'Left Brow Y', labelZh: '左眉上下', group: 'brows', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamBrowRY', label: 'Right Brow Y', labelZh: '右眉上下', group: 'brows', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamMouthOpenY', label: 'Mouth Open', labelZh: '张嘴', group: 'mouth', min: 0, max: 1.25, defaultValue: 0, step: 0.01 },
  { id: 'ParamMouthForm', label: 'Mouth Form', labelZh: '嘴型笑撇', group: 'mouth', min: -1, max: 1, defaultValue: 0.2, step: 0.01 },
  { id: 'ParamCheek', label: 'Blush', labelZh: '脸红', group: 'face', min: 0, max: 1, defaultValue: 0.15, step: 0.01 },
  { id: 'ParamBodyAngleX', label: 'Body X', labelZh: '身体左右', group: 'body', min: -10, max: 10, defaultValue: 0, step: 0.2, unit: '°' },
  { id: 'ParamBodyAngleY', label: 'Body Y', labelZh: '身体上下', group: 'body', min: -10, max: 10, defaultValue: 0, step: 0.2, unit: '°' },
  { id: 'ParamBodyAngleZ', label: 'Body Z', labelZh: '身体倾斜', group: 'body', min: -10, max: 10, defaultValue: 0, step: 0.2, unit: '°' },
  { id: 'ParamBreath', label: 'Breath', labelZh: '呼吸', group: 'body', min: 0, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamHairFront', label: 'Hair Front', labelZh: '前发物理', group: 'physics', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamHairSide', label: 'Hair Side', labelZh: '侧发物理', group: 'physics', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamHairBack', label: 'Hair Back', labelZh: '后发物理', group: 'physics', min: -1, max: 1, defaultValue: 0, step: 0.01 },
];

const DEFAULT_EXPRESSIONS = [
  {
    id: 'default',
    name: 'Neutral',
    nameZh: '默认',
    accent: '#2E66E5',
    description: 'Standard neutral idle expression',
    params: { ParamEyeLOpen: 1, ParamEyeROpen: 1, ParamMouthOpenY: 0, ParamMouthForm: 0.2, ParamCheek: 0.15 },
  },
  {
    id: 'happy',
    name: 'Happy',
    nameZh: '开心',
    accent: '#3BA0F2',
    description: 'Cheerful smile',
    params: { ParamEyeLOpen: 0.92, ParamEyeROpen: 0.92, ParamEyeLSmile: 0.72, ParamEyeRSmile: 0.72, ParamMouthOpenY: 0.4, ParamMouthForm: 0.9, ParamCheek: 0.65 },
  },
  {
    id: 'surprised',
    name: 'Surprised',
    nameZh: '惊讶',
    accent: '#F59E0B',
    description: 'Wide eyes and open mouth',
    params: { ParamEyeLOpen: 1.2, ParamEyeROpen: 1.2, ParamBrowLY: 0.8, ParamBrowRY: 0.8, ParamMouthOpenY: 0.78, ParamMouthForm: -0.2 },
  },
  {
    id: 'shy',
    name: 'Shy',
    nameZh: '害羞',
    accent: '#EC4899',
    description: 'Blushing shy look',
    params: { ParamEyeLOpen: 0.82, ParamEyeROpen: 0.82, ParamBrowLY: -0.25, ParamBrowRY: -0.25, ParamMouthOpenY: 0.06, ParamCheek: 1.0 },
  },
];

// ---------------------------------------------------------------------------
// 4. Export: LangRig v1 (.l2rig.json + .psd) -> Inochi2D (.inx / .inp)
// ---------------------------------------------------------------------------

function makeDeterministicUuid(seed) {
  let h = 2166136261 >>> 0;
  const s = String(seed);
  for (let i = 0; i < s.length; i++) {
    h ^= s.charCodeAt(i);
    h = Math.imul(h, 16777619) >>> 0;
  }
  return (h & 0x7fffffff) || 1;
}

function buildGridMesh(width, height, cols = 2, rows = 2) {
  const hw = width * 0.5;
  const hh = height * 0.5;
  const verts = [];
  const uvs = [];
  const indices = [];
  for (let r = 0; r <= rows; r++) {
    const v = r / rows;
    const py = round2(-hh + v * height);
    for (let c = 0; c <= cols; c++) {
      const u = c / cols;
      const px = round2(-hw + u * width);
      verts.push(px, py);
      uvs.push(round2(u), round2(v));
    }
  }
  const stride = cols + 1;
  for (let r = 0; r < rows; r++) {
    for (let c = 0; c < cols; c++) {
      const i0 = r * stride + c;
      const i1 = i0 + 1;
      const i2 = i0 + stride;
      const i3 = i2 + 1;
      indices.push(i0, i1, i3, i0, i3, i2);
    }
  }
  return { verts, uvs, indices, origin: [0, 0] };
}

function build1DParam({ uuid, name, min = -1, max = 1, def = 0, axisPoints = [0, 0.5, 1], bindings = [] }) {
  return {
    uuid,
    name,
    is_vec2: false,
    min: [min, 0],
    max: [max, 1],
    defaults: [def, 0],
    axis_points: [axisPoints, [0]],
    merge_mode: 'Additive',
    bindings,
  };
}

function build2DParam({
  uuid,
  name,
  min = [-1, -1],
  max = [1, 1],
  def = [0, 0],
  axisPoints = [
    [0, 0.5, 1],
    [0, 0.5, 1],
  ],
  bindings = [],
}) {
  return {
    uuid,
    name,
    is_vec2: true,
    min,
    max,
    defaults: def,
    axis_points: axisPoints,
    merge_mode: 'Additive',
    bindings,
  };
}

function makeTransformBinding(nodeUuid, paramName, valuesMatrix, isSetMatrix, mode = 'Linear') {
  return {
    node: nodeUuid,
    param_name: paramName,
    values: valuesMatrix,
    isSet: isSetMatrix,
    interpolate_mode: mode,
  };
}

function make1DTransformBinding(nodeUuid, paramName, values1D, mode = 'Linear') {
  return makeTransformBinding(
    nodeUuid,
    paramName,
    values1D.map((v) => [v]),
    values1D.map(() => [true]),
    mode
  );
}

export function exportInochiModel(options) {
  const inputPath = path.resolve(options.inputPath);
  if (!fs.existsSync(inputPath)) {
    throw new Error(`Input LangRig file not found: ${inputPath}`);
  }
  const rig = JSON.parse(fs.readFileSync(inputPath, 'utf8'));
  const validation = validateLangRig(rig);
  if (!validation.ok) {
    throw new Error(`Invalid LangRig manifest: ${(validation.errors || []).join('; ')}`);
  }

  const rigDir = path.dirname(inputPath);
  const format = String(options.format || (String(options.outPath || '').toLowerCase().endsWith('.inp') ? 'inp' : 'inx')).toLowerCase();
  const ext = format === 'inp' ? '.inp' : '.inx';
  const modelId = sanitizeId(options.id || rig.meta?.id || path.basename(inputPath, '.l2rig.json'), 'langrig_model');
  const modelName = String(options.name || rig.meta?.name || modelId);

  let outFile = path.resolve(options.outPath || options.outDir || path.join(rigDir, `${modelId}${ext}`));
  if (
    (fs.existsSync(outFile) && fs.statSync(outFile).isDirectory()) ||
    (!outFile.toLowerCase().endsWith('.inx') && !outFile.toLowerCase().endsWith('.inp'))
  ) {
    fs.mkdirSync(outFile, { recursive: true });
    outFile = path.join(outFile, `${modelId}${ext}`);
  } else {
    fs.mkdirSync(path.dirname(outFile), { recursive: true });
  }

  // Load source PSD layers
  const psdRel = rig.sourcePsd || rig.assets?.sourcePsd || `${modelId}.psd`;
  const psdAbs = path.resolve(rigDir, psdRel);
  if (!fs.existsSync(psdAbs)) {
    throw new Error(`Source PSD not found: ${psdAbs}`);
  }
  const psdDoc = readPsdLayers(fs.readFileSync(psdAbs));
  const layerByName = new Map();
  for (const layer of psdDoc.layers) {
    if (layer.width > 0 && layer.height > 0 && layer.rgba) {
      layerByName.set(layer.name, layer);
    }
  }

  const canvasW = Number(rig.canvas?.width || psdDoc.width || 996);
  const canvasH = Number(rig.canvas?.height || psdDoc.height || 1328);
  const halfCW = canvasW * 0.5;
  const halfCH = canvasH * 0.5;

  const textures = [];
  const partUuidById = new Map();
  const usedUuids = new Set([1, 10, 20, 30, 40, 50]);
  const allocUuid = (key) => {
    let u = makeDeterministicUuid(key);
    while (usedUuids.has(u)) u = ((u + 1) & 0x7fffffff) || 100;
    usedUuids.add(u);
    return u;
  };

  // Pre-allocate UUIDs for all parts so masks (`clipBy`) can resolve target UUIDs in one pass
  const orderedParts = (rig.parts || [])
    .map((p, idx) => ({ p, idx }))
    .sort((a, b) => (a.p.zIndex ?? a.p.z ?? a.idx) - (b.p.zIndex ?? b.p.z ?? b.idx))
    .map((x) => x.p);
  for (const part of orderedParts) {
    partUuidById.set(part.id, allocUuid(`part:${part.id}`));
  }

  const headPivotX = (rig.anchors?.headPivot?.[0] ?? halfCW) - halfCW;
  const headPivotY = (rig.anchors?.headPivot?.[1] ?? canvasH * 0.34) - halfCH;
  const bodyPivotX = (rig.anchors?.bodyPivot?.[0] ?? rig.anchors?.bodyCenter?.[0] ?? halfCW) - halfCW;
  const bodyPivotY = (rig.anchors?.bodyPivot?.[1] ?? rig.anchors?.bodyCenter?.[1] ?? canvasH * 0.72) - halfCH;

  const bodyNodeUuid = 10;
  const headNodeUuid = 20;
  const hairGroupUuid = 30;
  const tailGroupUuid = 40;
  const eyesGroupUuid = 50;

  const bodyChildren = [];
  const headChildren = [];
  const hairChildren = [];
  const tailChildren = [];
  const eyeChildren = [];

  const exportedPartMeta = [];
  const syntheticPartUuids = [];
  const totalParts = orderedParts.length;
  let faceBaseUuid = null;
  let faceBaseZsort = 0;
  let faceBaseLayer = null;
  let hasExistingBlush = false;

  const HEAD_ATTACHED_ROLES = new Set([
    'FACE_BASE',
    'NOSE',
    'BROW',
    'HEAD_FIN',
    'MAID_HEADDRESS',
    'MOUTH_CAVITY',
    'MOUTH_CLOSED',
    'MOUTH_POUT',
    'MOUTH_TONGUE',
    'MOUTH_TONGUE_OUT',
    'EYE_SCLERA',
    'EYE_IRIS',
    'EYE_LASHES_UPPER',
    'EYE_LASHES_LOWER',
    'EYE_CREASE',
    'EYE_CLOSED',
    'EYE_HIGHLIGHT_MAIN',
    'EYE_HIGHLIGHT_SUB',
    'EYE_STARRY',
    'HAIR_BANGS',
    'HAIR_SIDE',
    'HAIR_BACK_STRAND',
    'BACK_HAIR_WARP',
    'AHOGE',
    'TWINTAIL',
  ]);

  const DEFAULT_HIDDEN_ROLES = new Set([
    'EYE_CLOSED',
    'EYE_STARRY',
    'MOUTH_CAVITY',
    'MOUTH_TONGUE',
    'MOUTH_POUT',
    'MOUTH_TONGUE_OUT',
    'MOUTH_TEETH',
  ]);
  const includeParams = options.includeParams !== false;

  for (let i = 0; i < totalParts; i++) {
    const part = orderedParts[i];
    const layerName = part.layer || part.psdLayer || part.id;
    const layer = layerByName.get(layerName) || layerByName.get(part.id);
    if (!layer) continue;

    // Tight crop relative to layer bounds
    const tight = cropRgbaTight(layer.rgba, layer.width, layer.height);
    if (!tight) continue;

    // Inochi2D stores premultiplied RGBA inside .inx/.inp textures and renders with
    // glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA) without premultiplying on load.
    const texIdx = textures.length;
    const premulRgba = premultiplyRgba(tight.rgba);
    const pngBuf = encodePngRgba(premulRgba, tight.width, tight.height);
    textures.push({ index: texIdx, encoding: INOCHI_TEX_PNG, data: pngBuf });

    // World center in Inochi2D center-origin Y-down coordinates
    const worldCx = (layer.left || 0) + tight.x + tight.width * 0.5 - halfCW;
    const worldCy = (layer.top || 0) + tight.y + tight.height * 0.5 - halfCH;

    const roleUpper = String(part.role || '').toUpperCase();
    const isTail = roleUpper === 'TAIL' || part.group === 'tail' || (/tail/i.test(part.id) && !/twintail/i.test(part.id));
    const isEye = roleUpper.startsWith('EYE_') || part.group === 'eyes';
    const isHair =
      roleUpper.startsWith('HAIR_') ||
      roleUpper === 'BACK_HAIR_WARP' ||
      roleUpper === 'AHOGE' ||
      roleUpper === 'TWINTAIL' ||
      part.group === 'hair';
    const isHead =
      !isTail &&
      (part.parent === 'head' ||
        isEye ||
        isHair ||
        HEAD_ATTACHED_ROLES.has(roleUpper) ||
        part.group === 'head' ||
        part.group === 'face' ||
        part.group === 'brows' ||
        part.group === 'mouth' ||
        /head_fin|cat_?ear|headdress|brow|mouth|nose|cheek|face/i.test(part.id));

    let groupOriginX = bodyPivotX;
    let groupOriginY = bodyPivotY;
    let targetBucket = bodyChildren;
    if (isTail) {
      groupOriginX = bodyPivotX;
      groupOriginY = bodyPivotY;
      targetBucket = tailChildren;
    } else if (isHair) {
      groupOriginX = headPivotX;
      groupOriginY = headPivotY;
      targetBucket = hairChildren;
    } else if (isEye) {
      groupOriginX = headPivotX;
      groupOriginY = headPivotY;
      targetBucket = eyeChildren;
    } else if (isHead) {
      groupOriginX = headPivotX;
      groupOriginY = headPivotY;
      targetBucket = headChildren;
    }

    const localX = round2(worldCx - groupOriginX);
    const localY = round2(worldCy - groupOriginY);

    // Inochi2D zsort: higher = behind, lower = in front
    const zsort = round2((totalParts - 1 - i) * 1.0);
    const blendMode = LANGRIG_TO_INOCHI_BLEND[part.blendMode || 'normal'] || 'Normal';
    const uuid = partUuidById.get(part.id);
    if (roleUpper === 'FACE_BASE' && faceBaseUuid === null) {
      faceBaseUuid = uuid;
      faceBaseZsort = zsort;
      faceBaseLayer = {
        left: (layer.left || 0) + tight.x,
        top: (layer.top || 0) + tight.y,
        width: tight.width,
        height: tight.height,
      };
    } else if (roleUpper === 'BLUSH') {
      hasExistingBlush = true;
    }

    const masks = [];
    if (part.clipBy && partUuidById.has(part.clipBy)) {
      masks.push({ source: partUuidById.get(part.clipBy), mode: 'Mask' });
    }

    const gridCols = /hair|tail|face|body|skirt|apron/i.test(part.role || part.id) ? 4 : 2;
    const gridRows = /hair|tail|face|body|skirt|apron/i.test(part.role || part.id) ? 4 : 2;

    const isStateHiddenRole = DEFAULT_HIDDEN_ROLES.has(roleUpper);
    const neutralAngleOp = part.angleOpacity ? evaluatePartAngleOpacity(part.angleOpacity, 0, 0) : 1;
    // Inochi2D multiplies `part.opacity * offsetOpacity`, so parameter-controlled
    // expression layers (like mouth_tongue_out) need base opacity 1.0 when params
    // are exported, while defaulting to offsetOpacity=0 via their parameter binding.
    const rawOpacity = clamp(Number(part.opacity ?? 1.0), 0, 1);
    let nodeOpacity = round2(rawOpacity);
    let nodeEnabled = part.visible !== false;
    if (includeParams) {
      if (isStateHiddenRole && nodeOpacity <= 0.001) {
        nodeOpacity = 1.0;
      }
    } else if (isStateHiddenRole || neutralAngleOp <= 0.01) {
      nodeEnabled = false;
    }

    const partNode = {
      uuid,
      name: part.id,
      type: 'Part',
      enabled: nodeEnabled,
      zsort,
      transform: {
        trans: [localX, localY, 0],
        rot: [0, 0, 0],
        scale: [1, 1],
      },
      lockToRoot: false,
      textures: [texIdx, INOCHI_NO_TEXTURE, INOCHI_NO_TEXTURE],
      blend_mode: blendMode,
      tint: [1, 1, 1],
      screenTint: [0, 0, 0],
      mask_threshold: 0.15,
      opacity: nodeOpacity,
      ...(masks.length > 0 ? { masks } : {}),
      mesh: buildGridMesh(tight.width, tight.height, gridCols, gridRows),
    };

    targetBucket.push(partNode);
    // Preserve FULL original LangRig part metadata for 100% lossless round-trip!
    exportedPartMeta.push({
      ...cloneJson(part),
      uuid,
      zIndex: part.zIndex ?? part.z ?? i,
      layer: part.id,
    });
  }

  // Synthesize a soft dual-cheek blush layer clipped to face_base when the model has no dedicated
  // BLUSH PSD layer (e.g. LangRig models where blush is rendered via the GLSL cheekBlush uniform).
  let syntheticBlushUuid = null;
  if (includeParams && !hasExistingBlush && faceBaseUuid !== null && faceBaseLayer) {
    const blushLayer = buildProceduralBlushLayer(rig, faceBaseLayer, canvasW, canvasH);
    const blushTight = cropRgbaTight(blushLayer.rgba, blushLayer.width, blushLayer.height);
    if (blushTight) {
      const blushTexIdx = textures.length;
      textures.push({
        index: blushTexIdx,
        encoding: INOCHI_TEX_PNG,
        data: encodePngRgba(premultiplyRgba(blushTight.rgba), blushTight.width, blushTight.height),
      });
      syntheticBlushUuid = allocUuid('part:blush_auto');
      syntheticPartUuids.push(syntheticBlushUuid);
      const blushWorldCx = blushLayer.left + blushTight.x + blushTight.width * 0.5 - halfCW;
      const blushWorldCy = blushLayer.top + blushTight.y + blushTight.height * 0.5 - halfCH;
      headChildren.push({
        uuid: syntheticBlushUuid,
        name: 'blush_auto',
        type: 'Part',
        enabled: true,
        zsort: round2(faceBaseZsort - 0.5),
        transform: {
          trans: [round2(blushWorldCx - headPivotX), round2(blushWorldCy - headPivotY), 0],
          rot: [0, 0, 0],
          scale: [1, 1],
        },
        lockToRoot: false,
        textures: [blushTexIdx, INOCHI_NO_TEXTURE, INOCHI_NO_TEXTURE],
        blend_mode: 'Normal',
        tint: [1, 1, 1],
        screenTint: [0, 0, 0],
        mask_threshold: 0.15,
        opacity: 1.0,
        masks: [{ source: faceBaseUuid, mode: 'Mask' }],
        mesh: buildGridMesh(blushTight.width, blushTight.height, 4, 2),
      });
    }
  }

  // Optional SimplePhysics nodes placed on parent (Head / Body) rather than inside the driven
  // Hair / Tail group so physics drivers never feed back into their own anchor.
  const includePhysics = options.includePhysics !== false;
  const hairParamUuid = allocUuid('param:Hair::Sway');
  const tailParamUuid = allocUuid('param:Tail::Sway');

  if (includePhysics && hairChildren.length > 0) {
    headChildren.push({
      uuid: allocUuid('phys:hair_sway'),
      name: 'Hair Physics',
      type: 'SimplePhysics',
      enabled: true,
      zsort: 0,
      transform: { trans: [0, 0, 0], rot: [0, 0, 0], scale: [1, 1] },
      lockToRoot: false,
      param: hairParamUuid,
      model_type: 'Pendulum',
      map_mode: 'AngleLength',
      gravity: 1.0,
      length: 120.0,
      frequency: 1.4,
      angle_damping: 0.45,
      length_damping: 0.5,
      output_scale: [1.0, 1.0],
      local_only: false,
    });
  }

  if (includePhysics && tailChildren.length > 0) {
    bodyChildren.push({
      uuid: allocUuid('phys:tail_sway'),
      name: 'Tail Physics',
      type: 'SimplePhysics',
      enabled: true,
      zsort: 0,
      transform: { trans: [0, 0, 0], rot: [0, 0, 0], scale: [1, 1] },
      lockToRoot: false,
      param: tailParamUuid,
      model_type: 'Pendulum',
      map_mode: 'AngleLength',
      gravity: 0.8,
      length: 160.0,
      frequency: 1.1,
      angle_damping: 0.38,
      length_damping: 0.45,
      output_scale: [1.0, 1.0],
      local_only: false,
    });
  }

  const headNode = {
    uuid: headNodeUuid,
    name: 'Head',
    type: 'Node',
    enabled: true,
    zsort: 0,
    transform: {
      trans: [round2(headPivotX - bodyPivotX), round2(headPivotY - bodyPivotY), 0],
      rot: [0, 0, 0],
      scale: [1, 1],
    },
    lockToRoot: false,
    children: [
      ...headChildren,
      ...(eyeChildren.length > 0
        ? [
            {
              uuid: eyesGroupUuid,
              name: 'Eyes',
              type: 'Node',
              enabled: true,
              zsort: 0,
              transform: { trans: [0, 0, 0], rot: [0, 0, 0], scale: [1, 1] },
              lockToRoot: false,
              children: eyeChildren,
            },
          ]
        : []),
      ...(hairChildren.length > 0
        ? [
            {
              uuid: hairGroupUuid,
              name: 'Hair',
              type: 'Node',
              enabled: true,
              zsort: 0,
              transform: { trans: [0, 0, 0], rot: [0, 0, 0], scale: [1, 1] },
              lockToRoot: false,
              children: hairChildren,
            },
          ]
        : []),
    ],
  };

  const bodyNode = {
    uuid: bodyNodeUuid,
    name: 'Body',
    type: 'Node',
    enabled: true,
    zsort: 0,
    transform: { trans: [round2(bodyPivotX), round2(bodyPivotY), 0], rot: [0, 0, 0], scale: [1, 1] },
    lockToRoot: false,
    children: [
      ...bodyChildren,
      ...(tailChildren.length > 0
        ? [
            {
              uuid: tailGroupUuid,
              name: 'Tail',
              type: 'Node',
              enabled: true,
              zsort: 0,
              transform: { trans: [0, 0, 0], rot: [0, 0, 0], scale: [1, 1] },
              lockToRoot: false,
              children: tailChildren,
            },
          ]
        : []),
      headNode,
    ],
  };

  const rootNode = {
    uuid: 1,
    name: 'Root',
    type: 'Node',
    enabled: true,
    zsort: 0,
    transform: { trans: [0, 0, 0], rot: [0, 0, 0], scale: [1, 1] },
    lockToRoot: false,
    children: [bodyNode],
  };

  // Standard Inochi2D parameter bindings, native animations, and Inochi Session tracking presets
  const params = [];
  const animations = {};
  const sessionTrackingBindings = [];
  const sessionAnimationControls = [];
  const paramMetaByName = new Map();

  const registerParam = (paramObj) => {
    params.push(paramObj);
    paramMetaByName.set(paramObj.name, {
      uuid: paramObj.uuid,
      name: paramObj.name,
      isVec2: Boolean(paramObj.is_vec2),
      min: paramObj.min,
      max: paramObj.max,
      defaults: paramObj.defaults,
    });
    return paramObj;
  };

  if (includeParams) {
    const k = rig.kinematics || DEFAULT_KINEMATICS;
    const headShiftX = round2((k.headYawShiftPx ?? 24) * 0.9);
    const headShiftY = round2((k.headPitchShiftPx ?? 18) * 0.9);
    const headRollRad = round2(((k.headRollMaxDeg ?? 18) * Math.PI) / 180);
    const bodyShiftX = round2((k.bodyYawShiftPx ?? 16) * 0.85);
    const bodyShiftY = round2((k.bodyPitchShiftPx ?? 10) * 0.65);
    const bodyRollRad = round2(((k.bodyRollMaxDeg ?? 8) * Math.PI) / 180);

    const isSet3x3 = [
      [true, true, true],
      [true, true, true],
      [true, true, true],
    ];

    const isLeftSide = (p) => /(?:^|_)l(?:$|_)/i.test(p.id) || String(p.side || '').toUpperCase() === 'L';
    const isRightSide = (p) => /(?:^|_)r(?:$|_)/i.test(p.id) || String(p.side || '').toUpperCase() === 'R';
    const partsByRole = (...roles) => {
      const set = new Set(roles);
      return exportedPartMeta.filter((p) => set.has(String(p.role || '').toUpperCase()));
    };

    const angleOpacityParts = exportedPartMeta.filter((p) => p.angleOpacity && typeof p.angleOpacity === 'object');
    const headAxisX = angleOpacityParts.length > 0 ? [0, 0.25, 0.4, 0.5, 0.6, 0.75, 1] : [0, 0.5, 1];
    const headAxisY = [0, 0.5, 1];
    const headIsSet = headAxisX.map(() => headAxisY.map(() => true));
    const makeHeadShiftMatrix = (sx, sy) => ({
      tx: headAxisX.map((ax) => {
        const v = round2((-1 + ax * 2) * sx);
        return headAxisY.map(() => v);
      }),
      ty: headAxisX.map(() => headAxisY.map((ay) => round2((1 - ay * 2) * sy))),
    });
    const headBaseShift = makeHeadShiftMatrix(headShiftX, headShiftY);
    const headBindings = [
      makeTransformBinding(headNodeUuid, 'transform.t.x', headBaseShift.tx, headIsSet),
      makeTransformBinding(headNodeUuid, 'transform.t.y', headBaseShift.ty, headIsSet),
    ];

    // 2.5D head-turn parallax across facial features, bangs, ears, and back hair
    const addHeadParallax = (uuids, xFactor, yFactor, scaleXEdge = 1.0) => {
      if (!uuids || uuids.length === 0) return;
      const mat = makeHeadShiftMatrix(headShiftX * xFactor, headShiftY * yFactor);
      const sxMat =
        Math.abs(scaleXEdge - 1.0) > 1e-3
          ? headAxisX.map((ax) => {
              const turn = Math.abs(-1 + ax * 2);
              const sx = round3(1 - (1 - scaleXEdge) * turn * turn);
              return headAxisY.map(() => sx);
            })
          : null;
      for (const u of uuids) {
        if (Math.abs(xFactor) > 1e-3) headBindings.push(makeTransformBinding(u, 'transform.t.x', mat.tx, headIsSet));
        if (Math.abs(yFactor) > 1e-3) headBindings.push(makeTransformBinding(u, 'transform.t.y', mat.ty, headIsSet));
        if (sxMat) headBindings.push(makeTransformBinding(u, 'transform.s.x', sxMat, headIsSet));
      }
    };

    const faceFeatureUuids = [
      ...(eyeChildren.length > 0 ? [eyesGroupUuid] : []),
      ...partsByRole('NOSE', 'BROW', 'MOUTH_CLOSED', 'MOUTH_CAVITY', 'MOUTH_TONGUE', 'MOUTH_POUT', 'MOUTH_TONGUE_OUT', 'MOUTH_TEETH', 'BLUSH').map((p) => p.uuid),
      ...(syntheticBlushUuid !== null ? [syntheticBlushUuid] : []),
    ];
    addHeadParallax(faceFeatureUuids, 0.36, 0.3);
    if (faceBaseUuid !== null) {
      addHeadParallax([faceBaseUuid], 0.0, 0.0, 0.95);
    }
    addHeadParallax(partsByRole('HAIR_BANGS', 'AHOGE', 'TWINTAIL').map((p) => p.uuid), 0.22, 0.16);
    addHeadParallax(partsByRole('HEAD_FIN', 'CAT_EAR', 'MAID_HEADDRESS').map((p) => p.uuid), -0.22, -0.16);
    addHeadParallax(partsByRole('BACK_HAIR_WARP', 'HAIR_BACK_STRAND').map((p) => p.uuid), -0.4, -0.18);

    for (const part of angleOpacityParts) {
      const opMatrix = headAxisX.map((ax) => {
        const angleXDeg = (-1 + ax * 2) * 30;
        return headAxisY.map((ay) => {
          const angleYDeg = (-1 + ay * 2) * 30;
          return round2(evaluatePartAngleOpacity(part.angleOpacity, angleXDeg, angleYDeg));
        });
      });
      headBindings.push(makeTransformBinding(part.uuid, 'opacity', opMatrix, headIsSet));
    }

    const headYawPitchParam = registerParam(
      build2DParam({
        uuid: allocUuid('param:Head::Yaw-Pitch'),
        name: 'Head:: Yaw-Pitch',
        axisPoints: [headAxisX, headAxisY],
        bindings: headBindings,
      })
    );
    const headRollParam = registerParam(
      build1DParam({
        uuid: allocUuid('param:Head::Roll'),
        name: 'Head:: Roll',
        bindings: [make1DTransformBinding(headNodeUuid, 'transform.r.z', [-headRollRad, 0, headRollRad])],
      })
    );
    const bodyYawPitchParam = registerParam(
      build2DParam({
        uuid: allocUuid('param:Body::Yaw-Pitch'),
        name: 'Body:: Yaw-Pitch',
        bindings: [
          makeTransformBinding(
            bodyNodeUuid,
            'transform.t.x',
            [
              [-bodyShiftX, -bodyShiftX, -bodyShiftX],
              [0, 0, 0],
              [bodyShiftX, bodyShiftX, bodyShiftX],
            ],
            isSet3x3
          ),
          makeTransformBinding(
            bodyNodeUuid,
            'transform.t.y',
            [
              [bodyShiftY, 0, -bodyShiftY],
              [bodyShiftY, 0, -bodyShiftY],
              [bodyShiftY, 0, -bodyShiftY],
            ],
            isSet3x3
          ),
        ],
      })
    );
    const bodyRollParam = registerParam(
      build1DParam({
        uuid: allocUuid('param:Body::Roll'),
        name: 'Body:: Roll',
        bindings: [make1DTransformBinding(bodyNodeUuid, 'transform.r.z', [-bodyRollRad, 0, bodyRollRad])],
      })
    );

    const armLUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'ARM_LIMB' && isLeftSide(p))
      .map((p) => p.uuid);
    const armRUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'ARM_LIMB' && isRightSide(p))
      .map((p) => p.uuid);

    const breathParam = registerParam(
      build1DParam({
        uuid: allocUuid('param:Body::Breath'),
        name: 'Body:: Breath',
        min: 0,
        max: 1,
        def: 0,
        axisPoints: [0, 1],
        bindings: [
          make1DTransformBinding(bodyNodeUuid, 'transform.t.y', [0, -6]),
          make1DTransformBinding(bodyNodeUuid, 'transform.s.y', [1.0, 1.012]),
          make1DTransformBinding(headNodeUuid, 'transform.t.y', [0, -3]),
          ...armLUuids.map((u) => make1DTransformBinding(u, 'transform.r.z', [0, -0.028])),
          ...armRUuids.map((u) => make1DTransformBinding(u, 'transform.r.z', [0, 0.028])),
        ],
      })
    );

    // Eye blink, smile, gaze, and starry expression bindings (strictly separating open vs closed vs starry)
    const OPEN_EYE_ROLES = new Set([
      'EYE_SCLERA',
      'EYE_IRIS',
      'EYE_PUPIL',
      'EYE_HIGHLIGHT_MAIN',
      'EYE_HIGHLIGHT_SUB',
      'EYE_LASHES_UPPER',
      'EYE_LASHES_LOWER',
      'EYE_GENERIC',
    ]);

    const eyeLOpenUuids = exportedPartMeta
      .filter((p) => OPEN_EYE_ROLES.has(String(p.role || '').toUpperCase()) && isLeftSide(p))
      .map((p) => p.uuid);
    const eyeROpenUuids = exportedPartMeta
      .filter((p) => OPEN_EYE_ROLES.has(String(p.role || '').toUpperCase()) && isRightSide(p))
      .map((p) => p.uuid);
    const eyeLClosedUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'EYE_CLOSED' && isLeftSide(p))
      .map((p) => p.uuid);
    const eyeRClosedUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'EYE_CLOSED' && isRightSide(p))
      .map((p) => p.uuid);
    const eyeLCreaseUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'EYE_CREASE' && isLeftSide(p))
      .map((p) => p.uuid);
    const eyeRCreaseUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'EYE_CREASE' && isRightSide(p))
      .map((p) => p.uuid);
    const eyeLLowerLashUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'EYE_LASHES_LOWER' && isLeftSide(p))
      .map((p) => p.uuid);
    const eyeRLowerLashUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'EYE_LASHES_LOWER' && isRightSide(p))
      .map((p) => p.uuid);
    const eyeLUpperLashUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'EYE_LASHES_UPPER' && isLeftSide(p))
      .map((p) => p.uuid);
    const eyeRUpperLashUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'EYE_LASHES_UPPER' && isRightSide(p))
      .map((p) => p.uuid);
    const eyeLInnerUuids = exportedPartMeta
      .filter((p) => {
        const r = String(p.role || '').toUpperCase();
        return (r === 'EYE_SCLERA' || r === 'EYE_IRIS' || r === 'EYE_PUPIL' || r === 'EYE_HIGHLIGHT_MAIN' || r === 'EYE_HIGHLIGHT_SUB') && isLeftSide(p);
      })
      .map((p) => p.uuid);
    const eyeRInnerUuids = exportedPartMeta
      .filter((p) => {
        const r = String(p.role || '').toUpperCase();
        return (r === 'EYE_SCLERA' || r === 'EYE_IRIS' || r === 'EYE_PUPIL' || r === 'EYE_HIGHLIGHT_MAIN' || r === 'EYE_HIGHLIGHT_SUB') && isRightSide(p);
      })
      .map((p) => p.uuid);
    const eyeLStarryUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'EYE_STARRY' && isLeftSide(p))
      .map((p) => p.uuid);
    const eyeRStarryUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'EYE_STARRY' && isRightSide(p))
      .map((p) => p.uuid);
    const eyeStarryUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'EYE_STARRY')
      .map((p) => p.uuid);
    const irisUuids = exportedPartMeta
      .filter((p) => {
        const r = String(p.role || '').toUpperCase();
        return r === 'EYE_IRIS' || r === 'EYE_PUPIL' || r === 'EYE_HIGHLIGHT_MAIN' || r === 'EYE_HIGHLIGHT_SUB' || r === 'EYE_STARRY';
      })
      .map((p) => p.uuid);

    const eyeLBlinkParam = registerParam(
      build1DParam({
        uuid: allocUuid('param:Eye::Left::Blink'),
        name: 'Eye:: Left:: Blink',
        min: 0,
        max: 1,
        def: 1,
        axisPoints: [0, 0.18, 1],
        bindings: [
          ...eyeLOpenUuids.flatMap((u) => [
            make1DTransformBinding(u, 'transform.s.y', [0.08, 0.28, 1.0]),
            make1DTransformBinding(u, 'opacity', [0.0, 1.0, 1.0]),
          ]),
          ...eyeLClosedUuids.map((u) => make1DTransformBinding(u, 'opacity', [1.0, 0.0, 0.0])),
          ...eyeLCreaseUuids.map((u) => make1DTransformBinding(u, 'opacity', [0.35, 1.0, 1.0])),
          ...eyeLStarryUuids.map((u) => make1DTransformBinding(u, 'opacity', [0.0, 1.0, 1.0])),
        ],
      })
    );
    const eyeRBlinkParam = registerParam(
      build1DParam({
        uuid: allocUuid('param:Eye::Right::Blink'),
        name: 'Eye:: Right:: Blink',
        min: 0,
        max: 1,
        def: 1,
        axisPoints: [0, 0.18, 1],
        bindings: [
          ...eyeROpenUuids.flatMap((u) => [
            make1DTransformBinding(u, 'transform.s.y', [0.08, 0.28, 1.0]),
            make1DTransformBinding(u, 'opacity', [0.0, 1.0, 1.0]),
          ]),
          ...eyeRClosedUuids.map((u) => make1DTransformBinding(u, 'opacity', [1.0, 0.0, 0.0])),
          ...eyeRCreaseUuids.map((u) => make1DTransformBinding(u, 'opacity', [0.35, 1.0, 1.0])),
          ...eyeRStarryUuids.map((u) => make1DTransformBinding(u, 'opacity', [0.0, 1.0, 1.0])),
        ],
      })
    );
    const eyeLSmileParam =
      eyeLOpenUuids.length > 0 || eyeLClosedUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Eye::Left::Smile'),
              name: 'Eye:: Left:: Smile',
              min: 0,
              max: 1,
              def: 0,
              axisPoints: [0, 1],
              bindings: [
                ...eyeLLowerLashUuids.flatMap((u) => [
                  make1DTransformBinding(u, 'transform.t.y', [0, -4.5]),
                  make1DTransformBinding(u, 'transform.s.y', [1.0, 1.25]),
                ]),
                ...eyeLUpperLashUuids.flatMap((u) => [
                  make1DTransformBinding(u, 'transform.t.y', [0, 1.8]),
                  make1DTransformBinding(u, 'transform.s.y', [1.0, 0.88]),
                ]),
                ...eyeLInnerUuids.map((u) => make1DTransformBinding(u, 'transform.s.y', [1.0, 0.88])),
                ...eyeLClosedUuids.map((u) => make1DTransformBinding(u, 'transform.t.y', [0, -2.5])),
              ],
            })
          )
        : null;
    const eyeRSmileParam =
      eyeROpenUuids.length > 0 || eyeRClosedUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Eye::Right::Smile'),
              name: 'Eye:: Right:: Smile',
              min: 0,
              max: 1,
              def: 0,
              axisPoints: [0, 1],
              bindings: [
                ...eyeRLowerLashUuids.flatMap((u) => [
                  make1DTransformBinding(u, 'transform.t.y', [0, -4.5]),
                  make1DTransformBinding(u, 'transform.s.y', [1.0, 1.25]),
                ]),
                ...eyeRUpperLashUuids.flatMap((u) => [
                  make1DTransformBinding(u, 'transform.t.y', [0, 1.8]),
                  make1DTransformBinding(u, 'transform.s.y', [1.0, 0.88]),
                ]),
                ...eyeRInnerUuids.map((u) => make1DTransformBinding(u, 'transform.s.y', [1.0, 0.88])),
                ...eyeRClosedUuids.map((u) => make1DTransformBinding(u, 'transform.t.y', [0, -2.5])),
              ],
            })
          )
        : null;
    const eyeGazeParam = registerParam(
      build2DParam({
        uuid: allocUuid('param:Eye::Gaze'),
        name: 'Eye:: Gaze',
        bindings: irisUuids.flatMap((u) => [
          makeTransformBinding(
            u,
            'transform.t.x',
            [
              [-7, -7, -7],
              [0, 0, 0],
              [7, 7, 7],
            ],
            isSet3x3
          ),
          makeTransformBinding(
            u,
            'transform.t.y',
            [
              [5, 0, -5],
              [5, 0, -5],
              [5, 0, -5],
            ],
            isSet3x3
          ),
        ]),
      })
    );

    const eyeStarryParam =
      eyeStarryUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Eye::Starry'),
              name: 'Eye:: Starry',
              min: 0,
              max: 1,
              def: 0,
              axisPoints: [0, 1],
              bindings: eyeStarryUuids.map((u) => make1DTransformBinding(u, 'opacity', [0.0, 1.0])),
            })
          )
        : null;

    // Mouth Open, Shape, X, Pout, and Tongue Out bindings (cross-fading closed vs open/pout/tongue)
    const mouthClosedUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'MOUTH_CLOSED')
      .map((p) => p.uuid);
    const mouthOpenUuids = exportedPartMeta
      .filter((p) => {
        const r = String(p.role || '').toUpperCase();
        return r === 'MOUTH_CAVITY' || r === 'MOUTH_TONGUE' || r === 'MOUTH_TEETH';
      })
      .map((p) => p.uuid);
    const mouthPoutUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'MOUTH_POUT')
      .map((p) => p.uuid);
    const mouthTongueOutUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'MOUTH_TONGUE_OUT')
      .map((p) => p.uuid);
    const allMouthUuids = [...mouthClosedUuids, ...mouthOpenUuids, ...mouthPoutUuids, ...mouthTongueOutUuids];

    const mouthOpenParam = registerParam(
      build1DParam({
        uuid: allocUuid('param:Mouth::Open'),
        name: 'Mouth:: Open',
        min: 0,
        max: 1,
        def: 0,
        axisPoints: [0, 0.12, 1],
        bindings: [
          ...mouthClosedUuids.map((u) => make1DTransformBinding(u, 'opacity', [1.0, 0.0, 0.0])),
          ...mouthOpenUuids.flatMap((u) => [
            make1DTransformBinding(u, 'opacity', [0.0, 1.0, 1.0]),
            make1DTransformBinding(u, 'transform.s.y', [0.18, 0.38, 1.08]),
          ]),
        ],
      })
    );

    const mouthShapeParam =
      mouthClosedUuids.length > 0 || mouthOpenUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Mouth::Shape'),
              name: 'Mouth:: Shape',
              min: -1,
              max: 1,
              def: 0,
              axisPoints: [0, 0.5, 1],
              bindings: [
                ...mouthClosedUuids.flatMap((u) => [
                  make1DTransformBinding(u, 'transform.s.x', [0.78, 1.0, 1.2]),
                  make1DTransformBinding(u, 'transform.t.y', [1.8, 0, -1.6]),
                ]),
                ...mouthOpenUuids.flatMap((u) => [
                  make1DTransformBinding(u, 'transform.s.x', [0.74, 1.0, 1.18]),
                  make1DTransformBinding(u, 'transform.t.y', [1.4, 0, -1.2]),
                ]),
              ],
            })
          )
        : null;

    const mouthXParam =
      allMouthUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Mouth::X'),
              name: 'Mouth:: X',
              min: -1,
              max: 1,
              def: 0,
              axisPoints: [0, 0.5, 1],
              bindings: allMouthUuids.map((u) => make1DTransformBinding(u, 'transform.t.x', [-5.5, 0, 5.5])),
            })
          )
        : null;

    const mouthPoutParam =
      mouthPoutUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Mouth::Pout'),
              name: 'Mouth:: Pout',
              min: 0,
              max: 1,
              def: 0,
              axisPoints: [0, 1],
              bindings: [
                ...mouthPoutUuids.map((u) => make1DTransformBinding(u, 'opacity', [0.0, 1.0])),
                ...mouthClosedUuids.map((u) => make1DTransformBinding(u, 'opacity', [1.0, 0.0])),
                ...mouthOpenUuids.map((u) => make1DTransformBinding(u, 'opacity', [1.0, 0.0])),
              ],
            })
          )
        : null;

    const mouthTongueParam =
      mouthTongueOutUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Mouth::Tongue'),
              name: 'Mouth:: Tongue',
              min: 0,
              max: 1,
              def: 0,
              axisPoints: [0, 1],
              bindings: [
                ...mouthTongueOutUuids.flatMap((u) => [
                  make1DTransformBinding(u, 'opacity', [0.0, 1.0]),
                  make1DTransformBinding(u, 'transform.t.y', [-3.0, 2.0]),
                ]),
                ...mouthClosedUuids.map((u) => make1DTransformBinding(u, 'opacity', [1.0, 0.0])),
              ],
            })
          )
        : null;

    const blushUuids = [
      ...partsByRole('BLUSH').map((p) => p.uuid),
      ...(syntheticBlushUuid !== null ? [syntheticBlushUuid] : []),
    ];
    const blushParam =
      blushUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Face::Blush'),
              name: 'Face:: Blush',
              min: 0,
              max: 1,
              def: 0,
              axisPoints: [0, 1],
              bindings: blushUuids.map((u) => make1DTransformBinding(u, 'opacity', [0.0, 0.88])),
            })
          )
        : null;

    const browLUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'BROW' && isLeftSide(p))
      .map((p) => p.uuid);
    const browRUuids = exportedPartMeta
      .filter((p) => String(p.role || '').toUpperCase() === 'BROW' && isRightSide(p))
      .map((p) => p.uuid);
    const browLYParam =
      browLUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Brow::Left::Y'),
              name: 'Brow:: Left:: Y',
              bindings: browLUuids.map((u) => make1DTransformBinding(u, 'transform.t.y', [8, 0, -8])),
            })
          )
        : null;
    const browRYParam =
      browRUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Brow::Right::Y'),
              name: 'Brow:: Right:: Y',
              bindings: browRUuids.map((u) => make1DTransformBinding(u, 'transform.t.y', [8, 0, -8])),
            })
          )
        : null;
    const browLAngleParam =
      browLUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Brow::Left::Angle'),
              name: 'Brow:: Left:: Angle',
              bindings: browLUuids.map((u) => make1DTransformBinding(u, 'transform.r.z', [-0.22, 0, 0.22])),
            })
          )
        : null;
    const browRAngleParam =
      browRUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Brow::Right::Angle'),
              name: 'Brow:: Right:: Angle',
              bindings: browRUuids.map((u) => make1DTransformBinding(u, 'transform.r.z', [0.22, 0, -0.22])),
            })
          )
        : null;

    const earLUuids = exportedPartMeta
      .filter((p) => (String(p.role || '').toUpperCase() === 'HEAD_FIN' || String(p.role || '').toUpperCase() === 'CAT_EAR' || /ear_|head_fin/i.test(p.id)) && isLeftSide(p))
      .map((p) => p.uuid);
    const earRUuids = exportedPartMeta
      .filter((p) => (String(p.role || '').toUpperCase() === 'HEAD_FIN' || String(p.role || '').toUpperCase() === 'CAT_EAR' || /ear_|head_fin/i.test(p.id)) && isRightSide(p))
      .map((p) => p.uuid);
    const earLParam =
      earLUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Ear::Left'),
              name: 'Ear:: Left',
              bindings: earLUuids.flatMap((u) => [
                make1DTransformBinding(u, 'transform.r.z', [-0.26, 0, 0.22]),
                make1DTransformBinding(u, 'transform.t.y', [8, 0, -4]),
              ]),
            })
          )
        : null;
    const earRParam =
      earRUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Ear::Right'),
              name: 'Ear:: Right',
              bindings: earRUuids.flatMap((u) => [
                make1DTransformBinding(u, 'transform.r.z', [0.26, 0, -0.22]),
                make1DTransformBinding(u, 'transform.t.y', [8, 0, -4]),
              ]),
            })
          )
        : null;

    const armLParam =
      armLUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Arm::Left'),
              name: 'Arm:: Left',
              bindings: armLUuids.map((u) => make1DTransformBinding(u, 'transform.r.z', [-0.18, 0, 0.18])),
            })
          )
        : null;
    const armRParam =
      armRUuids.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Arm::Right'),
              name: 'Arm:: Right',
              bindings: armRUuids.map((u) => make1DTransformBinding(u, 'transform.r.z', [0.18, 0, -0.18])),
            })
          )
        : null;

    const tailPosParam =
      tailChildren.length > 0
        ? registerParam(
            build1DParam({
              uuid: allocUuid('param:Tail::Pos'),
              name: 'Tail:: Pos',
              bindings: [make1DTransformBinding(tailGroupUuid, 'transform.r.z', [-0.34, 0, 0.34])],
            })
          )
        : null;
    if (tailChildren.length > 0) {
      registerParam(
        build1DParam({
          uuid: allocUuid('param:Tail::Side'),
          name: 'Tail:: Side',
          min: -1,
          max: 1,
          def: 1,
          axisPoints: [0, 0.5, 1],
          bindings: [make1DTransformBinding(tailGroupUuid, 'transform.s.x', [-1, 1, 1])],
        })
      );
    }

    if (hairChildren.length > 0) {
      registerParam(
        build1DParam({
          uuid: hairParamUuid,
          name: 'Hair:: Sway',
          bindings: [make1DTransformBinding(hairGroupUuid, 'transform.r.z', [-0.14, 0, 0.14])],
        })
      );
    }
    if (tailChildren.length > 0) {
      registerParam(
        build1DParam({
          uuid: tailParamUuid,
          name: 'Tail:: Sway',
          bindings: [make1DTransformBinding(tailGroupUuid, 'transform.r.z', [-0.28, 0, 0.28])],
        })
      );
    }

    // -----------------------------------------------------------------------
    // Native Inochi2D Animations (Idle + Actions + Expressions)
    // Always use merge_mode: "Forced" to avoid inochi2d v0.8.x Combinator.add vec2 bug.
    // -----------------------------------------------------------------------
    const makeAnimLane = (paramObj, targetAxis, keyframes, interpolation = 'Linear') => ({
      interpolation,
      uuid: paramObj.uuid,
      target: targetAxis,
      merge_mode: 'Forced',
      keyframes: keyframes.map(([frame, value, tension = 0.5]) => ({
        frame: Math.round(frame),
        value: round3(clamp(value, paramObj.min[targetAxis], paramObj.max[targetAxis])),
        tension,
      })),
    });

    // 1. Idle (6.0s smooth breathing + alive arm/ear/tail sway; never touches tracked Head/Eye/Mouth)
    const idleLanes = [];
    const breathFrames = [];
    for (let f = 0; f <= 360; f += 30) {
      const s = 0.5 - 0.5 * Math.cos((2 * Math.PI * f) / 360);
      breathFrames.push([f, s]);
    }
    idleLanes.push(makeAnimLane(breathParam, 0, breathFrames));
    if (armLParam) idleLanes.push(makeAnimLane(armLParam, 0, [[0, 0], [90, 0.14], [180, 0], [270, -0.06], [360, 0]]));
    if (armRParam) idleLanes.push(makeAnimLane(armRParam, 0, [[0, 0], [90, 0.14], [180, 0], [270, -0.06], [360, 0]]));
    if (tailPosParam) idleLanes.push(makeAnimLane(tailPosParam, 0, [[0, 0], [90, 0.36], [180, 0], [270, -0.36], [360, 0]]));
    if (earLParam) idleLanes.push(makeAnimLane(earLParam, 0, [[0, 0], [120, 0.1], [240, -0.04], [360, 0]]));
    if (earRParam) idleLanes.push(makeAnimLane(earRParam, 0, [[0, 0], [150, 0.09], [270, -0.04], [360, 0]]));
    animations.Idle = {
      timestep: 0.0166667,
      additive: false,
      animationWeight: 1.0,
      length: 360,
      leadIn: -1,
      leadOut: -1,
      lanes: idleLanes,
    };
    sessionAnimationControls.push({
      name: 'Idle',
      loop: true,
      triggerType: 'Event',
      playEvent: 3, // TriggerEvent.Load (1) | TriggerEvent.Idle (2) -> auto-plays on load
      stopEvent: 0,
      fullStopEvent: 0,
    });

    // 2. Auto Blink (4.0s natural blink loop; opt-in when no face tracker is connected)
    animations['Auto Blink'] = {
      timestep: 0.0166667,
      additive: false,
      animationWeight: 1.0,
      length: 240,
      leadIn: -1,
      leadOut: -1,
      lanes: [
        makeAnimLane(eyeLBlinkParam, 0, [[0, 1], [192, 1], [198, 0], [202, 0], [210, 1], [240, 1]]),
        makeAnimLane(eyeRBlinkParam, 0, [[0, 1], [192, 1], [198, 0], [202, 0], [210, 1], [240, 1]]),
      ],
    };
    sessionAnimationControls.push({ name: 'Auto Blink', loop: true, triggerType: 'None' });

    // 3. One-shot Actions: Ear Twitch & Tail Wag
    if (earLParam || earRParam) {
      const earLanes = [];
      if (earLParam) earLanes.push(makeAnimLane(earLParam, 0, [[0, 0], [6, 0.8], [14, -0.55], [22, 0.45], [32, -0.2], [44, 0]]));
      if (earRParam) earLanes.push(makeAnimLane(earRParam, 0, [[0, 0], [8, -0.25], [18, 0.7], [28, -0.4], [38, 0.2], [48, 0]]));
      animations['Ear Twitch'] = {
        timestep: 0.0166667,
        additive: false,
        animationWeight: 1.0,
        length: 48,
        leadIn: -1,
        leadOut: -1,
        lanes: earLanes,
      };
      sessionAnimationControls.push({ name: 'Ear Twitch', loop: false, triggerType: 'None' });
    }
    if (tailPosParam) {
      animations['Tail Wag'] = {
        timestep: 0.0166667,
        additive: false,
        animationWeight: 1.0,
        length: 90,
        leadIn: -1,
        leadOut: -1,
        lanes: [
          makeAnimLane(tailPosParam, 0, [[0, 0], [12, 0.85], [28, -0.85], [44, 0.85], [60, -0.85], [75, 0.4], [90, 0]]),
        ],
      };
      sessionAnimationControls.push({ name: 'Tail Wag', loop: false, triggerType: 'None' });
    }

    // 4. Expression Toggle Animations from rig.expressions (with smooth leadIn=8 / leadOut=52 fade)
    const langRigToInochiParam = {
      ParamEyeLOpen: eyeLBlinkParam,
      ParamEyeROpen: eyeRBlinkParam,
      ParamEyeLSmile: eyeLSmileParam,
      ParamEyeRSmile: eyeRSmileParam,
      ParamEyeStarry: eyeStarryParam,
      ParamBrowLY: browLYParam,
      ParamBrowRY: browRYParam,
      ParamBrowLAngle: browLAngleParam,
      ParamBrowRAngle: browRAngleParam,
      ParamMouthOpenY: mouthOpenParam,
      ParamMouthForm: mouthShapeParam,
      ParamMouthPucker: mouthPoutParam,
      ParamMouthX: mouthXParam,
      ParamMouthTongueOut: mouthTongueParam,
      ParamCheek: blushParam,
      ParamEarL: earLParam,
      ParamEarR: earRParam,
      ParamTailPos: tailPosParam,
    };

    const sourceExpressions =
      Array.isArray(rig.expressions) && rig.expressions.length > 0 ? rig.expressions : DEFAULT_EXPRESSIONS;
    let hasTongueExpression = false;

    const addExpressionAnim = (rawLabel, rawParamMap) => {
      const lanes = [];
      const seenUuids = new Set();
      for (const [lrKey, rawVal] of Object.entries(rawParamMap || {})) {
        const target = langRigToInochiParam[lrKey];
        if (!target || seenUuids.has(target.uuid)) continue;
        const numVal = typeof rawVal === 'number' ? rawVal : typeof rawVal?.value === 'number' ? rawVal.value : null;
        if (numVal === null || !Number.isFinite(numVal)) continue;
        const clampedVal = clamp(numVal, target.min[0], target.max[0]);
        const defVal = target.defaults[0];
        if (Math.abs(clampedVal - defVal) < 0.02) continue;
        seenUuids.add(target.uuid);
        if (lrKey === 'ParamMouthTongueOut' && clampedVal > 0.3) hasTongueExpression = true;
        lanes.push(
          makeAnimLane(target, 0, [
            [0, defVal],
            [8, clampedVal],
            [52, clampedVal],
            [60, defVal],
          ])
        );
      }
      if (lanes.length === 0) return;
      const animName = `Expr: ${String(rawLabel || 'Expression').trim()}`;
      if (animations[animName]) return;
      animations[animName] = {
        timestep: 0.0166667,
        additive: false,
        animationWeight: 1.0,
        length: 60,
        leadIn: 8,
        leadOut: 52,
        lanes,
      };
      sessionAnimationControls.push({ name: animName, loop: true, triggerType: 'None' });
    };

    for (const ex of sourceExpressions) {
      if (!ex || ex.id === 'default') continue;
      addExpressionAnim(ex.name || ex.id, ex.params || {});
    }
    if (!hasTongueExpression && mouthTongueParam) {
      addExpressionAnim('Tongue Out', {
        ParamEyeLOpen: 0.94,
        ParamEyeROpen: 0.0,
        ParamEyeLSmile: 0.45,
        ParamEyeRSmile: 0.85,
        ParamMouthOpenY: 0.65,
        ParamMouthTongueOut: 1.0,
        ParamCheek: 0.68,
      });
    }

    // -----------------------------------------------------------------------
    // Inochi Session v0.8.7 Pre-Wired Tracking Bindings (universal facetrack-d names)
    // Compatible with VTube Studio iOS/Android, OpenSeeFace, iFacialMocap, MeowFace, VMC.
    // -----------------------------------------------------------------------
    const sourceDisplayFor = (sourceName, sourceType) => {
      switch (sourceType) {
        case 'BonePosX': return `${sourceName} (X)`;
        case 'BonePosY': return `${sourceName} (Y)`;
        case 'BonePosZ': return `${sourceName} (Z)`;
        case 'BoneRotRoll': return `${sourceName} (Roll)`;
        case 'BoneRotPitch': return `${sourceName} (Pitch)`;
        case 'BoneRotYaw': return `${sourceName} (Yaw)`;
        default: return sourceName;
      }
    };
    const addTrackingBinding = (paramObj, axis, sourceName, sourceType, inRange, outRange, dampenLevel = 2, inverse = false) => {
      if (!paramObj) return;
      const bindingName = paramObj.is_vec2 ? `${paramObj.name} (${axis === 0 ? 'X' : 'Y'})` : paramObj.name;
      sessionTrackingBindings.push({
        name: bindingName,
        sourceName,
        sourceDisplayName: sourceDisplayFor(sourceName, sourceType),
        sourceType,
        bindingType: 'RatioBinding',
        param: paramObj.uuid,
        axis,
        dampenLevel,
        inverse,
        inRange,
        outRange,
      });
    };

    addTrackingBinding(headYawPitchParam, 0, 'Head', 'BoneRotYaw', [-30, 30], [-1, 1], 3, false);
    addTrackingBinding(headYawPitchParam, 1, 'Head', 'BoneRotPitch', [-25, 25], [-1, 1], 3, false);
    addTrackingBinding(headRollParam, 0, 'Head', 'BoneRotRoll', [-30, 30], [-1, 1], 3, false);
    addTrackingBinding(bodyYawPitchParam, 0, 'Head', 'BoneRotYaw', [-35, 35], [-1, 1], 5, false);
    addTrackingBinding(bodyYawPitchParam, 1, 'Head', 'BoneRotPitch', [-30, 30], [-1, 1], 5, false);
    addTrackingBinding(bodyRollParam, 0, 'Head', 'BoneRotRoll', [-35, 35], [-1, 1], 5, false);
    addTrackingBinding(eyeLBlinkParam, 0, 'ftEyeBlinkLeft', 'Blendshape', [0, 1], [0, 1], 1, true);
    addTrackingBinding(eyeRBlinkParam, 0, 'ftEyeBlinkRight', 'Blendshape', [0, 1], [0, 1], 1, true);
    addTrackingBinding(eyeLSmileParam, 0, 'MouthSmileLeft', 'Blendshape', [0.25, 0.9], [0, 1], 3, false);
    addTrackingBinding(eyeRSmileParam, 0, 'MouthSmileRight', 'Blendshape', [0.25, 0.9], [0, 1], 3, false);
    addTrackingBinding(eyeGazeParam, 0, 'ftEyeXLeft', 'Blendshape', [-1, 1], [-1, 1], 2, false);
    addTrackingBinding(eyeGazeParam, 1, 'ftEyeYLeft', 'Blendshape', [-1, 1], [-1, 1], 2, false);
    addTrackingBinding(mouthOpenParam, 0, 'ftMouthOpen', 'Blendshape', [0, 1], [0, 1], 1, false);
    addTrackingBinding(mouthShapeParam, 0, 'ftMouthEmotion', 'Blendshape', [-1, 1], [-1, 1], 2, false);
    addTrackingBinding(mouthXParam, 0, 'ftMouthX', 'Blendshape', [-1, 1], [-1, 1], 2, false);
    addTrackingBinding(mouthPoutParam, 0, 'MouthPucker', 'Blendshape', [0.2, 0.95], [0, 1], 2, false);
    addTrackingBinding(mouthTongueParam, 0, 'TongueOut', 'Blendshape', [0.15, 0.9], [0, 1], 2, false);
    addTrackingBinding(browLYParam, 0, 'BrowInnerUp', 'Blendshape', [0, 1], [-0.3, 1], 3, false);
    addTrackingBinding(browRYParam, 0, 'BrowInnerUp', 'Blendshape', [0, 1], [-0.3, 1], 3, false);
    addTrackingBinding(blushParam, 0, 'MouthSmileLeft', 'Blendshape', [0.5, 1.0], [0, 0.75], 6, false);
  }

  const puppet = {
    meta: {
      name: modelName,
      version: String(rig.meta?.version || '1.0.0'),
      rigger: String(options.author || 'QiTide LangRig Studio'),
      artist: String(options.author || 'QiTide LangRig Studio'),
      rights: {
        allowedUsers: 'OnlyAuthor',
        allowViolence: false,
        allowSexual: false,
        allowCommercial: false,
        allowRedistribution: 'Prohibited',
        allowModification: 'AllowPersonal',
        requireAttribution: true,
      },
      copyright: '',
      licenseURL: '',
      contact: '',
      reference: 'Exported via QiTide LangRig Studio (Open Inochi2D Codec)',
      thumbnailId: 4294967295,
      preservePixels: false,
    },
    physics: {
      pixelsPerMeter: 1000,
      gravity: 9.8,
    },
    nodes: rootNode,
    param: params,
    automation: [],
    animations,
  };

  const extensions = {};
  if (includeParams && sessionTrackingBindings.length > 0) {
    extensions['com.inochi2d.inochi-session.bindings'] = sessionTrackingBindings;
  }
  if (includeParams && sessionAnimationControls.length > 0) {
    extensions['com.inochi2d.inochi-session.animations'] = sessionAnimationControls;
  }
  if (options.includeExtMeta !== false) {
    let head9AxisData = rig.head9Axis ? cloneJson(rig.head9Axis) : null;
    if (!head9AxisData && typeof rig.head9AxisRef === 'string' && rig.head9AxisRef.trim()) {
      const h9Path = path.resolve(rigDir, rig.head9AxisRef.trim());
      if (fs.existsSync(h9Path)) {
        try {
          head9AxisData = JSON.parse(fs.readFileSync(h9Path, 'utf8'));
        } catch {
          head9AxisData = null;
        }
      }
    }
    extensions['com.langcore.langrig'] = {
      format: 'langcore-rig',
      version: '1.0.0',
      id: modelId,
      modelName,
      meta: rig.meta ? cloneJson(rig.meta) : {},
      canvas: { width: canvasW, height: canvasH },
      anchors: rig.anchors ? cloneJson(rig.anchors) : {},
      render: rig.render ? cloneJson(rig.render) : undefined,
      kinematics: rig.kinematics ? cloneJson(rig.kinematics) : cloneJson(DEFAULT_KINEMATICS),
      physics: rig.physics ? cloneJson(rig.physics) : cloneJson(DEFAULT_PHYSICS_SPEC),
      parameters: Array.isArray(rig.parameters) ? cloneJson(rig.parameters) : undefined,
      expressions: Array.isArray(rig.expressions) ? cloneJson(rig.expressions) : [],
      tracking: rig.tracking ? cloneJson(rig.tracking) : undefined,
      ...(head9AxisData ? { head9Axis: head9AxisData } : {}),
      ...(syntheticPartUuids.length > 0 ? { syntheticPartUuids } : {}),
      parts: exportedPartMeta,
    };
  }

  const outBuf = writeInochiBuffer({ puppet, textures, extensions });
  fs.writeFileSync(outFile, outBuf);

  return {
    ok: true,
    format: format === 'inp' ? 'inp' : 'inx',
    modelId,
    modelName,
    outPath: outFile,
    bytes: outBuf.length,
    canvas: { width: canvasW, height: canvasH },
    partCount: exportedPartMeta.length,
    textureCount: textures.length,
    paramCount: params.length,
    animationCount: Object.keys(animations).length,
    trackingBindingCount: sessionTrackingBindings.length,
    hasExtMeta: options.includeExtMeta !== false,
  };
}

// ---------------------------------------------------------------------------
// 5. Import: Inochi2D (.inx / .inp) -> LangRig v1 (.psd + .l2rig.json)
// ---------------------------------------------------------------------------

function flattenInochiNodes(rootNode) {
  const parts = [];
  const physicsNodes = [];
  const nodeNameByUuid = new Map();

  function walk(node, parentX, parentY, parentSx, parentSy, parentRot, parentZ, groupTrail, parentEnabled) {
    if (!node || typeof node !== 'object') return;
    if (node.uuid !== undefined) nodeNameByUuid.set(node.uuid, String(node.name || `node_${node.uuid}`));

    const enabled = parentEnabled && node.enabled !== false;
    const t = node.transform || {};
    const trans = Array.isArray(t.trans) ? t.trans : [0, 0, 0];
    const rot = Array.isArray(t.rot) ? t.rot : [0, 0, 0];
    const scale = Array.isArray(t.scale) ? t.scale : [1, 1];
    const lock = node.lockToRoot === true;

    const baseX = lock ? 0 : parentX;
    const baseY = lock ? 0 : parentY;
    const baseSx = lock ? 1 : parentSx;
    const baseSy = lock ? 1 : parentSy;
    const baseRot = lock ? 0 : parentRot;

    const lx = Number(trans[0] || 0) * baseSx;
    const ly = Number(trans[1] || 0) * baseSy;
    const cos = Math.cos(baseRot);
    const sin = Math.sin(baseRot);
    const wx = baseX + (lx * cos - ly * sin);
    const wy = baseY + (lx * sin + ly * cos);
    const wsx = baseSx * Number(scale[0] ?? 1);
    const wsy = baseSy * Number(scale[1] ?? 1);
    const wrot = baseRot + Number(rot[2] || 0);
    const wz = parentZ + Number(node.zsort || 0);

    const nType = String(node.type || 'Node');
    if (nType === 'Part' || nType === 'Mask') {
      const texSlots = Array.isArray(node.textures) ? node.textures : [];
      const albedoIdx = typeof texSlots[0] === 'number' ? texSlots[0] : INOCHI_NO_TEXTURE;
      if (albedoIdx >= 0 && albedoIdx < INOCHI_NO_TEXTURE) {
        parts.push({
          uuid: node.uuid,
          name: String(node.name || `part_${parts.length}`),
          type: nType,
          enabled,
          albedoIdx,
          wx,
          wy,
          wsx,
          wsy,
          wrot,
          wz,
          opacity: clamp(Number(node.opacity ?? 1.0), 0, 1),
          blendMode: INOCHI_TO_LANGRIG_BLEND[node.blend_mode] || 'normal',
          masks: Array.isArray(node.masks) ? node.masks : [],
          mesh: node.mesh || null,
          groupPath: groupTrail.join('/'),
        });
      }
    } else if (nType === 'SimplePhysics') {
      physicsNodes.push({
        uuid: node.uuid,
        name: String(node.name || 'SimplePhysics'),
        gravity: Number(node.gravity ?? 1.0),
        length: Number(node.length ?? 100.0),
        frequency: Number(node.frequency ?? 1.2),
        angleDamping: Number(node.angle_damping ?? 0.5),
        lengthDamping: Number(node.length_damping ?? 0.5),
      });
    }

    const nextTrail =
      nType === 'Node' || nType === 'Composite' || nType === 'MeshGroup'
        ? [...groupTrail, String(node.name || '')].filter((s) => s && s !== 'Root')
        : groupTrail;

    if (Array.isArray(node.children)) {
      for (const child of node.children) {
        walk(child, wx, wy, wsx, wsy, wrot, wz, nextTrail, enabled);
      }
    }
  }

  walk(rootNode, 0, 0, 1, 1, 0, 0, [], true);
  return { parts, physicsNodes, nodeNameByUuid };
}

export function importInochiModel(options) {
  const inputPath = path.resolve(options.inputPath);
  if (!fs.existsSync(inputPath)) {
    throw new Error(`Inochi2D file not found: ${inputPath}`);
  }
  const buf = fs.readFileSync(inputPath);
  const parsed = parseInochiBuffer(buf);
  const { puppet, textures, extensions } = parsed;
  const langRigExt = extensions['com.langcore.langrig'] || null;

  const modelId = sanitizeId(options.id || langRigExt?.id || puppet.meta?.name || path.basename(inputPath, path.extname(inputPath)), 'inochi_model');
  const modelName = String(options.name || langRigExt?.modelName || puppet.meta?.name || modelId);
  const outDir = path.resolve(options.outDir || path.join(path.dirname(inputPath), `${modelId}_langrig`));
  fs.mkdirSync(outDir, { recursive: true });

  const warnings = [];

  // Decode all embedded textures (PNG=0, TGA=1, BC7=2)
  const decodedTextures = new Map();
  for (const tex of textures) {
    try {
      if (tex.encoding === INOCHI_TEX_PNG) {
        decodedTextures.set(tex.index, decodePngRgba(tex.data));
      } else if (tex.encoding === INOCHI_TEX_TGA) {
        decodedTextures.set(tex.index, decodeTgaRgba(tex.data));
      } else {
        warnings.push(`Texture #${tex.index} uses unsupported encoding=${tex.encoding} (e.g. BC7); skipped.`);
      }
    } catch (err) {
      warnings.push(`Failed to decode texture #${tex.index}: ${err.message}`);
    }
  }

  const { parts: rawParts, physicsNodes } = flattenInochiNodes(puppet.nodes);
  if (rawParts.length === 0) {
    throw new Error('Inochi2D file contains zero renderable Part nodes with valid textures.');
  }

  // Sort back-to-front: Inochi2D higher zsort = further back, lower zsort = front
  rawParts.sort((a, b) => b.wz - a.wz);

  // Compute world bounding box across all parts
  let minX = Infinity;
  let minY = Infinity;
  let maxX = -Infinity;
  let maxY = -Infinity;
  const validParts = [];

  const syntheticUuids = new Set(
    Array.isArray(langRigExt?.syntheticPartUuids) ? langRigExt.syntheticPartUuids : []
  );

  for (const p of rawParts) {
    if (syntheticUuids.has(p.uuid)) continue;
    const tex = decodedTextures.get(p.albedoIdx);
    if (!tex) continue;
    const hw = tex.width * 0.5 * Math.abs(p.wsx || 1);
    const hh = tex.height * 0.5 * Math.abs(p.wsy || 1);
    const diag = Math.hypot(hw, hh);
    const useHalfW = Math.abs(p.wrot) > 1e-3 ? diag : hw;
    const useHalfH = Math.abs(p.wrot) > 1e-3 ? diag : hh;
    minX = Math.min(minX, p.wx - useHalfW);
    minY = Math.min(minY, p.wy - useHalfH);
    maxX = Math.max(maxX, p.wx + useHalfW);
    maxY = Math.max(maxY, p.wy + useHalfH);
    validParts.push({ ...p, tex });
  }

  if (validParts.length === 0) {
    throw new Error('No decodable textures found for Inochi2D Part nodes.');
  }

  const worldW = Math.max(64, maxX - minX);
  const worldH = Math.max(64, maxY - minY);
  const padRatio = 0.04;
  let scale = 1.0;
  let canvasW;
  let canvasH;
  let originShiftX;
  let originShiftY;

  const hasExactExtCanvas =
    Boolean(langRigExt?.canvas?.width && langRigExt?.canvas?.height) &&
    (!options.height || Number(options.height) === Math.round(langRigExt.canvas.height));

  if (hasExactExtCanvas) {
    canvasW = Math.round(langRigExt.canvas.width);
    canvasH = Math.round(langRigExt.canvas.height);
    originShiftX = canvasW * 0.5;
    originShiftY = canvasH * 0.5;
  } else {
    const targetH = options.nativeCanvas ? Math.round(worldH * (1 + padRatio * 2)) : Math.max(512, Number(options.height || 1328));
    scale = (targetH * (1 - padRatio * 2)) / worldH;
    canvasH = targetH;
    canvasW = Math.max(256, Math.round(worldW * scale + targetH * padRatio * 2));
    // Align to even dimensions
    canvasW += canvasW % 2;
    canvasH += canvasH % 2;
    originShiftX = canvasW * 0.5 - (minX + maxX) * 0.5 * scale;
    originShiftY = canvasH * 0.5 - (minY + maxY) * 0.5 * scale;
  }

  const extPartById = new Map();
  const extPartByUuid = new Map();
  if (Array.isArray(langRigExt?.parts)) {
    for (const ep of langRigExt.parts) {
      if (ep?.id) extPartById.set(ep.id, ep);
      if (ep?.uuid !== undefined) extPartByUuid.set(ep.uuid, ep);
    }
  }

  const psdLayers = [];
  const rigParts = [];
  const usedIds = new Set();
  const idByUuid = new Map();

  // First pass: assign clean unique LangRig IDs (preserving _L / _R casing!)
  for (let i = 0; i < validParts.length; i++) {
    const p = validParts[i];
    const extMeta = extPartByUuid.get(p.uuid) || extPartById.get(p.name) || null;
    const rawId = extMeta?.id || p.name;
    const baseId = sanitizePartIdPreserveCase(rawId, `part_${i}`);
    let id = baseId;
    let suffix = 2;
    while (usedIds.has(id)) {
      id = `${baseId}_${suffix++}`;
    }
    usedIds.add(id);
    p.cleanId = id;
    if (p.uuid !== undefined) idByUuid.set(p.uuid, id);
  }

  // Second pass: rasterize each part onto canvas-aligned tight RGBA layer & construct LangRig part entry
  for (let i = 0; i < validParts.length; i++) {
    const p = validParts[i];
    const cx = originShiftX + p.wx * scale;
    const cy = originShiftY + p.wy * scale;
    const sx = (p.wsx || 1) * scale;
    const sy = (p.wsy || 1) * scale;

    const fullRgba = new Uint8Array(canvasW * canvasH * 4);
    blitTransformedRgba(fullRgba, canvasW, canvasH, p.tex.rgba, p.tex.width, p.tex.height, cx, cy, sx, sy, p.wrot);
    const tight = cropRgbaTight(fullRgba, canvasW, canvasH);
    if (!tight) continue;
    // Inochi2D textures are premultiplied RGBA; convert back to straight alpha for LangRig PSD layers.
    const straightRgba = unpremultiplyRgba(tight.rgba);

    const extMeta = extPartByUuid.get(p.uuid) || extPartById.get(p.cleanId) || extPartById.get(p.name) || null;
    const cls = extMeta
      ? { role: extMeta.role || 'CLOTH_SWAY', group: extMeta.group || 'body', parent: extMeta.parent || 'body', side: 'C' }
      : classifyInochiPart(p.name, p.groupPath, { x: tight.x, y: tight.y, w: tight.width, h: tight.height }, canvasW, canvasH);

    const blendMode = VALID_BLEND_MODES.includes(extMeta?.blendMode || p.blendMode)
      ? (extMeta?.blendMode || p.blendMode)
      : 'normal';
    let clipBy = extMeta?.clipBy || null;
    if (!clipBy && Array.isArray(p.masks) && p.masks.length > 0) {
      const firstMask = p.masks.find((m) => m && m.source !== undefined && idByUuid.has(m.source));
      if (firstMask) {
        const targetId = idByUuid.get(firstMask.source);
        if (targetId && targetId !== p.cleanId) clipBy = targetId;
      }
    }

    const restoredOpacity =
      hasExactExtCanvas && typeof extMeta?.opacity === 'number'
        ? round2(clamp(extMeta.opacity, 0, 1))
        : round2(clamp(p.opacity, 0, 1));
    const folderPath = p.groupPath ? p.groupPath.split('/').filter(Boolean) : [cls.group || 'body'];
    psdLayers.push({
      name: p.cleanId,
      left: tight.x,
      top: tight.y,
      width: tight.width,
      height: tight.height,
      opacity: restoredOpacity,
      visible: p.enabled,
      blendMode,
      folderPath,
      rgba: straightRgba,
    });

    const meshCols = extMeta?.meshCols || (/hair|tail|face|body|skirt/i.test(cls.role) ? 10 : 6);
    const meshRows = extMeta?.meshRows || (/hair|tail|face|body|skirt/i.test(cls.role) ? 12 : 6);
    const basePart = extMeta ? cloneJson(extMeta) : {};
    delete basePart.uuid;
    delete basePart.psdLayer;
    delete basePart.z;
    const restoredPivot =
      hasExactExtCanvas && Array.isArray(extMeta?.pivot) && extMeta.pivot.length >= 2
        ? [round2(extMeta.pivot[0]), round2(extMeta.pivot[1])]
        : [round2(tight.x + tight.width * 0.5), round2(tight.y + tight.height * 0.5)];
    rigParts.push({
      ...basePart,
      id: p.cleanId,
      name: extMeta?.name || p.name,
      layer: p.cleanId,
      role: cls.role,
      group: cls.group,
      zIndex: hasExactExtCanvas && typeof extMeta?.zIndex === 'number' ? extMeta.zIndex : i * 10,
      opacity: restoredOpacity,
      visible: p.enabled,
      blendMode,
      ...(clipBy ? { clipBy } : {}),
      bounds: { x: tight.x, y: tight.y, w: tight.width, h: tight.height },
      pivot: restoredPivot,
      meshCols,
      meshRows,
    });
  }

  // Ensure clipBy only points to surviving parts
  const survivingIds = new Set(rigParts.map((p) => p.id));
  for (const p of rigParts) {
    if (p.clipBy && !survivingIds.has(p.clipBy)) {
      delete p.clipBy;
    }
  }

  // Infer anchors (or restore exact anchors from com.langcore.langrig extension)
  const facePart = rigParts.find((p) => p.role === 'FACE_BASE') || rigParts.find((p) => p.group === 'head');
  const faceCx = facePart ? facePart.bounds.x + facePart.bounds.w * 0.5 : canvasW * 0.5;
  const faceCy = facePart ? facePart.bounds.y + facePart.bounds.h * 0.52 : canvasH * 0.34;
  const faceW = facePart ? facePart.bounds.w : canvasW * 0.28;
  const faceH = facePart ? facePart.bounds.h : canvasH * 0.18;
  const eyeLPart = rigParts.find((p) => (p.role === 'EYE_IRIS' || p.role === 'EYE_SCLERA') && /_l\b|_l_/i.test(p.id));
  const eyeRPart = rigParts.find((p) => (p.role === 'EYE_IRIS' || p.role === 'EYE_SCLERA') && /_r\b|_r_/i.test(p.id));
  const mouthPart = rigParts.find((p) => String(p.role || '').startsWith('MOUTH_'));
  const neckPart = rigParts.find((p) => p.role === 'BODY_INNER' || p.role === 'NECK_SHADOW');
  const defaultAnchors = {
    headPivot: [round2(faceCx), round2(faceCy + faceH * 0.32)],
    neckPivot: [
      round2(neckPart ? neckPart.bounds.x + neckPart.bounds.w * 0.5 : faceCx),
      round2(neckPart ? neckPart.bounds.y + neckPart.bounds.h * 0.7 : faceCy + faceH * 0.55),
    ],
    faceCenter: [round2(faceCx), round2(faceCy)],
    eyeLCenter: [
      round2(eyeLPart ? eyeLPart.bounds.x + eyeLPart.bounds.w * 0.5 : faceCx + faceW * 0.22),
      round2(eyeLPart ? eyeLPart.bounds.y + eyeLPart.bounds.h * 0.5 : faceCy - faceH * 0.05),
    ],
    eyeRCenter: [
      round2(eyeRPart ? eyeRPart.bounds.x + eyeRPart.bounds.w * 0.5 : faceCx - faceW * 0.22),
      round2(eyeRPart ? eyeRPart.bounds.y + eyeRPart.bounds.h * 0.5 : faceCy - faceH * 0.05),
    ],
    mouthCenter: [
      round2(mouthPart ? mouthPart.bounds.x + mouthPart.bounds.w * 0.5 : faceCx),
      round2(mouthPart ? mouthPart.bounds.y + mouthPart.bounds.h * 0.5 : faceCy + faceH * 0.22),
    ],
    bodyPivot: [round2(canvasW * 0.5), round2(canvasH * 0.72)],
  };
  const anchors =
    hasExactExtCanvas && langRigExt?.anchors && typeof langRigExt.anchors === 'object'
      ? { ...defaultAnchors, ...cloneJson(langRigExt.anchors) }
      : defaultAnchors;

  const psdFileName = `${modelId}.psd`;
  const psdOutPath = path.join(outDir, psdFileName);
  const psdBuf = writePsdFromLayers({ width: canvasW, height: canvasH, layers: psdLayers });
  fs.writeFileSync(psdOutPath, psdBuf);

  // Restore head9axis.json if embedded in EXT_SECT and canvas matches
  let head9AxisRef;
  if (hasExactExtCanvas && langRigExt?.head9Axis && typeof langRigExt.head9Axis === 'object') {
    const h9Name = 'head9axis.json';
    fs.writeFileSync(path.join(outDir, h9Name), `${JSON.stringify(langRigExt.head9Axis, null, 2)}\n`, 'utf8');
    head9AxisRef = h9Name;
  }

  // Conservative generic kinematics for third-party .inx imports without LangRig extension
  const genericKinematics = cloneJson(DEFAULT_KINEMATICS);
  genericKinematics.head.skull3D = false;
  genericKinematics.head.chinLockStrength = 0;
  genericKinematics.head.noseProfileShadow = false;
  genericKinematics.head.faceTurnPlaneShade = false;
  genericKinematics.mouth.mode = 'classic';

  const rig = {
    format: 'langcore-rig',
    version: '1.0.0',
    sourcePsd: psdFileName,
    meta: {
      ...(langRigExt?.meta && typeof langRigExt.meta === 'object' ? cloneJson(langRigExt.meta) : {}),
      id: modelId,
      name: modelName,
      version: String(puppet.meta?.version || langRigExt?.meta?.version || '1.0.0'),
      sourceFormat: path.extname(inputPath).toLowerCase() === '.inp' ? 'inochi2d-inp' : 'inochi2d-inx',
      author: String(puppet.meta?.artist || puppet.meta?.rigger || ''),
      importedAt: new Date().toISOString(),
    },
    canvas: { width: canvasW, height: canvasH },
    assets: { sourcePsd: psdFileName },
    anchors,
    ...(langRigExt?.render ? { render: cloneJson(langRigExt.render) } : {}),
    kinematics: langRigExt?.kinematics ? cloneJson(langRigExt.kinematics) : genericKinematics,
    physics: langRigExt?.physics ? cloneJson(langRigExt.physics) : cloneJson(DEFAULT_PHYSICS_SPEC),
    parameters:
      Array.isArray(langRigExt?.parameters) && langRigExt.parameters.length > 0
        ? cloneJson(langRigExt.parameters)
        : cloneJson(STANDARD_LANGRIG_PARAMS),
    expressions:
      Array.isArray(langRigExt?.expressions) && langRigExt.expressions.length > 0
        ? cloneJson(langRigExt.expressions)
        : cloneJson(DEFAULT_EXPRESSIONS),
    ...(langRigExt?.tracking ? { tracking: cloneJson(langRigExt.tracking) } : {}),
    ...(head9AxisRef ? { head9AxisRef } : {}),
    parts: rigParts,
  };

  const val = validateLangRig(rig);
  if (!val.ok) {
    throw new Error(`Imported Inochi2D rig failed LangRig validation: ${(val.errors || []).join('; ')}`);
  }

  const rigOutPath = path.join(outDir, `${modelId}.l2rig.json`);
  fs.writeFileSync(rigOutPath, `${JSON.stringify(rig, null, 2)}\n`, 'utf8');

  const report = {
    ok: true,
    sourceFormat: rig.meta.sourceFormat,
    inputPath,
    modelId,
    modelName,
    rigPath: rigOutPath,
    psdPath: psdOutPath,
    psdBytes: psdBuf.length,
    canvas: { width: canvasW, height: canvasH },
    summary: {
      inochiParts: rawParts.length,
      importedParts: rigParts.length,
      embeddedTextures: textures.length,
      decodedTextures: decodedTextures.size,
      inochiParams: Array.isArray(puppet.param) ? puppet.param.length : 0,
      inochiPhysicsNodes: physicsNodes.length,
      restoredLangRigExtension: Boolean(langRigExt),
      warningCount: warnings.length,
    },
    warnings,
  };
  const reportPath = path.join(outDir, `${modelId}.migration-report.json`);
  fs.writeFileSync(reportPath, `${JSON.stringify(report, null, 2)}\n`, 'utf8');
  return { ...report, reportPath };
}
