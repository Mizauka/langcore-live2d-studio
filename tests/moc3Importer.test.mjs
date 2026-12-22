import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';

import { TOOLS } from '../scripts/agent-mcp-server.mjs';
import { validateLangRig } from '../scripts/l2rig-core.mjs';
import {
  buildLangRigFromExtract,
  classifyExtractedDrawables,
  filterOverBangsDuplicates,
  mergeSkinningDrawables,
} from '../scripts/moc3-importer.mjs';
import { readPsdLayers, writePsdFromLayers } from '../scripts/psd-codec.mjs';

function makeSolidRgba(w, h, r, g, b, a = 255) {
  const buf = new Uint8Array(w * h * 4);
  for (let i = 0; i < w * h; i++) {
    buf[i * 4] = r;
    buf[i * 4 + 1] = g;
    buf[i * 4 + 2] = b;
    buf[i * 4 + 3] = a;
  }
  return buf;
}

function createSyntheticExtract() {
  // Simulates an obfuscated Japanese Cubism 5 model (ArtMesh* IDs + .cdi3.json Japanese Part names + live probes)
  return {
    schemaVersion: 1,
    cubismCoreVersion: 50000,
    mocVersion: 5,
    modelName: 'TestChan',
    inputPath: 'C:/models/TestChan.model3.json',
    rawCanvas: { width: 1000, height: 2000, originX: 500, originY: 1000, pixelsPerUnit: 500 },
    outputCanvas: { width: 500, height: 1000, scale: 0.5, offsetX: 0, offsetY: 0 },
    estimatedHeadPivot: [250, 290],
    physicsGroups: [
      { id: 'PhysicsSettingSkirt', inputParams: ['ParamBodyAngleX'], outputParams: ['ParamSkirt'] },
      { id: 'PhysicsSettingRibbon', inputParams: ['ParamBodyAngleX'], outputParams: ['ParamRibbon'] },
    ],
    expressions: [
      {
        name: 'SmileExp',
        file: 'smile.exp3.json',
        parameters: [
          { Id: 'ParamMouthForm', Value: 0.8, Blend: 'Overwrite' },
          { Id: 'ParamCheek', Value: 0.5, Blend: 'Add' },
        ],
      },
    ],
    drawables: [
      // Back hair
      {
        index: 0, id: 'ArtMesh0', parentPartId: 'PartHairBack', parentPartName: '後ろ髪',
        renderOrder: 0, drawOrder: 0, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 120, y: 60, w: 260, h: 360 },
        probes: { angleZ_pos: { rmsDisp: 24, dy: 0, dx: 0, opacity: 1, heightRatio: 1, areaRatio: 1 }, hair_back: { rmsDisp: 15, dy: 0, dx: 0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      // Skinned twintail L (2 segments to be merged!)
      {
        index: 1, id: 'ArtMesh101', parentPartId: 'ArtMesh62_Skinning', parentPartName: 'サイドアップ左(スキニング)',
        renderOrder: 1, drawOrder: 1, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 310, y: 110, w: 30, h: 60 },
        probes: { angleZ_pos: { rmsDisp: 20, dy: 0, dx: 0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      {
        index: 2, id: 'ArtMesh102', parentPartId: 'ArtMesh62_Skinning', parentPartName: 'サイドアップ左(スキニング)',
        renderOrder: 2, drawOrder: 2, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 315, y: 160, w: 35, h: 70 },
        probes: { angleZ_pos: { rmsDisp: 18, dy: 0, dx: 0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      // Body & Skirt & Ribbon & Neck & NeckShadow
      {
        index: 3, id: 'ArtMeshBody', parentPartId: 'PartBody', parentPartName: '体',
        renderOrder: 3, drawOrder: 3, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 160, y: 310, w: 180, h: 280 },
        probes: { bodyZ_pos: { rmsDisp: 12, dy: 0, dx: 0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      {
        index: 4, id: 'ArtMeshSkirt', parentPartId: 'PartBody', parentPartName: '体',
        renderOrder: 4, drawOrder: 4, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 150, y: 560, w: 200, h: 90 },
        probes: { phys_PhysicsSettingSkirt: { rmsDisp: 11, dy: 0, dx: 0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      {
        index: 5, id: 'ArtMeshNeck', parentPartId: 'PartNeck', parentPartName: '首',
        renderOrder: 5, drawOrder: 5, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 230, y: 255, w: 40, h: 55 },
        probes: { bodyZ_pos: { rmsDisp: 18, dy: 0, dx: 0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      {
        index: 6, id: 'ArtMeshNeckShad', parentPartId: 'PartBody', parentPartName: '体',
        renderOrder: 6, drawOrder: 6, defaultOpacity: 0.8, defaultVisible: true, blendMode: 'multiply',
        invertedMask: false, masks: ['ArtMeshNeck'], capturePose: 'default', extracted: true,
        bounds: { x: 232, y: 258, w: 36, h: 24 },
        probes: { bodyZ_pos: { rmsDisp: 18, dy: 0, dx: 0, opacity: 0.8, heightRatio: 1, areaRatio: 1 } },
      },
      // Face base
      {
        index: 7, id: 'ArtMeshFace', parentPartId: 'PartFace', parentPartName: '顔',
        renderOrder: 7, drawOrder: 7, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 170, y: 100, w: 160, h: 175 },
        probes: { angleZ_pos: { rmsDisp: 19, dy: 0, dx: 0, opacity: 1, heightRatio: 1, areaRatio: 1 }, angleX_pos: { rmsDisp: 12, dy: 0, dx: 12, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      // Sclera R (viewer left) & L (viewer right)
      {
        index: 8, id: 'ArtMeshEyeWR', parentPartId: 'PartEye', parentPartName: '目',
        renderOrder: 8, drawOrder: 8, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 190, y: 175, w: 36, h: 28 },
        probes: { eyeR_close: { rmsDisp: 16, dy: 12, dx: 0, opacity: 1, heightRatio: 0.12, areaRatio: 0.1 }, angleZ_pos: { rmsDisp: 20, dy: 0, dx: 0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      {
        index: 9, id: 'ArtMeshEyeWL', parentPartId: 'PartEye', parentPartName: '目',
        renderOrder: 9, drawOrder: 9, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 274, y: 175, w: 36, h: 28 },
        probes: { eyeL_close: { rmsDisp: 16, dy: 12, dx: 0, opacity: 1, heightRatio: 0.12, areaRatio: 0.1 }, angleZ_pos: { rmsDisp: 20, dy: 0, dx: 0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      // Irises + Highlights clipped to Sclera
      {
        index: 10, id: 'ArtMeshIrisR', parentPartId: 'PartEyeBall', parentPartName: '目玉',
        renderOrder: 10, drawOrder: 10, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: ['ArtMeshEyeWR'], capturePose: 'default', extracted: true,
        bounds: { x: 196, y: 176, w: 24, h: 26 },
        probes: { eyeball_x: { rmsDisp: 5.2, dx: 5.2, dy: 0, opacity: 1, heightRatio: 1, areaRatio: 1 }, eyeball_y: { rmsDisp: 3.0, dx: 0, dy: -3.0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      {
        index: 11, id: 'ArtMeshIrisL', parentPartId: 'PartEyeBall', parentPartName: '目玉',
        renderOrder: 11, drawOrder: 11, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: ['ArtMeshEyeWL'], capturePose: 'default', extracted: true,
        bounds: { x: 280, y: 176, w: 24, h: 26 },
        probes: { eyeball_x: { rmsDisp: 5.4, dx: 5.4, dy: 0, opacity: 1, heightRatio: 1, areaRatio: 1 }, eyeball_y: { rmsDisp: 3.0, dx: 0, dy: -3.0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      {
        index: 12, id: 'ArtMeshHiR', parentPartId: 'PartEyeBall', parentPartName: '目玉',
        renderOrder: 12, drawOrder: 12, defaultOpacity: 1, defaultVisible: true, blendMode: 'linear_dodge',
        invertedMask: false, masks: ['ArtMeshEyeWR'], capturePose: 'default', extracted: true,
        bounds: { x: 200, y: 180, w: 6, h: 6 },
        probes: { eyeball_x: { rmsDisp: 5.2, dx: 5.2, dy: 0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      // Upper lashes R (even with slight negative dy during close!) + Crease R + Lower lash R
      {
        index: 13, id: 'ArtMeshLashUpR', parentPartId: 'PartEye', parentPartName: '目',
        renderOrder: 13, drawOrder: 13, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 186, y: 170, w: 42, h: 20 },
        probes: { eyeR_close: { rmsDisp: 3.5, dx: 0, dy: -1.1, opacity: 0, heightRatio: 1, areaRatio: 1 } },
      },
      {
        index: 14, id: 'ArtMeshCreaseR', parentPartId: 'PartEye', parentPartName: '目',
        renderOrder: 14, drawOrder: 14, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 194, y: 165, w: 26, h: 8 },
        probes: { eyeR_close: { rmsDisp: 2.0, dx: 0, dy: -1.6, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      {
        index: 15, id: 'ArtMeshLashLoR', parentPartId: 'PartEye', parentPartName: '目',
        renderOrder: 15, drawOrder: 15, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 194, y: 198, w: 24, h: 6 },
        probes: { eyeR_close: { rmsDisp: 18.0, dx: 0, dy: -16.0, opacity: 0, heightRatio: 1, areaRatio: 1 } },
      },
      // Hidden closed eye revealed by eyeR_close
      {
        index: 16, id: 'ArtMeshClosedR', parentPartId: 'PartEye', parentPartName: '目',
        renderOrder: 16, drawOrder: 16, defaultOpacity: 0, defaultVisible: false, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'eyeR_close', extracted: true,
        bounds: { x: 188, y: 176, w: 40, h: 12 },
        probes: { eyeR_close: { rmsDisp: 0, dx: 0, dy: 0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      // Mouth cavity + tongue + closed lip
      {
        index: 17, id: 'ArtMeshMCav', parentPartId: 'PartMouth', parentPartName: '口',
        renderOrder: 17, drawOrder: 17, defaultOpacity: 0, defaultVisible: false, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'mouth_open', extracted: true,
        bounds: { x: 240, y: 235, w: 20, h: 16 },
        probes: { mouth_open: { rmsDisp: 4.5, dx: 0, dy: 0, opacity: 1, heightRatio: 2.4, areaRatio: 2.8 } },
      },
      {
        index: 18, id: 'ArtMeshMTong', parentPartId: 'PartMouth', parentPartName: '口',
        renderOrder: 18, drawOrder: 18, defaultOpacity: 0, defaultVisible: false, blendMode: 'normal',
        invertedMask: false, masks: ['ArtMeshMCav'], capturePose: 'mouth_open', extracted: true,
        bounds: { x: 242, y: 242, w: 16, h: 9 },
        probes: { mouth_open: { rmsDisp: 4.2, dx: 0, dy: 0, opacity: 1, heightRatio: 2.0, areaRatio: 2.2 } },
      },
      {
        index: 19, id: 'ArtMeshMLip', parentPartId: 'PartMouth', parentPartName: '口',
        renderOrder: 19, drawOrder: 19, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 241, y: 239, w: 18, h: 4 },
        probes: { mouth_open: { rmsDisp: 3.5, dx: 0, dy: -3.2, opacity: 1, heightRatio: 1.0, areaRatio: 1.0 } },
      },
      // Blush (cheek-probed) vs static cheek shading
      {
        index: 20, id: 'ArtMeshBlushL', parentPartId: 'PartCheek', parentPartName: '頬',
        renderOrder: 20, drawOrder: 20, defaultOpacity: 0, defaultVisible: false, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'cheek', extracted: true,
        bounds: { x: 270, y: 206, w: 38, h: 24 },
        probes: { cheek: { rmsDisp: 0, dx: 0, dy: 0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      {
        index: 21, id: 'ArtMeshCheekStaticL', parentPartId: 'PartCheek', parentPartName: '頬',
        renderOrder: 21, drawOrder: 21, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 270, y: 206, w: 38, h: 24 },
        probes: {},
      },
      // Bangs with inverted eye mask + translucent _2 over-bangs duplicate!
      {
        index: 22, id: 'ArtMeshBangs1', parentPartId: 'PartHairFront', parentPartName: '前髪',
        renderOrder: 22, drawOrder: 22, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: true, masks: ['ArtMeshEyeWL'], capturePose: 'default', extracted: true,
        bounds: { x: 220, y: 80, w: 60, h: 120 },
        probes: { angleZ_pos: { rmsDisp: 26, dy: 0, dx: 0, opacity: 1, heightRatio: 1, areaRatio: 1 }, hair_front: { rmsDisp: 9, dy: 0, dx: 0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
      {
        index: 23, id: 'ArtMeshBangs1_2', parentPartId: 'PartHairFront', parentPartName: '前髪',
        renderOrder: 23, drawOrder: 23, defaultOpacity: 0.5, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: ['ArtMeshEyeWL'], capturePose: 'default', extracted: true,
        bounds: { x: 220, y: 80, w: 60, h: 120 },
        probes: { angleZ_pos: { rmsDisp: 26, dy: 0, dx: 0, opacity: 0.5, heightRatio: 1, areaRatio: 1 } },
      },
      // Brow L
      {
        index: 24, id: 'ArtMeshBrowL', parentPartId: 'PartBrow', parentPartName: 'まゆ毛',
        renderOrder: 24, drawOrder: 24, defaultOpacity: 1, defaultVisible: true, blendMode: 'normal',
        invertedMask: false, masks: [], capturePose: 'default', extracted: true,
        bounds: { x: 272, y: 150, w: 36, h: 10 },
        probes: { browL_y: { rmsDisp: 6.0, dx: 0, dy: -6.0, opacity: 1, heightRatio: 1, areaRatio: 1 } },
      },
    ],
  };
}

test('mergeSkinningDrawables merges segmented Cubism skinning chains into one RGBA strand', () => {
  const data = createSyntheticExtract();
  const { drawables, mergedBuffers, mergeNotes } = mergeSkinningDrawables(data.drawables, (d) =>
    makeSolidRgba(d.bounds.w, d.bounds.h, 120, 90, 70, 255)
  );
  assert.equal(mergeNotes.length, 1);
  assert.equal(mergeNotes[0].segmentCount, 2);
  const merged = drawables.find((d) => d.id === 'ArtMesh62_Skinning_merged');
  assert.ok(merged);
  assert.deepEqual(merged.bounds, { x: 310, y: 110, w: 40, h: 120 });
  const rgba = mergedBuffers.get(merged.id);
  assert.equal(rgba.length, 40 * 120 * 4);
  // Top segment pixel (local 2, 2) and bottom segment pixel (local 35, 115) should both be opaque
  assert.equal(rgba[(2 * 40 + 2) * 4 + 3], 255);
  assert.equal(rgba[(115 * 40 + 35) * 4 + 3], 255);
});

test('filterOverBangsDuplicates removes Cubism translucent _2 overlay duplicates', () => {
  const data = createSyntheticExtract();
  const { drawables, skipped } = filterOverBangsDuplicates(data.drawables);
  assert.equal(skipped.length, 1);
  assert.equal(skipped[0].id, 'ArtMeshBangs1_2');
  assert.equal(skipped[0].baseId, 'ArtMeshBangs1');
  assert.ok(!drawables.some((d) => d.id === 'ArtMeshBangs1_2'));
});

test('classifyExtractedDrawables accurately maps Japanese/obfuscated drawables via probes & clip graph', () => {
  const data = createSyntheticExtract();
  const { drawables: merged } = mergeSkinningDrawables(data.drawables, null);
  const { drawables: clean } = filterOverBangsDuplicates(merged);
  const res = classifyExtractedDrawables(data, clean);

  const byCubism = new Map(res.reportParts.map((r) => [r.cubismId, r]));
  assert.equal(byCubism.get('ArtMesh0').langRigId, 'back_hair');
  assert.equal(byCubism.get('ArtMesh62_Skinning_merged').langRigId, 'twintail_L');
  assert.equal(byCubism.get('ArtMeshBody').langRigId, 'jacket_torso');
  assert.equal(byCubism.get('ArtMeshSkirt').langRigId, 'skirt_pleated');
  assert.equal(byCubism.get('ArtMeshNeck').langRigId, 'body_inner');
  assert.equal(byCubism.get('ArtMeshNeckShad').langRigId, 'neck_shadow');
  assert.equal(byCubism.get('ArtMeshNeckShad').clipBy, 'body_inner');
  assert.equal(byCubism.get('ArtMeshNeckShad').blendMode, 'multiply');
  assert.equal(byCubism.get('ArtMeshFace').langRigId, 'face_base');
  assert.equal(byCubism.get('ArtMeshEyeWR').langRigId, 'eye_R_sclera');
  assert.equal(byCubism.get('ArtMeshEyeWL').langRigId, 'eye_L_sclera');
  assert.equal(byCubism.get('ArtMeshIrisR').langRigId, 'eye_R_iris');
  assert.equal(byCubism.get('ArtMeshIrisR').clipBy, 'eye_R_sclera');
  assert.equal(byCubism.get('ArtMeshHiR').langRigId, 'eye_R_highlight_main');
  assert.equal(byCubism.get('ArtMeshHiR').blendMode, 'linear_dodge');
  // Upper lash R with negative closeProbe.dy MUST still classify as upper lash, NOT lower lash!
  assert.equal(byCubism.get('ArtMeshLashUpR').langRigId, 'eye_R_lashes_upper');
  assert.equal(byCubism.get('ArtMeshCreaseR').langRigId, 'eye_R_crease');
  assert.equal(byCubism.get('ArtMeshLashLoR').langRigId, 'eye_R_lashes_lower');
  assert.equal(byCubism.get('ArtMeshClosedR').langRigId, 'eye_R_closed');
  assert.equal(byCubism.get('ArtMeshMCav').langRigId, 'mouth_cavity');
  assert.equal(byCubism.get('ArtMeshMTong').langRigId, 'mouth_tongue');
  assert.equal(byCubism.get('ArtMeshMTong').clipBy, 'mouth_cavity');
  assert.equal(byCubism.get('ArtMeshMLip').langRigId, 'mouth_closed');
  assert.equal(byCubism.get('ArtMeshBlushL').langRigId, 'blush_L');
  assert.equal(byCubism.get('ArtMeshCheekStaticL').langRigId, 'face_cheek_L');
  assert.equal(byCubism.get('ArtMeshBrowL').langRigId, 'brow_L');
  // Inverted Cubism mask on bangs MUST NOT become clipBy!
  assert.equal(byCubism.get('ArtMeshBangs1').langRigId, 'hair_bangs');
  assert.equal(byCubism.get('ArtMeshBangs1').clipBy, null);
  assert.ok(res.warnings.some((w) => w.includes('inverted Cubism mask')));
  // Empirical eye gaze travel extracted from iris probes
  assert.ok(res.render.eyeGaze.irisX >= 5.0 && res.render.eyeGaze.irisX <= 5.6);
});

test('buildLangRigFromExtract produces schema-valid .l2rig.json and round-trip readable .psd', () => {
  const data = createSyntheticExtract();
  const { langRig, psdLayers, migrationReport, modelId, psdFileName } = buildLangRigFromExtract(data, {
    id: 'test_chan',
    name: 'Test Chan',
    loadRgbaFn: (d) => makeSolidRgba(d.bounds.w, d.bounds.h, 200, 150, 140, 255),
  });

  assert.equal(modelId, 'test_chan');
  assert.equal(psdFileName, 'test_chan.psd');
  assert.equal(migrationReport.summary.mergedSkinningGroups, 1);
  assert.equal(migrationReport.summary.deduplicatedOverBangsOverlays, 1);
  assert.ok(langRig.expressions.some((e) => e.id === 'smileexp'));
  // Imported .moc3 models must NOT include fabricated hardcoded QiTide/generic expressions!
  assert.ok(!langRig.expressions.some((e) => e.id === 'happy'));
  assert.ok(!langRig.expressions.some((e) => e.id === 'surprised'));

  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'langrig-moc3-test-'));
  try {
    const psdBuf = writePsdFromLayers({
      width: langRig.canvas.width,
      height: langRig.canvas.height,
      layers: psdLayers,
    });
    fs.writeFileSync(path.join(tmpDir, psdFileName), psdBuf);
    fs.writeFileSync(path.join(tmpDir, `${modelId}.l2rig.json`), JSON.stringify(langRig, null, 2));

    const check = validateLangRig(langRig, { baseDir: tmpDir, checkFiles: true });
    assert.equal(check.ok, true, `Validation failed: ${check.errors.join('; ')}`);

    const parsedPsd = readPsdLayers(psdBuf);
    assert.equal(parsedPsd.width, 500);
    assert.equal(parsedPsd.height, 1000);
    const pixelLayers = parsedPsd.layers.filter((l) => !l.isGroupDivider);
    const folderDividers = parsedPsd.layers.filter((l) => l.isGroupDivider);
    assert.equal(pixelLayers.length, langRig.parts.length);
    assert.ok(folderDividers.length >= 2, 'Expected Photoshop lsct folder hierarchy records');
    assert.ok(migrationReport.summary.psdFolderGroups >= 2);
    // Inverted mask on bangs (ArtMeshBangs1 masked by ArtMeshEyeWL) emits native Photoshop Layer User Mask (channel -2)
    assert.ok(migrationReport.summary.psdUserMasks >= 1);
    const bangsLayer = pixelLayers.find((l) => l.name === 'hair_bangs');
    assert.ok(bangsLayer?.userMask, 'Expected native Photoshop userMask on inverted-mask bangs layer');
    assert.equal(bangsLayer.userMask.invert, true);
    assert.equal(bangsLayer.userMask.defaultColor, 255);
    assert.equal(bangsLayer.userMask.width, 60);
    assert.equal(bangsLayer.userMask.height, 120);
    assert.ok(bangsLayer.folderPath.length >= 1);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('writePsdFromLayers & readPsdLayers round-trip nested Photoshop folders and native user masks', () => {
  const maskPlane = new Uint8Array(16 * 16);
  for (let y = 4; y < 12; y++) {
    for (let x = 4; x < 12; x++) maskPlane[y * 16 + x] = 255;
  }
  const psdBuf = writePsdFromLayers({
    width: 32,
    height: 32,
    layers: [
      {
        name: 'base',
        folderPath: ['Character', 'Body'],
        left: 0,
        top: 0,
        width: 16,
        height: 16,
        opacity: 1,
        visible: true,
        rgba: makeSolidRgba(16, 16, 40, 80, 120, 255),
      },
      {
        name: 'accent',
        folderPath: ['Character', 'Face', 'Eyes'],
        left: 4,
        top: 4,
        width: 16,
        height: 16,
        opacity: 0.85,
        visible: true,
        blendMode: 'multiply',
        userMask: { left: 4, top: 4, width: 16, height: 16, defaultColor: 0, invert: false, data: maskPlane },
        rgba: makeSolidRgba(16, 16, 255, 128, 64, 255),
      },
    ],
  });
  const parsed = readPsdLayers(psdBuf);
  const px = parsed.layers.filter((l) => !l.isGroupDivider);
  assert.equal(px.length, 2);
  assert.deepEqual(px[0].folderPath, ['Character', 'Body']);
  assert.deepEqual(px[1].folderPath, ['Character', 'Face', 'Eyes']);
  assert.equal(px[1].blendMode, 'multiply');
  assert.ok(px[1].userMask);
  assert.equal(px[1].userMask.invert, false);
  assert.equal(px[1].userMask.defaultColor, 0);
  assert.deepEqual(px[1].userMask.data, maskPlane);
});

test('MCP server exposes rig_import_moc3 (with Zero-DLL backend option) and Phase D skeleton tools', () => {
  const moc3Tool = TOOLS.find((t) => t.name === 'rig_import_moc3');
  assert.ok(moc3Tool, 'rig_import_moc3 missing from MCP TOOLS');
  assert.deepEqual(moc3Tool.inputSchema.required, ['inputPath', 'outDir']);
  assert.deepEqual(moc3Tool.inputSchema.properties.backend.enum, ['auto', 'native', 'cubism-core']);

  const spineTool = TOOLS.find((t) => t.name === 'rig_import_spine');
  assert.ok(spineTool, 'rig_import_spine missing from MCP TOOLS');
  assert.deepEqual(spineTool.inputSchema.required, ['inputPath', 'outDir']);

  assert.equal(
    TOOLS.find((t) => t.name === 'rig_export_moc3'),
    undefined,
    'rig_export_moc3 must remain excluded from the public open-format repo'
  );
  const inochiImportTool = TOOLS.find((t) => t.name === 'rig_import_inochi');
  assert.ok(inochiImportTool, 'rig_import_inochi missing from MCP TOOLS');
  assert.deepEqual(inochiImportTool.inputSchema.required, ['inputPath', 'outDir']);

  assert.equal(
    TOOLS.find((t) => t.name === 'rig_export_inochi'),
    undefined,
    'rig_export_inochi was removed (import-only Inochi2D support)'
  );
  const l2rigExportTool = TOOLS.find((t) => t.name === 'rig_export_l2rig');
  assert.ok(l2rigExportTool, 'rig_export_l2rig missing from MCP TOOLS');
  assert.deepEqual(l2rigExportTool.inputSchema.required, ['outPath']);

  assert.ok(TOOLS.find((t) => t.name === 'rig_set_skeleton'), 'rig_set_skeleton missing from MCP TOOLS');
  assert.ok(TOOLS.find((t) => t.name === 'rig_play_clip'), 'rig_play_clip missing from MCP TOOLS');
  assert.ok(TOOLS.find((t) => t.name === 'rig_control_motion'), 'rig_control_motion missing from MCP TOOLS');
});
