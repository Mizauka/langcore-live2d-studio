/**
 * Zero-dependency Adobe Photoshop PSD v1 Reader & Writer for LangRig v1.
 *
 * Features:
 *   - Writes standard 8-bit RGBA PSDs (`8BPS` v1) with PackBits RLE compression,
 *     exact layer bounding rects, visibility, opacity, Pascal + UTF-16BE `luni`
 *     Unicode layer names, and a flattened composite RGBA preview so files open
 *     flawlessly in Photoshop, Clip Studio Paint, Krita, Photopea, and GIMP.
 *   - Reads PSD v1 and PSB v2 (8-bit & 16-bit RGB/RGBA), Raw (0), PackBits RLE (1),
 *     ZIP (2), and ZIP with horizontal prediction (3), extracting all pixel layers
 *     even when organized inside Photoshop folders (`lsct`/`lsdk`).
 */

import zlib from 'node:zlib';

// Standard Photoshop 4-byte ASCII blend mode key <-> LangRig blendMode name mapping
const PSD_KEY_TO_BLEND_MODE = Object.freeze({
  norm: 'normal',
  pass: 'normal',
  dark: 'darken',
  'mul ': 'multiply',
  idiv: 'color_burn',
  lbrn: 'linear_burn',
  dkCl: 'darker_color',
  lite: 'lighten',
  scrn: 'screen',
  'div ': 'color_dodge',
  lddg: 'linear_dodge',
  lgCl: 'lighter_color',
  over: 'overlay',
  sLit: 'soft_light',
  hLit: 'hard_light',
  vLit: 'vivid_light',
  lLit: 'linear_light',
  pLit: 'pin_light',
  hMix: 'hard_mix',
  diff: 'difference',
  smud: 'exclusion',
  fsub: 'subtract',
  fdiv: 'divide',
  'hue ': 'hue',
  'sat ': 'saturation',
  colr: 'color',
  'lum ': 'luminosity',
});

const BLEND_MODE_TO_PSD_KEY = Object.freeze({
  normal: 'norm',
  darken: 'dark',
  multiply: 'mul ',
  color_burn: 'idiv',
  linear_burn: 'lbrn',
  darker_color: 'dkCl',
  lighten: 'lite',
  screen: 'scrn',
  color_dodge: 'div ',
  linear_dodge: 'lddg',
  glow: 'lddg',
  lighter_color: 'lgCl',
  overlay: 'over',
  soft_light: 'sLit',
  hard_light: 'hLit',
  vivid_light: 'vLit',
  linear_light: 'lLit',
  pin_light: 'pLit',
  hard_mix: 'hMix',
  difference: 'diff',
  exclusion: 'smud',
  subtract: 'fsub',
  divide: 'fdiv',
  hue: 'hue ',
  saturation: 'sat ',
  color: 'colr',
  luminosity: 'lum ',
});

export function psdKeyToBlendMode(key4) {
  return PSD_KEY_TO_BLEND_MODE[key4] || 'normal';
}

export function blendModeToPsdKey(mode) {
  return BLEND_MODE_TO_PSD_KEY[mode] || 'norm';
}

// ---------------------------------------------------------------------------
// PackBits RLE Codec (Adobe PSD Compression = 1)
// ---------------------------------------------------------------------------

export function packBitsEncodeRow(row) {
  const len = row.length;
  if (len === 0) return Buffer.alloc(0);
  const out = [];
  let i = 0;
  while (i < len) {
    // Count identical run
    let run = 1;
    while (i + run < len && run < 128 && row[i + run] === row[i]) {
      run++;
    }
    if (run >= 3) {
      out.push((257 - run) & 0xff, row[i]);
      i += run;
    } else {
      const litStart = i;
      let litLen = 0;
      while (i < len && litLen < 128) {
        if (i + 2 < len && row[i] === row[i + 1] && row[i] === row[i + 2]) {
          break;
        }
        i++;
        litLen++;
      }
      out.push((litLen - 1) & 0xff);
      for (let k = 0; k < litLen; k++) {
        out.push(row[litStart + k]);
      }
    }
  }
  return Buffer.from(out);
}

