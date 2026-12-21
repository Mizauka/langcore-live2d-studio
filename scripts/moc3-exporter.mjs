/**
 * Pure C++20 Zero-DLL LangRig v1 (.l2rig.json + .psd) -> Live2D Cubism (.moc3 v3) Exporter Wrapper.
 * Invokes `moc3_exporter.exe` (built alongside `qitide_studio.exe`) to synthesize a complete,
 * spec-compliant Cubism 3.3+ model bundle (.moc3, .model3.json, textures/, .physics3.json,
 * expressions/*.exp3.json, .cdi3.json) loadable in VTube Studio and Cubism Core 3.x/4.x/5.x.
 */

import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, '..');

export function discoverMoc3Exporter(explicitPath) {
  const candidates = [
    explicitPath,
    process.env.LANGRIG_MOC3_EXPORTER,
    path.join(REPO_ROOT, 'flutter_studio', 'build', 'windows', 'x64', 'runner', 'Release', 'moc3_exporter.exe'),
    path.join(REPO_ROOT, 'flutter_studio', 'build', 'windows', 'x64', 'runner', 'Debug', 'moc3_exporter.exe'),
    path.join(REPO_ROOT, 'native', 'build', 'Release', 'moc3_exporter.exe'),
    path.join(REPO_ROOT, 'tools', 'moc3_exporter.exe'),
  ].filter(Boolean);

  for (const cand of candidates) {
    const abs = path.resolve(cand);
    if (fs.existsSync(abs) && fs.statSync(abs).isFile()) return abs;
  }
  return null;
}

export function exportMoc3Model(options) {
  const inputPath = path.resolve(options.inputPath);
  if (!fs.existsSync(inputPath)) {
    throw new Error(`Input LangRig file not found: ${inputPath}`);
  }
  const outDir = path.resolve(options.outDir);
  fs.mkdirSync(outDir, { recursive: true });

  const exporterExe = discoverMoc3Exporter(options.exporterPath);
  if (!exporterExe) {
    throw new Error(
      'moc3_exporter.exe not found. Build native tools first via `npm run flutter:build`.'
    );
  }

  const args = ['--input', inputPath, '--out', outDir];
  if (options.id) args.push('--id', String(options.id));
  if (options.name) args.push('--name', String(options.name));
  if (options.atlasSize) args.push('--atlas-size', String(options.atlasSize));
  if (options.includePhysics === false) args.push('--no-physics');
  if (options.includeExpressions === false) args.push('--no-expressions');
  if (options.includeCdi === false) args.push('--no-cdi');

  const res = spawnSync(exporterExe, args, { encoding: 'utf8' });
  if (res.status !== 0) {
    const detail = (res.stderr || res.stdout || '').trim();
    throw new Error(`moc3_exporter failed (exit ${res.status}): ${detail}`);
  }

  const outStr = (res.stdout || '').trim();
  const idx = outStr.indexOf('{');
  if (idx >= 0) {
    return JSON.parse(outStr.slice(idx));
  }
  return { ok: true, outDir };
}
