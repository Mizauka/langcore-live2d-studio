import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import {
  INOCHI_NO_TEXTURE,
  INOCHI_TEX_PNG,
  INOCHI_TEX_TGA,
  decodeTgaRgba,
  encodePngRgba,
  importInochiModel,
  parseInochiBuffer,
  premultiplyRgba,
  unpremultiplyRgba,
  writeInochiBuffer,
} from '../scripts/inochi-codec.mjs';
import { validateLangRig } from '../scripts/l2rig-core.mjs';
import { discoverExternalExporters, runExternalExporter } from '../scripts/external-exporters.mjs';
import { readPsdLayers } from '../scripts/psd-codec.mjs';
import { decodePngRgba } from '../scripts/spine-importer.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, '..');

function makeUncompressedTga32(width, height, rgba) {
  const hdr = Buffer.alloc(18, 0);
  hdr[2] = 2; // uncompressed true-color
  hdr.writeUInt16LE(width, 12);
  hdr.writeUInt16LE(height, 14);
  hdr[16] = 32; // 32-bit BGRA
  hdr[17] = 0x28; // top-left origin + 8-bit alpha
  const body = Buffer.alloc(width * height * 4);
  for (let i = 0; i < width * height; i++) {
    body[i * 4] = rgba[i * 4 + 2]; // B
    body[i * 4 + 1] = rgba[i * 4 + 1]; // G
    body[i * 4 + 2] = rgba[i * 4]; // R
    body[i * 4 + 3] = rgba[i * 4 + 3]; // A
  }
  return Buffer.concat([hdr, body]);
}

test('encodePngRgba & decodePngRgba round-trip exact RGBA pixels losslessly', () => {
  const w = 16;
  const h = 12;
  const rgba = new Uint8Array(w * h * 4);
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      const i = (y * w + x) * 4;
      rgba[i] = (x * 17) & 0xff;
      rgba[i + 1] = (y * 23) & 0xff;
      rgba[i + 2] = ((x + y) * 11) & 0xff;
      rgba[i + 3] = x === 0 ? 0 : 255;
    }
  }
  const png = encodePngRgba(rgba, w, h);
  assert.equal(png[0], 0x89);
  const decoded = decodePngRgba(png);
  assert.equal(decoded.width, w);
  assert.equal(decoded.height, h);
  assert.deepEqual(decoded.rgba, rgba);
});

