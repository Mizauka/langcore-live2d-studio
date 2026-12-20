import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {
  buildLangRigFromWebgl,
  buildWebglFromLangRig,
  cloneJson,
  diffObjects,
  getByDotPath,
  parseTypedCliValue,
  setByDotPath,
  validateLangRig,
} from '../scripts/l2rig-core.mjs';
import {
  exportWebglPackToLangRig,
  importLangRigToWebglPack,
} from '../scripts/l2rig-convert.mjs';
import { readPsdLayers, writePsdFromLayers } from '../scripts/psd-codec.mjs';

const REPO_ROOT = path.resolve(new URL('..', import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '$1'));

test('LangRig v1 lossless bidirectional round-trip: WebGL pack + rig -> LangRig -> WebGL pack + rig', () => {
  const origPack = JSON.parse(
    fs.readFileSync(path.join(REPO_ROOT, 'src', 'characters', 'qitide', 'pack.json'), 'utf8')
  );
  const origRig = JSON.parse(
    fs.readFileSync(path.join(REPO_ROOT, 'public', 'characters', 'qitide', 'rig.json'), 'utf8')
  );

  const { langRig, head9Axis } = buildLangRigFromWebgl(origPack, origRig, {
    splitHead9Axis: true,
  });

  assert.equal(langRig.format, 'langcore-rig');
  assert.equal(langRig.version, '1.0.0');
  assert.equal(langRig.sourcePsd, 'qitide.psd');
  assert.equal(langRig.head9AxisRef, 'head9axis.json');
  assert.equal(langRig.head9Axis, undefined);
  assert.ok(head9Axis && Object.keys(head9Axis.parts).length === 40);
  assert.equal(langRig.kinematics.neck.rollFollow, 0.08);
  assert.equal(langRig.kinematics.hair.backGravityRelax, 0.80);
  assert.equal(langRig.kinematics.mouth.mode, 'continuous-bend');
  assert.equal(langRig.kinematics.mouth.noTeeth, true);
  assert.equal(langRig.parts.length, origRig.parts.length);
  assert.ok(langRig.parts.every((p) => p.layer === p.id && typeof p.role === 'string'));

  const validation = validateLangRig(langRig, { externalHead9Axis: head9Axis });
  assert.equal(validation.ok, true, validation.errors.join('; '));

  const { pack: restoredPack, rig: restoredRig } = buildWebglFromLangRig(langRig, head9Axis);
  assert.deepEqual(restoredPack, origPack);
  assert.deepEqual(restoredRig, origRig);
});