export function packBitsDecodeRow(src, offset, byteCount, out, outOffset, expectedWidth) {
  const end = Math.min(src.length, offset + byteCount);
  let pos = offset;
  let dst = outOffset;
  const dstEnd = outOffset + expectedWidth;
  while (pos < end && dst < dstEnd) {
    const header = src.readInt8(pos++);
    if (header >= 0) {
      const count = header + 1;
      const take = Math.min(count, end - pos, dstEnd - dst);
      for (let k = 0; k < take; k++) {
        out[dst++] = src[pos++];
      }
    } else if (header !== -128) {
      const count = 1 - header;
      if (pos >= end) break;
      const val = src[pos++];
      const take = Math.min(count, dstEnd - dst);
      out.fill(val, dst, dst + take);
      dst += take;
    }
  }
}

function encodeChannelPackBits(plane, width, height) {
  if (width <= 0 || height <= 0) {
    const empty = Buffer.alloc(2);
    empty.writeUInt16BE(0, 0);
    return empty;
  }
  const encodedRows = new Array(height);
  let payloadBytes = 0;
  for (let y = 0; y < height; y++) {
    const rowSlice = plane.subarray(y * width, (y + 1) * width);
    const enc = packBitsEncodeRow(rowSlice);
    encodedRows[y] = enc;
    payloadBytes += enc.length;
  }
  const out = Buffer.alloc(2 + height * 2 + payloadBytes);
  out.writeUInt16BE(1, 0); // compression = 1 (RLE)
  let off = 2;
  for (let y = 0; y < height; y++) {
    out.writeUInt16BE(encodedRows[y].length, off);
    off += 2;
  }
  for (let y = 0; y < height; y++) {
    encodedRows[y].copy(out, off);
    off += encodedRows[y].length;
  }
  return out;
}

// ---------------------------------------------------------------------------
// Layer Extra Data Helpers (Pascal name + UTF-16BE 'luni' Unicode name)
// ---------------------------------------------------------------------------

function buildPascalNamePadded4(name) {
  const ascii = Buffer.from(
    String(name || 'layer')
      .replace(/[^\x20-\x7e]/g, '_')
      .slice(0, 31),
    'latin1'
  );
  const rawLen = 1 + ascii.length;
  const paddedLen = (rawLen + 3) & ~3;
  const buf = Buffer.alloc(paddedLen, 0);
  buf[0] = ascii.length;
  ascii.copy(buf, 1);
  return buf;
}

function buildLuniBlock(name) {
  const str = String(name || 'layer');
  const charCount = str.length;
  // Data: uint32BE charCount + charCount * uint16BE, padded to even (or 4-byte) length
  const rawDataLen = 4 + charCount * 2;
  const paddedDataLen = (rawDataLen + 3) & ~3;
  const buf = Buffer.alloc(12 + paddedDataLen, 0);
  buf.write('8BIM', 0, 'latin1');
  buf.write('luni', 4, 'latin1');
  buf.writeUInt32BE(paddedDataLen, 8);
  buf.writeUInt32BE(charCount, 12);
  for (let i = 0; i < charCount; i++) {
    buf.writeUInt16BE(str.charCodeAt(i), 16 + i * 2);
  }
  return buf;
}

function buildLsctBlock(sectionType, blendKey = 'pass') {
  if (sectionType === 1 || sectionType === 2) {
    // Open (1) or Closed (2) folder with pass-through blend mode signature
    const buf = Buffer.alloc(24, 0);
    buf.write('8BIM', 0, 'latin1');
    buf.write('lsct', 4, 'latin1');
    buf.writeUInt32BE(12, 8);
    buf.writeUInt32BE(sectionType, 12);
    buf.write('8BIM', 16, 'latin1');
    buf.write(blendKey, 20, 'latin1');
    return buf;
  }
  // Bounding section divider (3)
  const buf = Buffer.alloc(16, 0);
  buf.write('8BIM', 0, 'latin1');
  buf.write('lsct', 4, 'latin1');
  buf.writeUInt32BE(4, 8);
  buf.writeUInt32BE(3, 12);
  return buf;
}

function sampleUserMaskAlpha(mask, cx, cy) {
  if (!mask) return 1.0;
  const mw = mask.width | 0;
  const mh = mask.height | 0;
  const ml = Math.round(mask.left ?? 0);
  const mt = Math.round(mask.top ?? 0);
  let val = mask.defaultColor ?? 0;
  if (mask.data && mw > 0 && mh > 0 && cx >= ml && cx < ml + mw && cy >= mt && cy < mt + mh) {
    val = mask.data[(cy - mt) * mw + (cx - ml)];
  }
  if (mask.invert) val = 255 - val;
  return val / 255;
}

