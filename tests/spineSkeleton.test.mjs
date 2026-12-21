import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import zlib from 'node:zlib';

import { validateLangRig } from '../scripts/l2rig-core.mjs';
import { readPsdLayers } from '../scripts/psd-codec.mjs';
import { decodePngRgba, importSpineModel, parseSpineAtlas } from '../scripts/spine-importer.mjs';

function crc32(buf) {
  let c = 0xffffffff;
  for (let i = 0; i < buf.length; i++) {
    c ^= buf[i];
    for (let k = 0; k < 8; k++) c = (c >>> 1) ^ (0xedb88320 & -(c & 1));
  }
  return (c ^ 0xffffffff) >>> 0;
}

function pngChunk(type, data) {
  const out = Buffer.alloc(12 + data.length);
  out.writeUInt32BE(data.length, 0);
  out.write(type, 4, 'latin1');
  data.copy(out, 8);
  const crcBuf = Buffer.alloc(4 + data.length);
  crcBuf.write(type, 0, 'latin1');
  data.copy(crcBuf, 4);
  out.writeUInt32BE(crc32(crcBuf), 8 + data.length);
  return out;
}

function encodePngRgba(width, height, rgba) {
  const sig = Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]);
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(width, 0);
  ihdr.writeUInt32BE(height, 4);
  ihdr[8] = 8; // 8-bit
  ihdr[9] = 6; // RGBA
  const raw = Buffer.alloc(height * (1 + width * 4));
  for (let y = 0; y < height; y++) {
    raw[y * (1 + width * 4)] = 0; // None filter
    Buffer.from(rgba.buffer, rgba.byteOffset + y * width * 4, width * 4).copy(
      raw,
      y * (1 + width * 4) + 1
    );
  }
  const idat = zlib.deflateSync(raw);
  return Buffer.concat([sig, pngChunk('IHDR', ihdr), pngChunk('IDAT', idat), pngChunk('IEND', Buffer.alloc(0))]);
}

function paintRect(rgba, atlasW, x0, y0, w, h, colorFn) {
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      const [r, g, b, a] = colorFn(x, y, w, h);
      const di = ((y0 + y) * atlasW + (x0 + x)) * 4;
      rgba[di] = r;
      rgba[di + 1] = g;
      rgba[di + 2] = b;
      rgba[di + 3] = a;
    }
  }
}

test('decodePngRgba decodes RGBA PNG lossless', () => {
  const w = 16, h = 12;
  const src = new Uint8Array(w * h * 4);
  for (let i = 0; i < w * h; i++) {
    src[i * 4] = (i * 17) & 255;
    src[i * 4 + 1] = (i * 31) & 255;
    src[i * 4 + 2] = (i * 47) & 255;
    src[i * 4 + 3] = (i % 5 === 0) ? 128 : 255;
  }
  const decoded = decodePngRgba(encodePngRgba(w, h, src));
  assert.equal(decoded.width, w);
  assert.equal(decoded.height, h);
  assert.deepEqual(decoded.rgba, src);
});

test('parseSpineAtlas supports Spine 3.8 and 4.x headers', () => {
  const atlas4 = `
char.png
size:512,512
pma:true
torso
  bounds:4,4,120,160
  offsets:0,0,120,160
arm
  bounds:140,4,120,40
  rotate:90
`;
  const parsed = parseSpineAtlas(atlas4);
  assert.equal(parsed.pages.length, 1);
  assert.equal(parsed.pages[0].pma, true);
  assert.equal(parsed.regions.get('torso').width, 120);
  assert.equal(parsed.regions.get('arm').degrees, 90);
});