test('decodeTgaRgba decodes 32-bit BGRA TGA cleanly and parseInochiBuffer parses third-party .inx with TGA + masks', () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'langrig-inx-tga-'));
  try {
    const faceRgba = new Uint8Array(64 * 64 * 4);
    const blushRgba = new Uint8Array(32 * 16 * 4);
    for (let i = 0; i < 64 * 64; i++) {
      faceRgba[i * 4] = 250;
      faceRgba[i * 4 + 1] = 220;
      faceRgba[i * 4 + 2] = 200;
      faceRgba[i * 4 + 3] = 255;
    }
    for (let i = 0; i < 32 * 16; i++) {
      blushRgba[i * 4] = 240;
      blushRgba[i * 4 + 1] = 100;
      blushRgba[i * 4 + 2] = 120;
      blushRgba[i * 4 + 3] = 200;
    }

    const tgaBuf = makeUncompressedTga32(64, 64, faceRgba);
    const decTga = decodeTgaRgba(tgaBuf);
    assert.equal(decTga.width, 64);
    assert.equal(decTga.height, 64);
    assert.deepEqual(decTga.rgba, faceRgba);

    const pngBuf = encodePngRgba(blushRgba, 32, 16);
    const inxBuf = writeInochiBuffer({
      puppet: {
        meta: { name: 'ThirdPartyPuppet', version: '1.0.0', artist: 'OpenArtist' },
        physics: { pixelsPerMeter: 1000, gravity: 9.8 },
        nodes: {
          uuid: 1,
          name: 'Root',
          type: 'Node',
          enabled: true,
          zsort: 0,
          transform: { trans: [0, 0, 0], rot: [0, 0, 0], scale: [1, 1] },
          children: [
            {
              uuid: 100,
              name: 'FaceBase',
              type: 'Part',
              enabled: true,
              zsort: 5,
              transform: { trans: [0, 0, 0], rot: [0, 0, 0], scale: [1, 1] },
              textures: [0, -1, -1],
              blend_mode: 'Normal',
              opacity: 1.0,
              masks: [],
            },
            {
              uuid: 101,
              name: 'CheekBlush',
              type: 'Part',
              enabled: true,
              zsort: 1,
              transform: { trans: [0, 8, 0], rot: [0, 0, 0], scale: [1, 1] },
              textures: [1, -1, -1],
              blend_mode: 'Multiply',
              opacity: 0.75,
              masks: [{ source: 100, mode: 'Mask' }],
            },
            {
              uuid: 102,
              name: 'HairPhys',
              type: 'SimplePhysics',
              enabled: true,
              gravity: 1.0,
              length: 120,
              frequency: 1.5,
              angle_damping: 0.4,
              length_damping: 0.5,
            },
          ],
        },
        param: [],
      },
      textures: [
        { encoding: INOCHI_TEX_TGA, data: tgaBuf },
        { encoding: INOCHI_TEX_PNG, data: pngBuf },
      ],
    });

    assert.equal(inxBuf.subarray(0, 8).toString('ascii'), 'TRNSRTS\0');
    const parsed = parseInochiBuffer(inxBuf);
    assert.equal(parsed.textures.length, 2);
    assert.equal(parsed.textures[0].encoding, INOCHI_TEX_TGA);
    assert.equal(parsed.textures[1].encoding, INOCHI_TEX_PNG);

    const inxPath = path.join(tmpDir, 'third_party.inx');
    fs.writeFileSync(inxPath, inxBuf);
    const outDir = path.join(tmpDir, 'imported');
    const res = importInochiModel({ inputPath: inxPath, outDir, height: 512 });

    assert.equal(res.ok, true);
    assert.equal(res.summary.importedParts, 2);
    assert.equal(res.summary.inochiPhysicsNodes, 1);

    const rig = JSON.parse(fs.readFileSync(res.rigPath, 'utf8'));
    assert.equal(validateLangRig(rig).ok, true);
    const blush = rig.parts.find((p) => p.id === 'CheekBlush');
    assert.ok(blush, 'Expected CheekBlush part with preserved case');
    assert.equal(blush.blendMode, 'multiply');
    assert.equal(blush.clipBy, 'FaceBase');
    assert.equal(blush.role, 'FACE_BASE');
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('importInochiModel unpremultiplies premultiplied .inx/.inp textures cleanly back to straight RGBA PSD layers', () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'langrig-inx-premul-'));
  try {
    const pmSample = premultiplyRgba(new Uint8Array([160, 155, 143, 0, 200, 100, 50, 128, 255, 128, 64, 255]));
    assert.deepEqual([...pmSample.subarray(0, 4)], [0, 0, 0, 0]);
    assert.ok(pmSample[4] <= pmSample[7] && pmSample[5] <= pmSample[7] && pmSample[6] <= pmSample[7]);
    const upmSample = unpremultiplyRgba(pmSample);
    assert.deepEqual([...upmSample.subarray(0, 4)], [0, 0, 0, 0]);
    assert.deepEqual([...upmSample.subarray(8, 12)], [255, 128, 64, 255]);

    const w = 32;
    const h = 32;
    const straight = new Uint8Array(w * h * 4);
    for (let i = 0; i < w * h; i++) {
      straight[i * 4 + 0] = 200;
      straight[i * 4 + 1] = 100;
      straight[i * 4 + 2] = 60;
      straight[i * 4 + 3] = 128;
    }
    const pngPremul = encodePngRgba(premultiplyRgba(straight), w, h);
    const inpPath = path.join(tmpDir, 'premul_puppet.inp');
    fs.writeFileSync(
      inpPath,
      writeInochiBuffer({
        puppet: {
          meta: { name: 'PremulPuppet', version: '1.0.0', artist: 'OpenArtist' },
          physics: { pixelsPerMeter: 1000, gravity: 9.8 },
          nodes: {
            uuid: 1,
            name: 'Root',
            type: 'Node',
            enabled: true,
            zsort: 0,
            transform: { trans: [0, 0, 0], rot: [0, 0, 0], scale: [1, 1] },
            children: [
              {
                uuid: 10,
                name: 'Head',
                type: 'Node',
                enabled: true,
                zsort: 0,
                transform: { trans: [0, 0, 0], rot: [0, 0, 0], scale: [1, 1] },
                children: [
                  {
                    uuid: 100,
                    name: 'eye_L_iris',
                    type: 'Part',
                    enabled: true,
                    zsort: 2,
                    transform: { trans: [0, 0, 0], rot: [0, 0, 0], scale: [1, 1] },
                    textures: [0, INOCHI_NO_TEXTURE, INOCHI_NO_TEXTURE],
                    blend_mode: 'Normal',
                    opacity: 1.0,
                    masks: [],
                  },
                ],
              },
            ],
          },
          param: [],
        },
        textures: [{ encoding: INOCHI_TEX_PNG, data: pngPremul }],
      })
    );

    const outDir = path.join(tmpDir, 'imported');
    const res = importInochiModel({ inputPath: inpPath, outDir, height: 512 });
    assert.equal(res.ok, true);
    assert.equal(res.sourceFormat, 'inochi2d-inp');
    assert.equal(res.summary.importedParts, 1);

    const rig = JSON.parse(fs.readFileSync(res.rigPath, 'utf8'));
    assert.equal(validateLangRig(rig).ok, true);
    const iris = rig.parts.find((p) => p.id === 'eye_L_iris');
    assert.ok(iris, 'Expected preserved case ID eye_L_iris');
    assert.equal(iris.role, 'EYE_IRIS');

    const psd = readPsdLayers(fs.readFileSync(res.psdPath));
    const layer = psd.layers.find((l) => l.name === 'eye_L_iris');
    assert.ok(layer && layer.rgba, 'Expected eye_L_iris PSD layer with RGBA data');
    const mid = ((Math.floor(layer.height / 2) * layer.width) + Math.floor(layer.width / 2)) * 4;
    // Unpremultiplied center pixel should be restored close to straight RGBA (200, 100, 60, 128)
    assert.ok(Math.abs(layer.rgba[mid] - 200) <= 6, `Expected R~200, got ${layer.rgba[mid]}`);
    assert.ok(Math.abs(layer.rgba[mid + 1] - 100) <= 6, `Expected G~100, got ${layer.rgba[mid + 1]}`);
    assert.ok(Math.abs(layer.rgba[mid + 2] - 60) <= 6, `Expected B~60, got ${layer.rgba[mid + 2]}`);
    assert.ok(Math.abs(layer.rgba[mid + 3] - 128) <= 6, `Expected A~128, got ${layer.rgba[mid + 3]}`);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('External exporter plugin discovery & execution works cleanly via exporter.plugin.json', () => {
  const qitideRig = path.join(REPO_ROOT, 'models', 'qitide', 'qitide.l2rig.json');
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'langrig-ext-plugin-'));
  try {
    const pluginDir = path.join(tmpDir, 'mock-exporter');
    fs.mkdirSync(pluginDir, { recursive: true });
    const runnerPath = path.join(pluginDir, 'run.mjs');
    fs.writeFileSync(
      runnerPath,
      `import fs from 'node:fs';
import path from 'node:path';
const args = process.argv.slice(2);
const outIdx = args.indexOf('--out');
const outDir = outIdx >= 0 ? args[outIdx + 1] : '.';
fs.mkdirSync(outDir, { recursive: true });
const outFile = path.join(outDir, 'echo.json');
fs.writeFileSync(outFile, JSON.stringify({ argv: args }), 'utf8');
console.log(JSON.stringify({ ok: true, outPath: outDir, echoFile: outFile, argCount: args.length }));
`,
      'utf8'
    );
    fs.writeFileSync(
      path.join(pluginDir, 'exporter.plugin.json'),
      JSON.stringify(
        {
          schema: 'langrig-exporter-plugin/v1',
          id: 'mock-echo',
          name: 'Mock Echo Exporter',
          nameZh: '测试回显导出插件',
          outputType: 'directory',
          command: process.execPath,
          args: [runnerPath, '--input', '{input}', '--out', '{outPath}'],
          idFlag: '--id',
          options: [
            { key: 'quality', type: 'select', flag: '--quality', choices: ['low', 'high'], default: 'high' },
            { key: 'includePhysics', type: 'bool', flag: '--no-physics', invertBool: true, default: true },
          ],
        },
        null,
        2
      ),
      'utf8'
    );

    const discovered = discoverExternalExporters({ repoRoot: tmpDir, extraPaths: [tmpDir] });
    const mock = discovered.find((p) => p.id === 'mock-echo');
    assert.ok(mock, 'Expected mock-echo plugin to be discovered');
    assert.equal(mock.available, true);

    const outDir = path.join(tmpDir, 'export_out');
    const res = runExternalExporter({
      pluginId: 'mock-echo',
      inputPath: qitideRig,
      outPath: outDir,
      id: 'qitide_test',
      options: { quality: 'low', includePhysics: false },
      repoRoot: tmpDir,
      extraPaths: [tmpDir],
    });
    assert.equal(res.ok, true);
    assert.equal(res.pluginId, 'mock-echo');
    const echo = JSON.parse(fs.readFileSync(path.join(outDir, 'echo.json'), 'utf8'));
    assert.ok(echo.argv.includes('--id'));
    assert.ok(echo.argv.includes('qitide_test'));
    assert.ok(echo.argv.includes('--quality'));
    assert.ok(echo.argv.includes('low'));
    assert.ok(echo.argv.includes('--no-physics'));
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