/**
 * Expands a flat bottom-to-top layer list carrying optional `folderPath: string[]`
 * into Photoshop's bottom-to-top record stream with matching `lsct` bounding dividers (3)
 * and open folder headers (1), preserving exact pixel draw order.
 */
function expandLayersWithFolders(layerList) {
  const hasAnyFolder = layerList.some((l) => Array.isArray(l?.folderPath) && l.folderPath.length > 0);
  if (!hasAnyFolder) return layerList;

  const out = [];
  const openStack = [];

  for (const layer of layerList) {
    const targetPath = Array.isArray(layer?.folderPath)
      ? layer.folderPath.map((s) => String(s || '').trim()).filter(Boolean)
      : [];

    let common = 0;
    while (
      common < openStack.length &&
      common < targetPath.length &&
      openStack[common] === targetPath[common]
    ) {
      common++;
    }

    // Close folders that are no longer active (emit top folder header lsct=1)
    while (openStack.length > common) {
      const folderName = openStack.pop();
      out.push({
        name: folderName,
        left: 0,
        top: 0,
        width: 0,
        height: 0,
        opacity: 1,
        visible: true,
        blendMode: 'normal',
        _lsctType: 1,
      });
    }

    // Open new nested folders (emit bottom bounding divider lsct=3)
    while (openStack.length < targetPath.length) {
      const nextFolder = targetPath[openStack.length];
      out.push({
        name: '</Layer group>',
        left: 0,
        top: 0,
        width: 0,
        height: 0,
        opacity: 1,
        visible: true,
        blendMode: 'normal',
        _lsctType: 3,
      });
      openStack.push(nextFolder);
    }

    out.push(layer);
  }

  while (openStack.length > 0) {
    const folderName = openStack.pop();
    out.push({
      name: folderName,
      left: 0,
      top: 0,
      width: 0,
      height: 0,
      opacity: 1,
      visible: true,
      blendMode: 'normal',
      _lsctType: 1,
    });
  }

  return out;
}

function compositeVisibleLayers(width, height, layers) {
  const total = width * height;
  const outR = new Float32Array(total);
  const outG = new Float32Array(total);
  const outB = new Float32Array(total);
  const outA = new Float32Array(total);

  for (const layer of layers) {
    if (layer.visible === false) continue;
    const lw = layer.width | 0;
    const lh = layer.height | 0;
    if (lw <= 0 || lh <= 0 || !layer.rgba) continue;
    const layerOpacity =
      typeof layer.opacity === 'number' ? Math.max(0, Math.min(1, layer.opacity)) : 1.0;
    if (layerOpacity <= 0.001) continue;

    const left = Math.round(layer.left ?? 0);
    const top = Math.round(layer.top ?? 0);
    const y0 = Math.max(0, -top);
    const y1 = Math.min(lh, height - top);
    const x0 = Math.max(0, -left);
    const x1 = Math.min(lw, width - left);
    const src = layer.rgba;

    const userMask = layer.userMask || null;
    for (let ly = y0; ly < y1; ly++) {
      const cy = top + ly;
      const dstRow = cy * width;
      const srcRow = ly * lw;
      for (let lx = x0; lx < x1; lx++) {
        const si = (srcRow + lx) * 4;
        let sa = (src[si + 3] / 255) * layerOpacity;
        if (sa <= 0) continue;
        if (userMask) {
          sa *= sampleUserMaskAlpha(userMask, left + lx, cy);
          if (sa <= 0) continue;
        }
        const di = dstRow + left + lx;
        const invSa = 1 - sa;
        // Premultiplied source-over accumulation
        outR[di] = (src[si] / 255) * sa + outR[di] * invSa;
        outG[di] = (src[si + 1] / 255) * sa + outG[di] * invSa;
        outB[di] = (src[si + 2] / 255) * sa + outB[di] * invSa;
        outA[di] = sa + outA[di] * invSa;
      }
    }
  }

  const planeR = Buffer.alloc(total);
  const planeG = Buffer.alloc(total);
  const planeB = Buffer.alloc(total);
  const planeA = Buffer.alloc(total);
  for (let i = 0; i < total; i++) {
    const a = outA[i];
    if (a <= 1e-5) {
      planeR[i] = 255;
      planeG[i] = 255;
      planeB[i] = 255;
      planeA[i] = 0;
    } else {
      planeR[i] = Math.min(255, Math.max(0, Math.round((outR[i] / a) * 255)));
      planeG[i] = Math.min(255, Math.max(0, Math.round((outG[i] / a) * 255)));
      planeB[i] = Math.min(255, Math.max(0, Math.round((outB[i] / a) * 255)));
      planeA[i] = Math.min(255, Math.max(0, Math.round(a * 255)));
    }
  }
  return [planeR, planeG, planeB, planeA];
}

