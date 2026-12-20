import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {
  cloneJson,
  diffObjects,
  getByDotPath,
  loadLangRigFile,
  parseTypedCliValue,
  setByDotPath,
  validateLangRig,
} from '../scripts/l2rig-core.mjs';
import { readPsdLayers, writePsdFromLayers } from '../scripts/psd-codec.mjs';

const REPO_ROOT = path.resolve(new URL('..', import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '$1'));
const QITIDE_DIR = path.join(REPO_ROOT, 'models', 'qitide');
const QITIDE_RIG = path.join(QITIDE_DIR, 'qitide.l2rig.json');

test('Bundled models/qitide/qitide.l2rig.json uses standard PSD format (no loose parts/) and passes full disk validation', () => {
  assert.ok(fs.existsSync(QITIDE_RIG), 'models/qitide/qitide.l2rig.json must exist');
  assert.ok(fs.existsSync(path.join(QITIDE_DIR, 'qitide.psd')), 'models/qitide/qitide.psd must exist');
  assert.equal(
    fs.existsSync(path.join(QITIDE_DIR, 'parts')),
    false,
    'models/qitide/parts/ must not exist in standard PSD format'
  );

  const { langRig, externalHead9Axis } = loadLangRigFile(QITIDE_RIG);
  assert.equal(langRig.format, 'langcore-rig');
  assert.equal(langRig.version, '1.0.0');
  assert.equal(langRig.sourcePsd, 'qitide.psd');
  assert.equal(langRig.head9AxisRef, 'head9axis.json');
  assert.ok(externalHead9Axis && Object.keys(externalHead9Axis.parts).length === 40);
  assert.equal(langRig.parts.length, 83);
  assert.ok(langRig.parts.every((p) => p.layer === p.id && typeof p.role === 'string'));

  const res = validateLangRig(langRig, { baseDir: QITIDE_DIR, checkFiles: true, externalHead9Axis });
  assert.equal(res.ok, true, res.errors.join('; '));
});

test('LangRig v1 validator rejects broken clipBy, out-of-range kinematics, missing PSD, and malformed head9Axis', () => {
  const { langRig, externalHead9Axis } = loadLangRigFile(QITIDE_RIG);
  const broken = cloneJson(langRig);
  broken.sourcePsd = 'does_not_exist.psd';
  broken.kinematics.neck.rollFollow = 1.5;
  broken.parts[0].clipBy = 'non_existent_part';
  broken.parts[1].blendMode = 'not_a_real_blend_mode';
  const brokenH9 = cloneJson(externalHead9Axis);
  brokenH9.parts.face_base.right.dx = [0, 1, 2];

  const res = validateLangRig(broken, {
    baseDir: QITIDE_DIR,
    checkFiles: true,
    externalHead9Axis: brokenH9,
  });
  assert.equal(res.ok, false);
  assert.ok(res.errors.some((e) => e.includes('sourcePsd')));
  assert.ok(res.errors.some((e) => e.includes('rollFollow')));
  assert.ok(res.errors.some((e) => e.includes('clipBy')));
  assert.ok(res.errors.some((e) => e.includes('blendMode')));
  assert.ok(res.errors.some((e) => e.includes('16-element')));
});

test('LangRig dot-path patching and semantic diff work cleanly for agents', () => {
  const { langRig } = loadLangRigFile(QITIDE_RIG);
  const patched = cloneJson(langRig);

  setByDotPath(patched, 'kinematics.neck.rollFollow', parseTypedCliValue('0.05'));
  setByDotPath(patched, 'parts.neck_shadow.opacity', parseTypedCliValue('0.75'));
  assert.equal(getByDotPath(patched, 'kinematics.neck.rollFollow'), 0.05);
  assert.equal(getByDotPath(patched, 'parts.neck_shadow.opacity'), 0.75);

  const changes = diffObjects(langRig, patched);
  assert.equal(changes.length, 2);
  assert.ok(changes.some((c) => c.path === 'kinematics.neck.rollFollow' && c.after === 0.05));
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
      {
        name: 'very_long_part_layer_name_exceeding_31_chars_face_base',
        left: 2,
        top: 3,
        width: 2,
        height: 2,
        opacity: 1.0,
        visible: true,
        blendMode: 'multiply',
        rgba: rgba1,
      },
      {
        name: '中文图层_hair_bangs',
        left: 5,
        top: 6,
        width: 2,
        height: 1,
        opacity: 0.5,
        visible: false,
        blendMode: 'linear_dodge',
        rgba: rgba2,
      },
    ],
  });
  const parsed = readPsdLayers(psdBuf);
  assert.equal(parsed.width, 16);
  assert.equal(parsed.height, 16);
  assert.equal(parsed.layers.length, 2);
  assert.equal(parsed.layers[0].name, 'very_long_part_layer_name_exceeding_31_chars_face_base');
  assert.equal(parsed.layers[0].visible, true);
  assert.equal(parsed.layers[0].blendMode, 'multiply');
  assert.deepEqual(Array.from(parsed.layers[0].rgba), Array.from(rgba1));
  assert.equal(parsed.layers[1].name, '中文图层_hair_bangs');
  assert.equal(parsed.layers[1].visible, false);
  assert.equal(parsed.layers[1].blendMode, 'linear_dodge');
  assert.deepEqual(Array.from(parsed.layers[1].rgba), Array.from(rgba2));
});