test('LangRig v1 disk export + import round-trip packs editable PSD (no loose parts/) and restores WebGL files identically', () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'langrig-rt-'));
  try {
    const exportedDir = path.join(tmpDir, 'exported-model');
    const expRes = exportWebglPackToLangRig('qitide', { outDir: exportedDir });
    assert.equal(expRes.partCount, 83);
    assert.equal(expRes.copiedTextures, 83);
    assert.ok(fs.existsSync(expRes.l2rigPath));
    assert.ok(fs.existsSync(expRes.head9AxisPath));
    assert.ok(expRes.sourcePsdPath && fs.existsSync(expRes.sourcePsdPath));
    assert.equal(fs.existsSync(path.join(exportedDir, 'parts')), false, 'Standard PSD model must not emit loose parts/ dir');

    const rePackDir = path.join(tmpDir, 're-pack');
    const rePublicDir = path.join(tmpDir, 're-public');
    const impRes = importLangRigToWebglPack(expRes.l2rigPath, {
      outPackDir: rePackDir,
      outPublicDir: rePublicDir,
    });
    assert.equal(impRes.partCount, 83);
    assert.ok(impRes.copiedTextures >= 83);

    const origPack = JSON.parse(
      fs.readFileSync(path.join(REPO_ROOT, 'src', 'characters', 'qitide', 'pack.json'), 'utf8')
    );
    const origRig = JSON.parse(
      fs.readFileSync(path.join(REPO_ROOT, 'public', 'characters', 'qitide', 'rig.json'), 'utf8')
    );
    const restoredPack = JSON.parse(fs.readFileSync(impRes.packOutPath, 'utf8'));
    const restoredRig = JSON.parse(fs.readFileSync(impRes.rigOutPath, 'utf8'));
    assert.deepEqual(restoredPack, origPack);
    assert.deepEqual(restoredRig, origRig);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('LangRig v1 validator rejects broken clipBy, out-of-range kinematics, and malformed head9Axis', () => {
  const origPack = JSON.parse(
    fs.readFileSync(path.join(REPO_ROOT, 'src', 'characters', 'qitide', 'pack.json'), 'utf8')
  );
  const origRig = JSON.parse(
    fs.readFileSync(path.join(REPO_ROOT, 'public', 'characters', 'qitide', 'rig.json'), 'utf8')
  );
  const { langRig, head9Axis } = buildLangRigFromWebgl(origPack, origRig);
  const broken = cloneJson(langRig);
  broken.kinematics.neck.rollFollow = 1.5;
  broken.parts[0].clipBy = 'non_existent_part';
  const brokenH9 = cloneJson(head9Axis);
  brokenH9.parts.face_base.right.dx = [0, 1, 2];

  const res = validateLangRig(broken, { externalHead9Axis: brokenH9 });
  assert.equal(res.ok, false);
  assert.ok(res.errors.some((e) => e.includes('rollFollow')));
  assert.ok(res.errors.some((e) => e.includes('clipBy')));
  assert.ok(res.errors.some((e) => e.includes('16-element')));
});

test('LangRig dot-path patching and semantic diff work cleanly for agents', () => {
  const origPack = JSON.parse(
    fs.readFileSync(path.join(REPO_ROOT, 'src', 'characters', 'qitide', 'pack.json'), 'utf8')
  );
  const origRig = JSON.parse(
    fs.readFileSync(path.join(REPO_ROOT, 'public', 'characters', 'qitide', 'rig.json'), 'utf8')
  );
  const { langRig } = buildLangRigFromWebgl(origPack, origRig);
  const patched = cloneJson(langRig);

  setByDotPath(patched, 'kinematics.neck.rollFollow', parseTypedCliValue('0.05'));
  setByDotPath(patched, 'parts.neck_shadow.opacity', parseTypedCliValue('0.75'));
  assert.equal(getByDotPath(patched, 'kinematics.neck.rollFollow'), 0.05);
  assert.equal(getByDotPath(patched, 'parts.neck_shadow.opacity'), 0.75);

  const changes = diffObjects(langRig, patched);
  assert.equal(changes.length, 2);
  assert.ok(changes.some((c) => c.path === 'kinematics.neck.rollFollow' && c.after === 0.05));
});

test('Bundled models/qitide/qitide.l2rig.json uses standard PSD format (no loose parts/) and passes full disk validation', () => {
  const modelDir = path.join(REPO_ROOT, 'models', 'qitide');
  const modelFile = path.join(modelDir, 'qitide.l2rig.json');
  assert.ok(fs.existsSync(modelFile), 'models/qitide/qitide.l2rig.json must exist');
  assert.ok(fs.existsSync(path.join(modelDir, 'qitide.psd')), 'models/qitide/qitide.psd must exist');
  assert.equal(fs.existsSync(path.join(modelDir, 'parts')), false, 'models/qitide/parts/ must not exist in standard PSD format');
  const langRig = JSON.parse(fs.readFileSync(modelFile, 'utf8'));
  assert.equal(langRig.sourcePsd, 'qitide.psd');
  const res = validateLangRig(langRig, { baseDir: modelDir, checkFiles: true });
  assert.equal(res.ok, true, res.errors.join('; '));
});

test('PSD codec preserves exact RGBA pixels, long/Unicode layer names, opacity, and visibility', () => {
  const rgba1 = new Uint8Array([
    255, 0, 0, 255, 0, 255, 0, 128,
    0, 0, 255, 64, 255, 255, 0, 0,
  ]);
  const rgba2 = new Uint8Array([10, 20, 30, 255, 40, 50, 60, 200]);
  const psdBuf = writePsdFromLayers({
    width: 16,
    height: 16,
    layers: [
      { name: 'very_long_part_layer_name_exceeding_31_chars_face_base', left: 2, top: 3, width: 2, height: 2, opacity: 1.0, visible: true, rgba: rgba1 },
      { name: '中文图层_hair_bangs', left: 5, top: 6, width: 2, height: 1, opacity: 0.5, visible: false, rgba: rgba2 },
    ],
  });
  const parsed = readPsdLayers(psdBuf);
  assert.equal(parsed.width, 16);
  assert.equal(parsed.height, 16);
  assert.equal(parsed.layers.length, 2);
  assert.equal(parsed.layers[0].name, 'very_long_part_layer_name_exceeding_31_chars_face_base');
  assert.equal(parsed.layers[0].visible, true);
  assert.deepEqual(Array.from(parsed.layers[0].rgba), Array.from(rgba1));
  assert.equal(parsed.layers[1].name, '中文图层_hair_bangs');
  assert.equal(parsed.layers[1].visible, false);
  assert.deepEqual(Array.from(parsed.layers[1].rgba), Array.from(rgba2));
});