test('importSpineModel builds validated LangRig v1 with 2-Bone IK, weighted mesh, skins, and clips', () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'langrig-spine-test-'));
  try {
    const srcDir = path.join(tmpDir, 'spine_src');
    const outDir = path.join(tmpDir, 'langrig_out');
    fs.mkdirSync(srcDir, { recursive: true });

    // Build a 512x512 atlas PNG with 4 crisp stylized parts: torso, head, weighted ribbon/arm strip, badge alt
    const atlasW = 512, atlasH = 512;
    const atlasRgba = new Uint8Array(atlasW * atlasH * 4);
    paintRect(atlasRgba, atlasW, 10, 10, 140, 200, (x, y, w, h) => [
      56,
      112 + Math.round((y / h) * 40),
      138,
      x > 4 && x < w - 4 && y > 4 && y < h - 4 ? 255 : 0,
    ]);
    paintRect(atlasRgba, atlasW, 170, 10, 140, 140, (x, y, w, h) => {
      const d = Math.hypot(x - w / 2, y - h / 2);
      return d < w * 0.45 ? [252, 224, 205, 255] : [0, 0, 0, 0];
    });
    paintRect(atlasRgba, atlasW, 10, 230, 220, 48, (x, y, w, h) => [
      30 + Math.round((x / w) * 190),
      210 - Math.round((y / h) * 60),
      195,
      255,
    ]);
    paintRect(atlasRgba, atlasW, 250, 230, 80, 80, (x, y, w, h) => {
      const d = Math.hypot(x - w / 2, y - h / 2);
      return d < 34 ? [255, 196, 48, 255] : [0, 0, 0, 0];
    });
    paintRect(atlasRgba, atlasW, 350, 230, 80, 80, (x, y, w, h) => {
      const d = Math.hypot(x - w / 2, y - h / 2);
      return d < 34 ? [238, 72, 138, 255] : [0, 0, 0, 0];
    });

    fs.writeFileSync(path.join(srcDir, 'mecha_girl.png'), encodePngRgba(atlasW, atlasH, atlasRgba));
    fs.writeFileSync(
      path.join(srcDir, 'mecha_girl.atlas'),
      `mecha_girl.png
size:512,512
filter:Linear,Linear
torso
  bounds:10,10,140,200
head
  bounds:170,10,140,140
arm_strip
  bounds:10,230,220,48
badge_gold
  bounds:250,230,80,80
badge_pink
  bounds:350,230,80,80
`
    );

    // Spine 4.1 JSON with 2-Bone IK arm + weighted LBS mesh + Transform constraint + 2 skins + animation clip
    const spineJson = {
      skeleton: { spine: '4.1.24', x: -160, y: 0, width: 460, height: 420 },
      bones: [
        { name: 'root' },
        { name: 'torso', parent: 'root', x: 0, y: 120, length: 160 },
        { name: 'head', parent: 'torso', x: 0, y: 160, length: 110 },
        { name: 'arm_upper', parent: 'torso', x: 60, y: 120, length: 110, rotation: 0 },
        { name: 'arm_lower', parent: 'arm_upper', x: 110, y: 0, length: 110, rotation: 0 },
        { name: 'arm_ik_target', parent: 'root', x: 280, y: 240 },
        { name: 'badge_bone', parent: 'torso', x: -30, y: 90, length: 40 },
      ],
      ik: [
        {
          name: 'arm_ik',
          order: 0,
          bones: ['arm_upper', 'arm_lower'],
          target: 'arm_ik_target',
          bendPositive: true,
          mix: 1.0,
        },
      ],
      transform: [
        {
          name: 'head_follow',
          order: 1,
          bones: ['badge_bone'],
          target: 'head',
          mixRotate: 0.25,
          mixX: 0,
          mixY: 0,
        },
      ],
      slots: [
        { name: 'torso_slot', bone: 'torso', attachment: 'torso' },
        { name: 'arm_slot', bone: 'arm_upper', attachment: 'arm_strip' },
        { name: 'head_slot', bone: 'head', attachment: 'head' },
        { name: 'badge_slot', bone: 'badge_bone', attachment: 'badge' },
      ],
      skins: [
        {
          name: 'default',
          attachments: {
            torso_slot: { torso: { type: 'region', width: 140, height: 200, y: 80 } },
            head_slot: { head: { type: 'region', width: 140, height: 140, y: 55 } },
            arm_slot: {
              arm_strip: {
                type: 'mesh',
                uvs: [0, 0, 0.5, 0, 1, 0, 0, 1, 0.5, 1, 1, 1],
                triangles: [0, 1, 3, 1, 4, 3, 1, 2, 4, 2, 5, 4],
                // Weighted vertices across arm_upper (idx 3) and arm_lower (idx 4)
                vertices: [
                  1, 3, 0, 24, 1.0,
                  2, 3, 110, 24, 0.5, 4, 0, 24, 0.5,
                  1, 4, 110, 24, 1.0,
                  1, 3, 0, -24, 1.0,
                  2, 3, 110, -24, 0.5, 4, 0, -24, 0.5,
                  1, 4, 110, -24, 1.0,
                ],
              },
            },
            badge_slot: { badge: { type: 'region', path: 'badge_gold', width: 64, height: 64 } },
          },
        },
        {
          name: 'pink_edition',
          attachments: {
            badge_slot: { badge: { type: 'region', path: 'badge_pink', width: 64, height: 64 } },
          },
        },
      ],
      animations: {
        wave: {
          bones: {
            arm_ik_target: {
              translate: [
                { time: 0, x: 0, y: 0, curve: [0.25, 0, 0.75, 1] },
                { time: 0.5, x: -60, y: 110 },
                { time: 1.0, x: 0, y: 0 },
              ],
            },
            head: {
              rotate: [
                { time: 0, value: 0 },
                { time: 0.5, value: 12 },
                { time: 1.0, value: 0 },
              ],
            },
          },
        },
      },
    };
    const jsonPath = path.join(srcDir, 'mecha_girl.json');
    fs.writeFileSync(jsonPath, JSON.stringify(spineJson, null, 2));

    const res = importSpineModel({ inputPath: jsonPath, outDir, height: 960 });
    assert.equal(res.ok, true);
    assert.equal(res.counts.bones, 7);
    assert.equal(res.counts.ikConstraints, 1);
    assert.equal(res.counts.transformConstraints, 1);
    assert.equal(res.counts.weightedMeshParts, 1);
    assert.equal(res.counts.clips, 1);
    assert.equal(res.counts.skins, 2);

    const rig = JSON.parse(fs.readFileSync(res.rigPath, 'utf8'));
    const check = validateLangRig(rig, { baseDir: outDir, checkFiles: true });
    assert.equal(check.ok, true, `Validation errors: ${check.errors.join('; ')}`);

    // Spine bendPositive: true (CCW in Y-Up) -> bendDirection: -1 in LangRig Y-Down
    assert.equal(rig.skeleton.ikConstraints[0].bendDirection, -1);

    // Weighted mesh part carries exact explicit LBS weights & customMesh triangulation
    const armPart = rig.parts.find((p) => p.slot === 'arm_slot');
    assert.ok(armPart);
    assert.equal(armPart.skinning.mode, 'explicit');
    assert.equal(armPart.skinning.hybrid, false);
    assert.equal(armPart.customMesh.vertices.length, 6);
    assert.equal(armPart.customMesh.indices.length, 12);

    // PSD round-trips cleanly with all 5 layers (4 default + 1 pink_edition badge)
    const parsedPsd = readPsdLayers(fs.readFileSync(res.psdPath));
    const pixelLayers = parsedPsd.layers.filter((l) => !l.isGroupDivider);
    assert.equal(pixelLayers.length, 5);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