// ---------------------------------------------------------------------------
// PSD Writer (8BPS v1, 8-bit RGBA, PackBits RLE)
// ---------------------------------------------------------------------------

/**
 * Writes a standard Photoshop PSD v1 file from an array of bottom-to-top layers.
 * Each layer: { name, left, top, width, height, opacity (0..1), visible (bool), rgba (Uint8Array) }
 */
export function writePsdFromLayers({ width, height, layers }) {
  const cw = Math.max(1, Math.round(width));
  const ch = Math.max(1, Math.round(height));
  const rawList = Array.isArray(layers) ? layers : [];
  const layerList = expandLayersWithFolders(rawList);

  // 1. Header (26 bytes)
  const header = Buffer.alloc(26, 0);
  header.write('8BPS', 0, 'latin1');
  header.writeUInt16BE(1, 4); // PSD v1
  header.writeUInt16BE(4, 12); // RGBA composite channels
  header.writeUInt32BE(ch, 14);
  header.writeUInt32BE(cw, 18);
  header.writeUInt16BE(8, 22); // 8-bit depth
  header.writeUInt16BE(3, 24); // RGB color mode

  // 2. Color Mode Data (0 bytes) + 3. Image Resources (0 bytes)
  const colorAndResources = Buffer.alloc(8, 0);

  // 4. Layer Records & Channel Data
  const layerRecords = [];
  const layerChannels = [];

  for (const layer of layerList) {
    const isFolderRec = layer._lsctType === 1 || layer._lsctType === 2 || layer._lsctType === 3;
    const lw = isFolderRec ? 0 : Math.max(0, Math.round(layer.width || 0));
    const lh = isFolderRec ? 0 : Math.max(0, Math.round(layer.height || 0));
    const left = isFolderRec ? 0 : Math.round(layer.left || 0);
    const top = isFolderRec ? 0 : Math.round(layer.top || 0);
    const right = left + lw;
    const bottom = top + lh;
    const rgba = isFolderRec ? Buffer.alloc(0) : layer.rgba || Buffer.alloc(lw * lh * 4);

    // Split straight RGBA into planar A, R, G, B
    const pixCount = lw * lh;
    const planeA = Buffer.alloc(pixCount);
    const planeR = Buffer.alloc(pixCount);
    const planeG = Buffer.alloc(pixCount);
    const planeB = Buffer.alloc(pixCount);
    for (let i = 0; i < pixCount; i++) {
      const si = i * 4;
      planeR[i] = rgba[si];
      planeG[i] = rgba[si + 1];
      planeB[i] = rgba[si + 2];
      planeA[i] = rgba[si + 3];
    }

    const chIds = [-1, 0, 1, 2]; // A, R, G, B
    const encodedChannels = [
      encodeChannelPackBits(planeA, lw, lh),
      encodeChannelPackBits(planeR, lw, lh),
      encodeChannelPackBits(planeG, lw, lh),
      encodeChannelPackBits(planeB, lw, lh),
    ];

    // Optional Photoshop Native Layer User Mask (channel ID = -2 + 20-byte Mask Data block)
    let maskDataBlock = Buffer.alloc(4, 0); // len = 0
    if (!isFolderRec && layer.userMask && layer.userMask.data) {
      const um = layer.userMask;
      const mw = Math.max(0, Math.round(um.width || 0));
      const mh = Math.max(0, Math.round(um.height || 0));
      const mLeft = Math.round(um.left || 0);
      const mTop = Math.round(um.top || 0);
      const mRight = mLeft + mw;
      const mBottom = mTop + mh;
      const mPlane = Buffer.isBuffer(um.data) ? um.data : Buffer.from(um.data);
      chIds.push(-2);
      encodedChannels.push(encodeChannelPackBits(mPlane, mw, mh));

      maskDataBlock = Buffer.alloc(24, 0);
      maskDataBlock.writeUInt32BE(20, 0);
      maskDataBlock.writeInt32BE(mTop, 4);
      maskDataBlock.writeInt32BE(mLeft, 8);
      maskDataBlock.writeInt32BE(mBottom, 12);
      maskDataBlock.writeInt32BE(mRight, 16);
      maskDataBlock[20] = Math.max(0, Math.min(255, Math.round(um.defaultColor ?? 0)));
      maskDataBlock[21] = um.invert ? 0x04 : 0x00; // bit 2 = invert mask
      // bytes 22..23 = 0 padding
    }

    const blendRangesBlock = Buffer.alloc(4, 0); // len = 0
    const pascalName = buildPascalNamePadded4(layer.name);
    const taggedBlocks = [buildLuniBlock(layer.name)];
    if (isFolderRec) {
      taggedBlocks.push(buildLsctBlock(layer._lsctType, 'pass'));
    }
    const taggedBuf = Buffer.concat(taggedBlocks);
    const extraDataLen =
      maskDataBlock.length + blendRangesBlock.length + pascalName.length + taggedBuf.length;

    const numCh = chIds.length;
    // Layer record fixed part: 16 (rect) + 2 (chCount) + numCh*6 (chInfo) + 12 (blend/op/clip/flags/pad) + 4 (extraLen)
    const recHead = Buffer.alloc(34 + numCh * 6, 0);
    recHead.writeInt32BE(top, 0);
    recHead.writeInt32BE(left, 4);
    recHead.writeInt32BE(bottom, 8);
    recHead.writeInt32BE(right, 12);
    recHead.writeUInt16BE(numCh, 16);
    let chOff = 18;
    for (let c = 0; c < numCh; c++) {
      recHead.writeInt16BE(chIds[c], chOff);
      recHead.writeUInt32BE(encodedChannels[c].length, chOff + 2);
      chOff += 6;
    }
    recHead.write('8BIM', chOff, 'latin1');
    recHead.write(isFolderRec && layer._lsctType !== 3 ? 'pass' : blendModeToPsdKey(layer.blendMode), chOff + 4, 'latin1');
    const opacityByte = Math.min(
      255,
      Math.max(0, Math.round((typeof layer.opacity === 'number' ? layer.opacity : 1) * 255))
    );
    recHead[chOff + 8] = opacityByte;
    recHead[chOff + 9] = 0; // clipping = base
    recHead[chOff + 10] = layer.visible === false ? 0x02 : 0x00; // bit 1 = hidden
    recHead[chOff + 11] = 0; // filler
    recHead.writeUInt32BE(extraDataLen, chOff + 12);

    layerRecords.push(Buffer.concat([recHead, maskDataBlock, blendRangesBlock, pascalName, taggedBuf]));
    layerChannels.push(...encodedChannels);
  }

  const layerCountBuf = Buffer.alloc(2);
  // Negative count signals transparency in the merged composite image
  layerCountBuf.writeInt16BE(-layerList.length, 0);

  let layerInfoBody = Buffer.concat([layerCountBuf, ...layerRecords, ...layerChannels]);
  if ((layerInfoBody.length & 1) !== 0) {
    layerInfoBody = Buffer.concat([layerInfoBody, Buffer.alloc(1, 0)]);
  }

  const layerInfoLenBuf = Buffer.alloc(4);
  layerInfoLenBuf.writeUInt32BE(layerInfoBody.length, 0);
  const globalMaskLenBuf = Buffer.alloc(4, 0);

  let layerAndMaskBody = Buffer.concat([layerInfoLenBuf, layerInfoBody, globalMaskLenBuf]);
  if ((layerAndMaskBody.length & 1) !== 0) {
    layerAndMaskBody = Buffer.concat([layerAndMaskBody, Buffer.alloc(1, 0)]);
  }
  const layerAndMaskLenBuf = Buffer.alloc(4);
  layerAndMaskLenBuf.writeUInt32BE(layerAndMaskBody.length, 0);

  // 5. Image Data Section (flattened RGBA preview, PackBits RLE)
  const compositePlanes = compositeVisibleLayers(cw, ch, rawList);
  const compRows = [];
  const compRowLengths = Buffer.alloc(4 * ch * 2);
  let rowLenOff = 0;
  for (let c = 0; c < 4; c++) {
    const plane = compositePlanes[c];
    for (let y = 0; y < ch; y++) {
      const enc = packBitsEncodeRow(plane.subarray(y * cw, (y + 1) * cw));
      compRowLengths.writeUInt16BE(enc.length, rowLenOff);
      rowLenOff += 2;
      compRows.push(enc);
    }
  }
  const imgCompHeader = Buffer.alloc(2);
  imgCompHeader.writeUInt16BE(1, 0); // PackBits RLE
  const imageDataSection = Buffer.concat([imgCompHeader, compRowLengths, ...compRows]);

  return Buffer.concat([
    header,
    colorAndResources,
    layerAndMaskLenBuf,
    layerAndMaskBody,
    imageDataSection,
  ]);
}

