import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';

import {
  PARAM_COLUMNS,
  PRESETS,
  evaluatePresetFrame,
  exportAllPresets,
} from '../benchmarks/stream-motion-presets.mjs';

test('stream-motion-presets defines 5 distinct daily live-stream presets', () => {
  assert.equal(PRESETS.length, 5);
  const ids = PRESETS.map((p) => p.id);
  assert.deepEqual(ids, [
    '01_chat_idle',
    '02_talk_show',
    '03_gaming_react',
    '04_singing_live',
    '05_extreme_stress',
  ]);
});

test('exportAllPresets produces deterministic finite CSV and VTS NDJSON tracks', () => {
  const dirA = fs.mkdtempSync(path.join(os.tmpdir(), 'qitide-presets-a-'));
  const dirB = fs.mkdtempSync(path.join(os.tmpdir(), 'qitide-presets-b-'));
  try {
    const resA = exportAllPresets(dirA, 2, 60);
    const resB = exportAllPresets(dirB, 2, 60);
    assert.equal(resA.presets.length, 5);
    assert.equal(resB.presets.length, 5);

    for (let i = 0; i < resA.presets.length; ++i) {
      const csvA = fs.readFileSync(resA.presets[i].csvPath, 'utf8');
      const csvB = fs.readFileSync(resB.presets[i].csvPath, 'utf8');
      assert.equal(csvA, csvB, `CSV determinism mismatch for ${resA.presets[i].id}`);

      const lines = csvA.trim().split('\n');
      assert.equal(lines.length, 1 + 120);
      assert.equal(lines[0], `tSec,${PARAM_COLUMNS.join(',')}`);
      for (let r = 1; r < lines.length; ++r) {
        const cols = lines[r].split(',');
        assert.equal(cols.length, 1 + PARAM_COLUMNS.length);
        for (const c of cols) {
          assert.ok(Number.isFinite(Number(c)), `Non-finite value "${c}" in ${resA.presets[i].id} row ${r}`);
        }
      }

      const vtsLines = fs.readFileSync(resA.presets[i].vtsPath, 'utf8').trim().split('\n');
      assert.equal(vtsLines.length, 120);
      const firstPkt = JSON.parse(vtsLines[0]);
      assert.equal(firstPkt.FaceFound, true);
      assert.ok(Array.isArray(firstPkt.BlendShapes) && firstPkt.BlendShapes.length >= 15);
    }
  } finally {
    fs.rmSync(dirA, { recursive: true, force: true });
    fs.rmSync(dirB, { recursive: true, force: true });
  }
});

test('preset motion energy scales monotonically from chat_idle to extreme_stress', () => {
  const measureMotion = (presetId) => {
    let seed = 42;
    const rng = () => {
      seed = (seed * 1664525 + 1013904223) >>> 0;
      return seed / 4294967296;
    };
    let prev = null;
    let totalDelta = 0;
    for (let f = 0; f < 300; ++f) {
      const { params } = evaluatePresetFrame(presetId, f / 60, rng);
      if (prev) {
        totalDelta +=
          Math.abs(params.ParamAngleX - prev.ParamAngleX) +
          Math.abs(params.ParamAngleY - prev.ParamAngleY) +
          Math.abs(params.ParamAngleZ - prev.ParamAngleZ) +
          Math.abs(params.ParamMouthOpenY - prev.ParamMouthOpenY) * 20;
      }
      prev = params;
    }
    return totalDelta;
  };

  const idleMotion = measureMotion('01_chat_idle');
  const talkMotion = measureMotion('02_talk_show');
  const singMotion = measureMotion('04_singing_live');
  const stressMotion = measureMotion('05_extreme_stress');

  assert.ok(idleMotion < talkMotion, `Expected idle (${idleMotion}) < talk (${talkMotion})`);
  assert.ok(talkMotion < stressMotion, `Expected talk (${talkMotion}) < stress (${stressMotion})`);
  assert.ok(singMotion < stressMotion, `Expected singing (${singMotion}) < stress (${stressMotion})`);
});
