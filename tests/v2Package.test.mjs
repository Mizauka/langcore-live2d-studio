import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import {
  migrateV1ToV2,
  packDirectoryToL2Rig,
  readZipBuffer,
  unpackL2RigToDirectory,
  validateLangRigV2,
  writeZipBuffer,
} from '../scripts/l2rig-v2.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, '..');

test('PKZIP STORE & DEFLATE round-trip verifies CRC32 and blocks path traversal', () => {
  const entries = [
    { name: 'manifest.json', data: JSON.stringify({ schema: 'langrig/2.0', hello: '你好世界' }), compress: true },
    { name: 'artwork/dummy.psd', data: Buffer.from('8BPS\x00\x01' + 'A'.repeat(256)), compress: false },
  ];
  const zip = writeZipBuffer(entries);
  assert.equal(zip.subarray(0, 4).toString('latin1'), 'PK\x03\x04');
  const readBack = readZipBuffer(zip);
  assert.equal(readBack.size, 2);
  assert.equal(JSON.parse(readBack.get('manifest.json').toString('utf8')).hello, '你好世界');
  assert.deepEqual(readBack.get('artwork/dummy.psd'), entries[1].data);

  assert.throws(() => writeZipBuffer([{ name: '../evil.json', data: '{}' }]));
  assert.throws(() => writeZipBuffer([{ name: 'rig\\bad.json', data: '{}' }]));
});

test('QiTide v1 migrates losslessly to .l2rig ZIP, unpacks isomorphically, repacks, and validates cleanly', () => {
  const qitideV1 = path.join(REPO_ROOT, 'models', 'qitide', 'qitide.l2rig.json');
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'langrig-v2-pkg-'));
  try {
    const zipPath = path.join(tmpDir, 'qitide.l2rig');
    const mig = migrateV1ToV2({ inputPath: qitideV1, outPath: zipPath, packZip: true });
    assert.equal(mig.ok, true);
    assert.equal(mig.mode, 'zip');
    assert.equal(mig.partCount, 83);
    assert.equal(mig.hasHead9Axis, true);
    assert.ok(fs.existsSync(zipPath));

    const valZip = validateLangRigV2(zipPath);
    assert.equal(valZip.ok, true, `ZIP validation errors: ${valZip.errors.join('; ')}`);
    assert.equal(valZip.isArchive, true);
    assert.equal(valZip.nodeCount, 86); // Root + Body + Head + 83 mesh_parts

    // Unpack to isomorphic directory and validate directory identically
    const unpackedDir = path.join(tmpDir, 'qitide_unpacked');
    const unp = unpackL2RigToDirectory(zipPath, unpackedDir);
    assert.equal(unp.ok, true);
    assert.ok(fs.existsSync(path.join(unpackedDir, 'manifest.json')));
    assert.ok(fs.existsSync(path.join(unpackedDir, 'artwork', 'main.psd')));
    assert.ok(fs.existsSync(path.join(unpackedDir, 'rig', 'graph.json')));

    const valDir = validateLangRigV2(unpackedDir);
    assert.equal(valDir.ok, true, `Dir validation errors: ${valDir.errors.join('; ')}`);
    assert.equal(valDir.isArchive, false);
    assert.equal(valDir.nodeCount, valZip.nodeCount);

    // Repack back to a new .l2rig ZIP and verify
    const repackedZip = path.join(tmpDir, 'qitide_repacked.l2rig');
    const rep = packDirectoryToL2Rig(unpackedDir, repackedZip);
    assert.equal(rep.ok, true);
    assert.equal(validateLangRigV2(repackedZip).ok, true);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