// ---------------------------------------------------------------------------
// PSD / PSB Reader (Raw 0, PackBits RLE 1, ZIP 2, ZIP+Predict 3)
// ---------------------------------------------------------------------------

function readUInt64AsNumber(buf, off) {
  const hi = buf.readUInt32BE(off);
  const lo = buf.readUInt32BE(off + 4);
  return hi * 4294967296 + lo;
}

function decodeChannelPlane(buf, offset, dataLen, width, height, depth, isPsb) {
  const pixCount = width * height;
  const out = new Uint8Array(pixCount);
  if (pixCount === 0 || dataLen < 2) return out;

  const compression = buf.readUInt16BE(offset);
  const bytesPerSample = depth === 16 ? 2 : 1;
  const rowBytes = width * bytesPerSample;
  const rawLen = rowBytes * height;
  let raw = null;

  if (compression === 0) {
    raw = buf.subarray(offset + 2, Math.min(buf.length, offset + 2 + rawLen));
  } else if (compression === 1) {
    const countSize = isPsb ? 4 : 2;
    let countOff = offset + 2;
    let dataOff = countOff + height * countSize;
    raw = new Uint8Array(rawLen);
    for (let y = 0; y < height; y++) {
      const rLen = isPsb ? buf.readUInt32BE(countOff) : buf.readUInt16BE(countOff);
      countOff += countSize;
      packBitsDecodeRow(buf, dataOff, rLen, raw, y * rowBytes, rowBytes);
      dataOff += rLen;
    }
  } else if (compression === 2 || compression === 3) {
    const compressed = buf.subarray(offset + 2, Math.min(buf.length, offset + dataLen));
    const inflated = zlib.inflateSync(compressed);
    raw = new Uint8Array(inflated.buffer, inflated.byteOffset, Math.min(inflated.byteLength, rawLen));
    if (compression === 3) {
      // Undo horizontal difference prediction
      if (bytesPerSample === 1) {
        for (let y = 0; y < height; y++) {
          const base = y * width;
          for (let x = 1; x < width; x++) {
            raw[base + x] = (raw[base + x] + raw[base + x - 1]) & 0xff;
          }
        }
      } else {
        // 16-bit big-endian delta prediction
        for (let y = 0; y < height; y++) {
          const base = y * width * 2;
          let prev = (raw[base] << 8) | raw[base + 1];
          for (let x = 1; x < width; x++) {
            const p = base + x * 2;
            const delta = (raw[p] << 8) | raw[p + 1];
            prev = (prev + delta) & 0xffff;
            raw[p] = (prev >> 8) & 0xff;
            raw[p + 1] = prev & 0xff;
          }
        }
      }
    }
  } else {
    throw new Error(`Unsupported PSD channel compression mode: ${compression}`);
  }

  if (bytesPerSample === 1) {
    out.set(raw.subarray(0, Math.min(pixCount, raw.length)));
  } else {
    for (let i = 0; i < pixCount && i * 2 < raw.length; i++) {
      out[i] = raw[i * 2]; // High byte of 16-bit BE sample
    }
  }
  return out;
}

