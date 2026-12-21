import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { TOOLS } from '../scripts/agent-mcp-server.mjs';
import { validateLangRig } from '../scripts/l2rig-core.mjs';
import { writePsdFromLayers } from '../scripts/psd-codec.mjs';
import { buildLangRigFromPsdBuffer, importPsdModel } from '../scripts/psd-importer.mjs';

function makeSolidRgba(w, h, r, g, b, a = 255) {
  const out = new Uint8Array(w * h * 4);
  for (let i = 0; i < w * h; i++) {
    out[i * 4] = r;
    out[i * 4 + 1] = g;
    out[i * 4 + 2] = b;
    out[i * 4 + 3] = a;
  }
  return out;
}

function createCharacterPsdBuffer() {
  return writePsdFromLayers({
    width: 600,
    height: 1000,
    layers: [
      {
        name: '后发',
        folderPath: ['Character', 'Hair'],
        left: 140,
        top: 80,
        width: 320,
        height: 460,
        opacity: 1,
        visible: true,
        rgba: makeSolidRgba(320, 460, 40, 50, 70),
      },
      {
        name: 'Body_Torso',
        folderPath: ['Character', 'Body'],
        left: 190,
        top: 410,
        width: 220,
        height: 420,
        opacity: 1,
        visible: true,
        rgba: makeSolidRgba(220, 420, 80, 120, 140),
      },
      {
        name: '脸底',
        folderPath: ['Character', 'Face'],
        left: 200,
        top: 160,
        width: 200,
        height: 220,
        opacity: 1,
        visible: true,
        rgba: makeSolidRgba(200, 220, 255, 232, 218),
      },
      {
        name: 'Eye_L_Sclera',
        folderPath: ['Character', 'Face', 'Eyes'],
        left: 315,
        top: 235,
        width: 44,
        height: 36,
        opacity: 1,
        visible: true,
        rgba: makeSolidRgba(44, 36, 255, 255, 255),
      },
      {
        name: 'Eye_L_Iris',
        folderPath: ['Character', 'Face', 'Eyes'],
        left: 325,
        top: 241,
        width: 24,
        height: 24,
        opacity: 1,
        visible: true,
        rgba: makeSolidRgba(24, 24, 220, 130, 30),
      },
      {
        name: 'Mouth_Closed',
        folderPath: ['Character', 'Face'],
        left: 280,
        top: 325,
        width: 40,
        height: 12,
        opacity: 1,
        visible: true,
        rgba: makeSolidRgba(40, 12, 180, 90, 90),
      },
      {
        name: '刘海',
        folderPath: ['Character', 'Hair'],
        left: 190,
        top: 130,
        width: 220,
        height: 150,
        opacity: 1,
        visible: true,
        rgba: makeSolidRgba(220, 150, 240, 244, 248),
      },
    ],
  });
}

test('buildLangRigFromPsdBuffer classifies EN/ZH PSD layers & infers anchors cleanly', () => {
  const psdBuf = createCharacterPsdBuffer();
  const { langRig, migrationReport } = buildLangRigFromPsdBuffer(psdBuf, {
    id: 'demo_psd',
    name: 'Demo PSD',
  });

  assert.equal(langRig.canvas.width, 600);
  assert.equal(langRig.canvas.height, 1000);
  assert.equal(langRig.parts.length, 7);
  assert.ok(langRig.parts.every((p) => p.clipBy === undefined || typeof p.clipBy === 'string'));
  assert.ok(langRig.parts.some((p) => p.role === 'back_hair'));
  assert.ok(langRig.parts.some((p) => p.role === 'face_base'));
  assert.ok(langRig.parts.some((p) => p.role === 'eye_L_sclera'));
  assert.ok(langRig.parts.some((p) => p.role === 'eye_L_iris'));
  assert.ok(langRig.parts.some((p) => p.role === 'mouth_closed'));
  assert.ok(langRig.parts.some((p) => p.role === 'hair_bangs'));
  assert.ok(migrationReport.summary.psdFolderGroups >= 3);
});

test('importPsdModel writes validated .l2rig.json, .psd copy, and migration report', () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'langrig-psd-imp-'));
  try {
    const srcPsd = path.join(tmpDir, 'MyAvatar.psd');
    const outDir = path.join(tmpDir, 'out');
    fs.writeFileSync(srcPsd, createCharacterPsdBuffer());

    const res = importPsdModel({ inputPath: srcPsd, outDir });
    assert.equal(res.ok, true);
    assert.equal(res.format, 'psd');
    assert.ok(fs.existsSync(res.rigPath));
    assert.ok(fs.existsSync(res.psdPath));
    assert.ok(fs.existsSync(res.reportPath));

    const rig = JSON.parse(fs.readFileSync(res.rigPath, 'utf8'));
    const check = validateLangRig(rig, { baseDir: outDir, checkFiles: true });
    assert.equal(check.ok, true, `Validation failed: ${check.errors.join('; ')}`);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('MCP server exposes rig_import_psd tool schema', () => {
  const tool = TOOLS.find((t) => t.name === 'rig_import_psd');
  assert.ok(tool, 'rig_import_psd missing from MCP TOOLS');
  assert.deepEqual(tool.inputSchema.required, ['inputPath', 'outDir']);
});
