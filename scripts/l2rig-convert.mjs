#!/usr/bin/env node
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import {
  buildLangRigFromWebgl,
  buildWebglFromLangRig,
  loadLangRigFile,
  validateLangRig,
} from './l2rig-core.mjs';

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');

function copyDirFiles(srcDir, dstDir) {
  if (!fs.existsSync(srcDir)) return 0;
  fs.mkdirSync(dstDir, { recursive: true });
  let count = 0;
  for (const entry of fs.readdirSync(srcDir, { withFileTypes: true })) {
    const from = path.join(srcDir, entry.name);
    const to = path.join(dstDir, entry.name);
    if (entry.isDirectory()) {
      count += copyDirFiles(from, to);
    } else if (entry.isFile()) {
      fs.copyFileSync(from, to);
      count++;
    }
  }
  return count;
}

function parseFlags(args) {
  const positional = [];
  const flags = {};
  for (let i = 0; i < args.length; i++) {
    const a = args[i];
    if (a.startsWith('--')) {
      const eq = a.indexOf('=');
      if (eq >= 0) {
        flags[a.slice(2, eq)] = a.slice(eq + 1);
      } else if (i + 1 < args.length && !args[i + 1].startsWith('--')) {
        flags[a.slice(2)] = args[++i];
      } else {
        flags[a.slice(2)] = true;
      }
    } else {
      positional.push(a);
    }
  }
  return { positional, flags };
}

export function exportWebglPackToLangRig(packId, options = {}) {
  const packDir = path.resolve(options.packDir || path.join(REPO_ROOT, 'src', 'characters', packId));
  const publicDir = path.resolve(options.publicDir || path.join(REPO_ROOT, 'public', 'characters', packId));
  const outDir = path.resolve(options.outDir || path.join(REPO_ROOT, 'models', packId));
  const splitHead9Axis = options.inlineHead9Axis ? false : true;

  const packPath = path.join(packDir, 'pack.json');
  const pack = JSON.parse(fs.readFileSync(packPath, 'utf8'));
  const rigPath = path.join(publicDir, pack.rig || 'rig.json');
  const rig = JSON.parse(fs.readFileSync(rigPath, 'utf8'));

  const relSchema = path
    .relative(outDir, path.join(REPO_ROOT, 'schemas', 'l2rig.schema.json'))
    .replace(/\\/g, '/');

  const { langRig, head9Axis } = buildLangRigFromWebgl(pack, rig, {
    splitHead9Axis,
    schemaRef: relSchema.startsWith('.') ? relSchema : `./${relSchema}`,
  });

  fs.mkdirSync(outDir, { recursive: true });
  const l2rigPath = path.join(outDir, `${pack.id}.l2rig.json`);
  fs.writeFileSync(l2rigPath, JSON.stringify(langRig, null, 2) + '\n', 'utf8');

  let h9Path = null;
  if (head9Axis) {
    h9Path = path.join(outDir, 'head9axis.json');
    fs.writeFileSync(h9Path, JSON.stringify(head9Axis, null, 2) + '\n', 'utf8');
  }

  let copiedTextures = 0;
  if (options.copyAssets !== false) {
    copiedTextures = copyDirFiles(path.join(publicDir, 'parts'), path.join(outDir, 'parts'));
    const avatarCandidates = pack.avatar?.candidates || ['avatar.png'];
    for (const c of avatarCandidates) {
      const avSrc = path.join(publicDir, c);
      if (fs.existsSync(avSrc)) {
        fs.copyFileSync(avSrc, path.join(outDir, path.basename(c)));
      }
    }
  }

  const check = validateLangRig(langRig, {
    baseDir: outDir,
    checkFiles: options.copyAssets !== false,
    externalHead9Axis: head9Axis,
  });
  if (!check.ok) {
    throw new Error(`Exported LangRig validation failed:\n- ${check.errors.join('\n- ')}`);
  }

  return {
    l2rigPath,
    head9AxisPath: h9Path,
    partCount: langRig.parts.length,
    copiedTextures,
  };
}

export function importLangRigToWebglPack(l2rigPath, options = {}) {
  const { baseDir, langRig, externalHead9Axis } = loadLangRigFile(l2rigPath);
  const check = validateLangRig(langRig, { baseDir, checkFiles: options.copyAssets !== false, externalHead9Axis });
  if (!check.ok) {
    throw new Error(`Invalid LangRig input:\n- ${check.errors.join('\n- ')}`);
  }

  const { pack, rig } = buildWebglFromLangRig(langRig, externalHead9Axis);
  const id = pack.id;
  const outPackDir = path.resolve(options.outPackDir || path.join(REPO_ROOT, 'src', 'characters', id));
  const outPublicDir = path.resolve(options.outPublicDir || path.join(REPO_ROOT, 'public', 'characters', id));

  fs.mkdirSync(outPackDir, { recursive: true });
  fs.mkdirSync(outPublicDir, { recursive: true });

  const packOutPath = path.join(outPackDir, 'pack.json');
  const rigOutPath = path.join(outPublicDir, pack.rig || 'rig.json');
  fs.writeFileSync(packOutPath, JSON.stringify(pack, null, 2) + '\n', 'utf8');
  fs.writeFileSync(rigOutPath, JSON.stringify(rig, null, 2) + '\n', 'utf8');

  let copiedTextures = 0;
  if (options.copyAssets !== false) {
    copiedTextures = copyDirFiles(path.join(baseDir, 'parts'), path.join(outPublicDir, 'parts'));
    const avatarCandidates = pack.avatar?.candidates || ['avatar.png'];
    for (const c of avatarCandidates) {
      const avSrc = path.join(baseDir, path.basename(c));
      if (fs.existsSync(avSrc)) {
        fs.copyFileSync(avSrc, path.join(outPublicDir, c));
      }
    }
  }

  return {
    packOutPath,
    rigOutPath,
    partCount: rig.parts.length,
    copiedTextures,
  };
}

function printUsage() {
  console.log(`Usage:
  node scripts/l2rig-convert.mjs export <packId> [--out <dir>] [--inline-head9axis]
  node scripts/l2rig-convert.mjs import <path/to/model.l2rig.json> [--out-pack <dir>] [--out-public <dir>]
`);
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const [cmd, ...rest] = process.argv.slice(2);
  const { positional, flags } = parseFlags(rest);
  if (cmd === 'export') {
    const packId = positional[0] || 'qitide';
    const res = exportWebglPackToLangRig(packId, {
      outDir: flags.out,
      packDir: flags['pack-dir'],
      publicDir: flags['public-dir'],
      inlineHead9Axis: Boolean(flags['inline-head9axis']),
      copyAssets: !flags['no-assets'],
    });
    console.log(
      `[l2rig-convert] Exported "${packId}" -> ${res.l2rigPath} (${res.partCount} parts, ${res.copiedTextures} PNGs${res.head9AxisPath ? ', +head9axis.json' : ''})`
    );
  } else if (cmd === 'import') {
    const l2rigPath = positional[0];
    if (!l2rigPath) {
      printUsage();
      process.exit(1);
    }
    const res = importLangRigToWebglPack(l2rigPath, {
      outPackDir: flags['out-pack'],
      outPublicDir: flags['out-public'],
      copyAssets: !flags['no-assets'],
    });
    console.log(
      `[l2rig-convert] Imported ${l2rigPath} -> ${res.packOutPath} + ${res.rigOutPath} (${res.partCount} parts, ${res.copiedTextures} PNGs)`
    );
  } else {
    printUsage();
    process.exit(1);
  }
}