/**
 * Parses a Photoshop PSD (v1) or PSB (v2) buffer and decodes all pixel layers.
 * Returns { width, height, depth, layers: [{ name, top, left, bottom, right, width, height, opacity, visible, isGroupDivider, rgba }] }.
 */
export function readPsdLayers(buffer) {
  const buf = Buffer.isBuffer(buffer) ? buffer : Buffer.from(buffer);
  if (buf.length < 26 || buf.toString('latin1', 0, 4) !== '8BPS') {
    throw new Error('Invalid PSD header: missing 8BPS signature');
  }
  const version = buf.readUInt16BE(4);
  if (version !== 1 && version !== 2) {
    throw new Error(`Unsupported PSD version: ${version}`);
  }
  const isPsb = version === 2;
  const height = buf.readUInt32BE(14);
  const width = buf.readUInt32BE(18);
  const depth = buf.readUInt16BE(22);
  const colorMode = buf.readUInt16BE(24);
  if (colorMode !== 3) {
    throw new Error(`Unsupported PSD color mode ${colorMode} (expected 3 = RGB)`);
  }
  if (depth !== 8 && depth !== 16) {
    throw new Error(`Unsupported PSD bit depth ${depth} (expected 8 or 16)`);
  }

  let off = 26;
  // Color Mode Data
  const colorLen = buf.readUInt32BE(off);
  off += 4 + colorLen;
  // Image Resources
  const resLen = buf.readUInt32BE(off);
  off += 4 + resLen;

  // Layer and Mask Information
  const lmLen = isPsb ? readUInt64AsNumber(buf, off) : buf.readUInt32BE(off);
  off += isPsb ? 8 : 4;
  if (lmLen === 0) {
    return { width, height, depth, layers: [] };
  }
  const lmEnd = off + lmLen;

  // Layer Info
  const layerInfoLen = isPsb ? readUInt64AsNumber(buf, off) : buf.readUInt32BE(off);
  off += isPsb ? 8 : 4;
  if (layerInfoLen === 0) {
    return { width, height, depth, layers: [] };
  }

  const rawCount = buf.readInt16BE(off);
  off += 2;
  const layerCount = Math.abs(rawCount);

  const records = [];
  for (let i = 0; i < layerCount; i++) {
    const top = buf.readInt32BE(off);
    const left = buf.readInt32BE(off + 4);
    const bottom = buf.readInt32BE(off + 8);
    const right = buf.readInt32BE(off + 12);
    const numChannels = buf.readUInt16BE(off + 16);
    off += 18;

    const channels = [];
    for (let c = 0; c < numChannels; c++) {
      const id = buf.readInt16BE(off);
      const dataLen = isPsb ? readUInt64AsNumber(buf, off + 2) : buf.readUInt32BE(off + 2);
      off += isPsb ? 10 : 6;
      channels.push({ id, dataLen });
    }

    // Blend signature (4) + key (4) + opacity (1) + clipping (1) + flags (1) + filler (1)
    const blendKey = buf.toString('latin1', off + 4, off + 8);
    const blendMode = psdKeyToBlendMode(blendKey);
    const opacity = buf[off + 8] / 255;
    const clipping = buf[off + 9];
    const flags = buf[off + 10];
    const visible = (flags & 0x02) === 0;
    off += 12;

    const extraLen = buf.readUInt32BE(off);
    off += 4;
    const extraEnd = off + extraLen;

    // Mask data
    const maskLen = buf.readUInt32BE(off);
    let userMaskMeta = null;
    if (maskLen >= 20 && off + 4 + 20 <= extraEnd) {
      const mTop = buf.readInt32BE(off + 4);
      const mLeft = buf.readInt32BE(off + 8);
      const mBottom = buf.readInt32BE(off + 12);
      const mRight = buf.readInt32BE(off + 16);
      const defaultColor = buf[off + 20];
      const mFlags = buf[off + 21];
      userMaskMeta = {
        top: mTop,
        left: mLeft,
        bottom: mBottom,
        right: mRight,
        width: Math.max(0, mRight - mLeft),
        height: Math.max(0, mBottom - mTop),
        defaultColor,
        invert: (mFlags & 0x04) !== 0,
      };
    }
    off += 4 + maskLen;
    // Blending ranges
    const blendLen = buf.readUInt32BE(off);
    off += 4 + blendLen;
    // Pascal name padded to 4-byte multiple
    const nameLen = buf[off];
    const pascalName = buf.toString('latin1', off + 1, off + 1 + nameLen);
    const paddedNameLen = (1 + nameLen + 3) & ~3;
    off += paddedNameLen;

    let unicodeName = null;
    let isGroupDivider = false;
    let sectionType = 0;

    // Additional Layer Information tagged blocks
    while (off + 12 <= extraEnd) {
      const sig = buf.toString('latin1', off, off + 4);
      if (sig !== '8BIM' && sig !== '8B64') break;
      const key = buf.toString('latin1', off + 4, off + 8);
      off += 8;
      const isLongBlock =
        isPsb &&
        ['LMsk', 'Lr16', 'Lr32', 'Layr', 'Mt16', 'Mt32', 'Mtrn', 'Alph', 'FMsk', 'lnk2', 'FEid', 'FXid', 'PxSD'].includes(
          key
        );
      const blockLen = isLongBlock ? readUInt64AsNumber(buf, off) : buf.readUInt32BE(off);
      off += isLongBlock ? 8 : 4;
      const blockStart = off;

      if (key === 'luni' && blockLen >= 4 && blockStart + 4 <= extraEnd) {
        const charCount = buf.readUInt32BE(blockStart);
        const chars = [];
        for (let k = 0; k < charCount && blockStart + 4 + k * 2 + 2 <= extraEnd; k++) {
          chars.push(buf.readUInt16BE(blockStart + 4 + k * 2));
        }
        unicodeName = String.fromCharCode(...chars).replace(/\0+$/, '');
      } else if ((key === 'lsct' || key === 'lsdk') && blockLen >= 4 && blockStart + 4 <= extraEnd) {
        sectionType = buf.readUInt32BE(blockStart);
        // 1 = open folder, 2 = closed folder, 3 = bounding section divider
        if (sectionType === 1 || sectionType === 2 || sectionType === 3) {
          isGroupDivider = true;
        }
      }

      // Advance block length (padded to even byte boundary when needed)
      off = blockStart + blockLen;
      if (off < extraEnd && (blockLen & 1) !== 0) {
        const peek = buf.toString('latin1', off, off + 4);
        if (peek !== '8BIM' && peek !== '8B64') off += 1;
      }
    }

    off = extraEnd;
    records.push({
      name: (unicodeName && unicodeName.length > 0 ? unicodeName : pascalName).trim(),
      top,
      left,
      bottom,
      right,
      width: Math.max(0, right - left),
      height: Math.max(0, bottom - top),
      opacity,
      clipping,
      visible,
      blendMode,
      blendKey,
      isGroupDivider,
      sectionType,
      userMaskMeta,
      channels,
    });
  }

  // Reconstruct folderPath top-to-bottom (records are stored bottom-to-top)
  const folderPaths = new Array(records.length);
  const folderStack = [];
  for (let i = records.length - 1; i >= 0; i--) {
    const rec = records[i];
    if (rec.sectionType === 1 || rec.sectionType === 2) {
      folderPaths[i] = [...folderStack];
      folderStack.push(rec.name);
    } else if (rec.sectionType === 3) {
      if (folderStack.length > 0) folderStack.pop();
      folderPaths[i] = [...folderStack];
    } else {
      folderPaths[i] = [...folderStack];
    }
  }

  // Decode channel pixel planes
  const layers = [];
  for (let rIdx = 0; rIdx < records.length; rIdx++) {
    const rec = records[rIdx];
    let planeR = null;
    let planeG = null;
    let planeB = null;
    let planeA = null;
    let planeMask = null;

    for (const ch of rec.channels) {
      if (off + ch.dataLen > lmEnd + 4) {
        throw new Error(`PSD channel data truncated on layer "${rec.name}"`);
      }
      if (!rec.isGroupDivider && (ch.id === -1 || ch.id === 0 || ch.id === 1 || ch.id === 2)) {
        const decoded = decodeChannelPlane(buf, off, ch.dataLen, rec.width, rec.height, depth, isPsb);
        if (ch.id === 0) planeR = decoded;
        else if (ch.id === 1) planeG = decoded;
        else if (ch.id === 2) planeB = decoded;
        else if (ch.id === -1) planeA = decoded;
      } else if (!rec.isGroupDivider && ch.id === -2 && rec.userMaskMeta) {
        planeMask = decodeChannelPlane(
          buf,
          off,
          ch.dataLen,
          rec.userMaskMeta.width,
          rec.userMaskMeta.height,
          depth,
          isPsb
        );
      }
      off += ch.dataLen;
    }

    const pixCount = rec.width * rec.height;
    const rgba = new Uint8Array(pixCount * 4);
    if (!rec.isGroupDivider && pixCount > 0) {
      for (let i = 0; i < pixCount; i++) {
        const di = i * 4;
        rgba[di] = planeR ? planeR[i] : 0;
        rgba[di + 1] = planeG ? planeG[i] : 0;
        rgba[di + 2] = planeB ? planeB[i] : 0;
        rgba[di + 3] = planeA ? planeA[i] : 255;
      }
    }

    layers.push({
      name: rec.name,
      top: rec.top,
      left: rec.left,
      bottom: rec.bottom,
      right: rec.right,
      width: rec.width,
      height: rec.height,
      opacity: rec.opacity,
      clipping: rec.clipping,
      visible: rec.visible,
      blendMode: rec.blendMode,
      blendKey: rec.blendKey,
      isGroupDivider: rec.isGroupDivider,
      sectionType: rec.sectionType,
      folderPath: folderPaths[rIdx],
      ...(rec.userMaskMeta && planeMask
        ? { userMask: { ...rec.userMaskMeta, data: planeMask } }
        : {}),
      rgba,
    });
  }

  return { width, height, depth, layers };
}
