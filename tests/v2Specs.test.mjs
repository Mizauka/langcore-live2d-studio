import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import { VALID_BLEND_MODES } from '../scripts/l2rig-core.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, '..');

test('Phase 0 specs and JSON schemas exist, parse cleanly, and align with 27+auto blend modes', () => {
  const requiredDocs = [
    'docs/spec/langrig-v2-spec.md',
    'docs/spec/core-protocol-v1.md',
    'docs/spec/plugin-spec-v1.md',
  ];
  for (const rel of requiredDocs) {
    const abs = path.join(REPO_ROOT, rel);
    assert.ok(fs.existsSync(abs), `Missing spec doc: ${rel}`);
    assert.ok(fs.readFileSync(abs, 'utf8').length > 1000, `Spec doc unexpectedly short: ${rel}`);
  }

  const rigSchema = JSON.parse(
    fs.readFileSync(path.join(REPO_ROOT, 'schemas', 'langrig-v2.schema.json'), 'utf8')
  );
  assert.equal(rigSchema.$defs.Manifest.properties.schema.const, 'langrig/2.0');
  for (const defName of [
    'BlendMode',
    'Manifest',
    'GraphDocument',
    'GraphNode',
    'IkConstraint',
    'TransformConstraint',
    'ParamsDocument',
    'PhysicsDocument',
    'SemanticsDocument',
    'ExpressionDocument',
    'TrackingProfileDocument',
  ]) {
    assert.ok(rigSchema.$defs[defName], `Missing $defs.${defName} in langrig-v2.schema.json`);
  }

  // Exact parity between C++/JS blend modes and v2 JSON Schema
  assert.deepEqual(rigSchema.$defs.BlendMode.enum, [...VALID_BLEND_MODES]);

  // Verify RelativePath regex rejects traversal and backslashes
  const relRe = new RegExp(rigSchema.$defs.RelativePath.pattern);
  assert.equal(relRe.test('artwork/main.psd'), true);
  assert.equal(relRe.test('rig/graph.json'), true);
  assert.equal(relRe.test('/etc/passwd'), false);
  assert.equal(relRe.test('../secret.psd'), false);
  assert.equal(relRe.test('rig/../secret.json'), false);
  assert.equal(relRe.test('artwork\\main.psd'), false);

  const pluginSchema = JSON.parse(
    fs.readFileSync(path.join(REPO_ROOT, 'schemas', 'plugin-v1.schema.json'), 'utf8')
  );
  assert.equal(pluginSchema.properties.schema.const, 'langrig-plugin/1.0');
  assert.deepEqual(pluginSchema.$defs.Capability.properties.type.enum, [
    'codec.import',
    'codec.export',
    'tracker',
    'fx',
    'output',
    'agent.bridge',
  ]);
  assert.deepEqual(pluginSchema.$defs.Runtime.properties.mode.enum, [
    'cli-oneshot',
    'jsonrpc-stdio',
    'declarative-fx',
  ]);
});
