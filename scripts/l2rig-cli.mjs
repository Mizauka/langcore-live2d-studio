#!/usr/bin/env node
import { spawn, spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import {
  diffObjects,
  getByDotPath,
  loadLangRigFile,
  parseTypedCliValue,
  setByDotPath,
  validateLangRig,
} from './l2rig-core.mjs';
import { importMoc3Model } from './moc3-importer.mjs';
import { exportInochiModel, importInochiModel } from './inochi-codec.mjs';
import { discoverExternalExporters, runExternalExporter } from './external-exporters.mjs';
import {
  migrateV1ToV2,
  packDirectoryToL2Rig,
  unpackL2RigToDirectory,
  validateLangRigV2,
} from './l2rig-v2.mjs';
import { importPsdModel } from './psd-importer.mjs';
import { importSpineModel } from './spine-importer.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, '..');

function printUsage() {
  console.log(`LangRig v1 & Flutter Valance Studio — Unified Agent-Native CLI

Offline Manifest & Migration Commands:
  node scripts/l2rig-cli.mjs validate    <model.l2rig.json> [--no-files]
  node scripts/l2rig-cli.mjs inspect     <model.l2rig.json> [--section <dot.path|parts>] [--part <id>]
  node scripts/l2rig-cli.mjs patch       <model.l2rig.json> --set key.path=val [--set ...] [--dry-run]
  node scripts/l2rig-cli.mjs diff        <a.l2rig.json> <b.l2rig.json>
  node scripts/l2rig-cli.mjs import-moc3  <model.model3.json|.moc3> --out <dir> [--id <id>] [--name <name>] [--height 1328] [--backend auto|native|cubism-core] [--cubism-core <dll>] [--native-canvas] [--include-hidden]
  node scripts/l2rig-cli.mjs import-inx   <model.inx|.inp> --out <dir> [--id <id>] [--name <name>] [--height 1328] [--native-canvas]
  node scripts/l2rig-cli.mjs export-inx   <model.l2rig.json> --out <file.inx|file.inp|dir> [--format inx|inp] [--id <id>] [--name <name>] [--author <name>] [--no-physics] [--no-params] [--no-ext]
  node scripts/l2rig-cli.mjs exporters
  node scripts/l2rig-cli.mjs export-external <model.l2rig.json> --plugin <id> --out <dir|file> [--id <id>] [--name <name>] [--opt key=val ...]
  node scripts/l2rig-cli.mjs migrate-v2 <model.l2rig.json> --out <model.l2rig|dir> [--dir]
  node scripts/l2rig-cli.mjs pack-v2 <dir> --out <model.l2rig>
  node scripts/l2rig-cli.mjs unpack-v2 <model.l2rig> --out <dir>
  node scripts/l2rig-cli.mjs validate-v2 <model.l2rig|dir>
  node scripts/l2rig-cli.mjs import-spine <skeleton.json> --out <dir> [--atlas <file.atlas>] [--images <dir>] [--id <id>] [--name <name>] [--height 1328] [--native-canvas]
  node scripts/l2rig-cli.mjs import-psd   <character.psd> --out <dir> [--id <id>] [--name <name>]

Live Flutter Studio Remote Control (--url http://127.0.0.1:17355):
  node scripts/l2rig-cli.mjs studio status
  node scripts/l2rig-cli.mjs studio load <model.l2rig.json>
  node scripts/l2rig-cli.mjs studio import <model.inx|.inp|.moc3|.model3.json|.json|.atlas|.psd> [--out <dir>] [--name <name>] [--height 1328] [--native-canvas] [--include-hidden] [--backend auto|native|cubism-core]
  node scripts/l2rig-cli.mjs studio export-inx --out <file.inx|file.inp|dir> [--format inx|inp] [--id <id>] [--name <name>] [--author <name>] [--no-physics] [--no-params] [--no-ext]
  node scripts/l2rig-cli.mjs studio exporters
  node scripts/l2rig-cli.mjs studio export-external --plugin <id> --out <dir|file> [--id <id>] [--name <name>] [--opt key=val ...]
  node scripts/l2rig-cli.mjs studio rig [--section <dot.path|parts>]
  node scripts/l2rig-cli.mjs studio expr <id>
  node scripts/l2rig-cli.mjs studio params --set ParamAngleZ=20 [--set ...] [--reset]
  node scripts/l2rig-cli.mjs studio ear <L|R|both> [strength=1.0]
  node scripts/l2rig-cli.mjs studio tail [strength=1.0]
  node scripts/l2rig-cli.mjs studio patch --set kinematics.hair.backGravityRelax=0.82 [--save]
  node scripts/l2rig-cli.mjs studio reload
  node scripts/l2rig-cli.mjs studio save
  node scripts/l2rig-cli.mjs studio parts --set id=true|false [--opacity 0.5]
  node scripts/l2rig-cli.mjs studio skeleton [status | --skin <id> | --slot <slot=att> | --bone <id:rot=15,x=10,y=20> | --ik <id:mix=1,x=200,y=300,bend=1> | --overlay true|false | --reset]
  node scripts/l2rig-cli.mjs studio clip <play <id> | pause | resume | stop | seek <sec>> [--loop true|false] [--speed 1.0] [--time 0.0]
  node scripts/l2rig-cli.mjs studio physics [--set key=val ...] [--reset]
  node scripts/l2rig-cli.mjs studio view [--fps 120|0] [--zoom 1.5] [--pan-x 0] [--pan-y -0.5] [--bg valance|studio|dark|chroma|transparent] [--wireframe true|false] [--theme light|dark|system] [--palette valance|monet|...]
  node scripts/l2rig-cli.mjs studio obs <status | spout <on|off> | window <open|close> | pure <on|off> | config> [--width 1080] [--height 1080] [--bg transparent|chromaGreen|chromaBlue|dark] [--top true|false] [--click-through true|false]
  node scripts/l2rig-cli.mjs studio vts <connect <ip> [port=21412] | disconnect | calibrate>
  node scripts/l2rig-cli.mjs studio perform [--text "你好"] [--expr happy] [--duration 2.5] [--mode queue|interrupt]
  node scripts/l2rig-cli.mjs studio interrupt
  node scripts/l2rig-cli.mjs studio render [--out pose.png] [--expr happy] [--set ParamAngleZ=15] [--width 960] [--height 1200] [--transparent]
  node scripts/l2rig-cli.mjs studio launch

MCP Server (stdio):
  node scripts/l2rig-cli.mjs mcp
`);
}

function extractFlag(args, name) {
  for (let i = 0; i < args.length; i++) {
    if (args[i] === name && args[i + 1] !== undefined) return args[i + 1];
    if (args[i].startsWith(`${name}=`)) return args[i].slice(name.length + 1);
  }
  return null;
}

function extractAllSets(args) {
  const sets = [];
  for (let i = 0; i < args.length; i++) {
    if (args[i] === '--set' && args[i + 1] !== undefined) sets.push(args[++i]);
    else if (args[i].startsWith('--set=')) sets.push(args[i].slice(6));
  }
  return sets;
}

function parseSetPairs(sets) {
  const pairs = [];
  for (const expr of sets) {
    const eq = expr.indexOf('=');
    if (eq <= 0) {
      throw new Error(`Invalid --set expression "${expr}", expected key=value`);
    }
    pairs.push({
      key: expr.slice(0, eq).trim(),
      value: parseTypedCliValue(expr.slice(eq + 1).trim()),
    });
  }
  return pairs;
}

function resolveStudioBaseUrl(args) {
  const explicit =
    extractFlag(args, '--url') ||
    process.env.LANGRIG_STUDIO_URL ||
    process.env.AGENT_DRIVER_URL ||
    'http://127.0.0.1:17355';
  return explicit.replace(/\/+$/, '');
}

async function studioFetch(baseUrl, method, pathname, body) {
  const res = await fetch(`${baseUrl}${pathname}`, {
    method,
    headers: body !== undefined ? { 'Content-Type': 'application/json' } : undefined,
    body: body !== undefined ? JSON.stringify(body) : undefined,
  });
  const text = await res.text();
  let data;
  try {
    data = JSON.parse(text);
  } catch {
    data = { raw: text };
  }
  if (!res.ok) {
    console.error(JSON.stringify({ ok: false, status: res.status, ...data }, null, 2));
    process.exit(1);
  }
  return data;
}

function cmdValidate(args) {
  const filePath = args.find((a) => !a.startsWith('--'));
  if (!filePath) {
    printUsage();
    process.exit(1);
  }
  const checkFiles = !args.includes('--no-files');
  const { absPath, baseDir, langRig, externalHead9Axis } = loadLangRigFile(filePath);
  const res = validateLangRig(langRig, { baseDir, checkFiles, externalHead9Axis });
  if (!res.ok) {
    console.error(`[l2rig] INVALID: ${absPath}`);
    for (const err of res.errors) console.error(`  - ${err}`);
    process.exit(1);
  }
  console.log(
    JSON.stringify(
      {
        ok: true,
        file: absPath,
        id: langRig.meta.id,
        format: langRig.format,
        version: langRig.version,
        sourcePsd: langRig.sourcePsd || null,
        parts: langRig.parts.length,
        expressions: (langRig.expressions || []).length,
        head9AxisParts: Object.keys((externalHead9Axis || langRig.head9Axis)?.parts || {}).length,
      },
      null,
      2
    )
  );
}

function cmdInspect(args) {
  const filePath = args.find((a) => !a.startsWith('--'));
  if (!filePath) {
    printUsage();
    process.exit(1);
  }
  const section = extractFlag(args, '--section') || extractFlag(args, '--path');
  const partId = extractFlag(args, '--part');
  const { langRig, externalHead9Axis } = loadLangRigFile(filePath);
  if (partId) {
    const part = (langRig.parts || []).find((p) => p.id === partId);
    if (!part) {
      console.error(`Part "${partId}" not found.`);
      process.exit(1);
    }
    const h9 = (externalHead9Axis || langRig.head9Axis)?.parts?.[partId] || null;
    console.log(JSON.stringify({ part, head9AxisPoses: h9 ? Object.keys(h9) : [] }, null, 2));
    return;
  }
  if (section) {
    if (section === 'parts') {
      const compact = (langRig.parts || []).map((p) => ({
        id: p.id,
        layer: p.layer || p.id,
        group: p.group,
        role: p.role,
        zIndex: p.zIndex,
        clipBy: p.clipBy,
        physicsScale: p.physicsScale,
        visible: p.visible,
        opacity: p.opacity,
      }));
      console.log(JSON.stringify(compact, null, 2));
      return;
    }
    const val = getByDotPath(langRig, section);
    console.log(JSON.stringify(val, null, 2));
    return;
  }
  const summary = {
    format: langRig.format,
    version: langRig.version,
    sourcePsd: langRig.sourcePsd || null,
    meta: { id: langRig.meta.id, name: langRig.meta.name, rigVersion: langRig.meta.rigVersion },
    canvas: langRig.canvas,
    anchors: langRig.anchors,
    render: langRig.render,
    kinematics: langRig.kinematics,
    tracking: langRig.tracking,
    counts: {
      parts: (langRig.parts || []).length,
      parameters: (langRig.parameters || []).length,
      expressions: (langRig.expressions || []).length,
      head9AxisParts: Object.keys((externalHead9Axis || langRig.head9Axis)?.parts || {}).length,
    },
  };
  console.log(JSON.stringify(summary, null, 2));
}

function cmdPatch(args) {
  const filePath = args.find((a) => !a.startsWith('--'));
  const sets = extractAllSets(args);
  const dryRun = args.includes('--dry-run');
  if (!filePath || sets.length === 0) {
    printUsage();
    process.exit(1);
  }
  const { absPath, baseDir, langRig, externalHead9Axis } = loadLangRigFile(filePath);
  const applied = [];
  for (const { key, value } of parseSetPairs(sets)) {
    const { prev, next } = setByDotPath(langRig, key, value);
    applied.push({ path: key, before: prev, after: next });
  }
  const check = validateLangRig(langRig, { baseDir, checkFiles: true, externalHead9Axis });
  if (!check.ok) {
    console.error('[l2rig] Patch rejected by validator:');
    for (const err of check.errors) console.error(`  - ${err}`);
    process.exit(1);
  }
  if (!dryRun) {
    fs.writeFileSync(absPath, JSON.stringify(langRig, null, 2) + '\n', 'utf8');
  }
  console.log(JSON.stringify({ ok: true, dryRun, file: absPath, applied }, null, 2));
}

function cmdDiff(args) {
  const files = args.filter((a) => !a.startsWith('--'));
  if (files.length < 2) {
    printUsage();
    process.exit(1);
  }
  const a = loadLangRigFile(files[0]).langRig;
  const b = loadLangRigFile(files[1]).langRig;
  const changes = diffObjects(a, b);
  console.log(JSON.stringify({ count: changes.length, changes }, null, 2));
}

function cmdImportMoc3(args) {
  const inputPath = args.find((a) => !a.startsWith('--'));
  const outDir = extractFlag(args, '--out') || extractFlag(args, '-o');
  if (!inputPath || !outDir) {
    console.error('Usage: node scripts/l2rig-cli.mjs import-moc3 <model.model3.json|.moc3> --out <dir> [--id <id>] [--name <name>] [--height 1328] [--backend auto|native|cubism-core] [--cubism-core <Live2DCubismCore.dll>] [--native-canvas] [--include-hidden]');
    process.exit(1);
  }
  const heightRaw = extractFlag(args, '--height');
  const result = importMoc3Model({
    inputPath,
    outDir,
    id: extractFlag(args, '--id') || undefined,
    name: extractFlag(args, '--name') || undefined,
    height: heightRaw ? Number(heightRaw) : 1328,
    backend: extractFlag(args, '--backend') || 'auto',
    cubismCorePath: extractFlag(args, '--cubism-core') || undefined,
    extractorPath: extractFlag(args, '--extractor') || undefined,
    nativeCanvas: args.includes('--native-canvas'),
    includeHidden: args.includes('--include-hidden'),
    keepTemp: args.includes('--keep-temp'),
  });
  console.log(JSON.stringify(result, null, 2));
}

function cmdImportSpine(args) {
  const inputPath = args.find((a) => !a.startsWith('--'));
  const outDir = extractFlag(args, '--out') || extractFlag(args, '-o');
  if (!inputPath || !outDir) {
    console.error('Usage: node scripts/l2rig-cli.mjs import-spine <skeleton.json> --out <dir> [--atlas <file.atlas>] [--images <dir>] [--id <id>] [--name <name>] [--height 1328] [--native-canvas]');
    process.exit(1);
  }
  const heightRaw = extractFlag(args, '--height');
  const result = importSpineModel({
    inputPath,
    outDir,
    atlasPath: extractFlag(args, '--atlas') || undefined,
    imagesDir: extractFlag(args, '--images') || undefined,
    id: extractFlag(args, '--id') || undefined,
    name: extractFlag(args, '--name') || undefined,
    height: heightRaw ? Number(heightRaw) : 1328,
    nativeCanvas: args.includes('--native-canvas'),
  });
  console.log(JSON.stringify(result, null, 2));
}

function cmdImportPsd(args) {
  const inputPath = args.find((a) => !a.startsWith('--'));
  const outDir = extractFlag(args, '--out') || extractFlag(args, '-o');
  if (!inputPath || !outDir) {
    console.error('Usage: node scripts/l2rig-cli.mjs import-psd <character.psd> --out <dir> [--id <id>] [--name <name>]');
    process.exit(1);
  }
  const result = importPsdModel({
    inputPath,
    outDir,
    id: extractFlag(args, '--id') || undefined,
    name: extractFlag(args, '--name') || undefined,
  });
  console.log(JSON.stringify(result, null, 2));
}

function cmdImportInx(args) {
  const inputPath = args.find((a) => !a.startsWith('--'));
  const outDir = extractFlag(args, '--out') || extractFlag(args, '-o');
  if (!inputPath || !outDir) {
    console.error(
      'Usage: node scripts/l2rig-cli.mjs import-inx <model.inx|.inp> --out <dir> [--id <id>] [--name <name>] [--height 1328] [--native-canvas]'
    );
    process.exit(1);
  }
  const heightRaw = extractFlag(args, '--height');
  const result = importInochiModel({
    inputPath,
    outDir,
    id: extractFlag(args, '--id') || undefined,
    name: extractFlag(args, '--name') || undefined,
    height: heightRaw ? Number(heightRaw) : undefined,
    nativeCanvas: args.includes('--native-canvas'),
  });
  console.log(JSON.stringify(result, null, 2));
}

function extractAllFlagValues(args, flagName) {
  const values = [];
  for (let i = 0; i < args.length; i++) {
    if (args[i] === flagName && args[i + 1] !== undefined) values.push(args[++i]);
    else if (args[i].startsWith(`${flagName}=`)) values.push(args[i].slice(flagName.length + 1));
  }
  return values;
}

function parseKeyValOptions(args) {
  const opts = {};
  for (const expr of extractAllFlagValues(args, '--opt')) {
    const eq = expr.indexOf('=');
    if (eq <= 0) continue;
    opts[expr.slice(0, eq).trim()] = parseTypedCliValue(expr.slice(eq + 1).trim());
  }
  return opts;
}

function cmdExporters() {
  const plugins = discoverExternalExporters({ repoRoot: REPO_ROOT });
  console.log(JSON.stringify({ ok: true, count: plugins.length, exporters: plugins }, null, 2));
}

function cmdExportExternal(args) {
  const inputPath = args.find((a) => !a.startsWith('--'));
  const pluginId = extractFlag(args, '--plugin') || extractFlag(args, '-p');
  const outPath = extractFlag(args, '--out') || extractFlag(args, '-o');
  if (!inputPath || !pluginId || !outPath) {
    console.error(
      'Usage: node scripts/l2rig-cli.mjs export-external <model.l2rig.json> --plugin <id> --out <dir|file> [--id <id>] [--name <name>] [--opt key=val ...]'
    );
    process.exit(1);
  }
  const result = runExternalExporter({
    pluginId,
    inputPath,
    outPath,
    id: extractFlag(args, '--id') || undefined,
    name: extractFlag(args, '--name') || undefined,
    options: parseKeyValOptions(args),
    repoRoot: REPO_ROOT,
  });
  console.log(JSON.stringify(result, null, 2));
  if (!result.ok) process.exit(1);
}

function cmdMigrateV2(args) {
  const inputPath = args.find((a) => !a.startsWith('--'));
  const outPath = extractFlag(args, '--out') || extractFlag(args, '-o');
  if (!inputPath || !outPath) {
    console.error('Usage: node scripts/l2rig-cli.mjs migrate-v2 <model.l2rig.json> --out <model.l2rig|dir> [--dir]');
    process.exit(1);
  }
  const packZip = !args.includes('--dir') && outPath.toLowerCase().endsWith('.l2rig');
  const result = migrateV1ToV2({ inputPath, outPath, packZip });
  console.log(JSON.stringify(result, null, 2));
}

function cmdPackV2(args) {
  const dirPath = args.find((a) => !a.startsWith('--'));
  const outPath = extractFlag(args, '--out') || extractFlag(args, '-o');
  if (!dirPath || !outPath) {
    console.error('Usage: node scripts/l2rig-cli.mjs pack-v2 <v2-dir> --out <model.l2rig>');
    process.exit(1);
  }
  console.log(JSON.stringify(packDirectoryToL2Rig(dirPath, outPath), null, 2));
}

function cmdUnpackV2(args) {
  const zipPath = args.find((a) => !a.startsWith('--'));
  const outDir = extractFlag(args, '--out') || extractFlag(args, '-o');
  if (!zipPath || !outDir) {
    console.error('Usage: node scripts/l2rig-cli.mjs unpack-v2 <model.l2rig> --out <dir>');
    process.exit(1);
  }
  console.log(JSON.stringify(unpackL2RigToDirectory(zipPath, outDir), null, 2));
}

function cmdValidateV2(args) {
  const pkgPath = args.find((a) => !a.startsWith('--'));
  if (!pkgPath) {
    console.error('Usage: node scripts/l2rig-cli.mjs validate-v2 <model.l2rig|dir>');
    process.exit(1);
  }
  const res = validateLangRigV2(pkgPath);
  console.log(JSON.stringify(res, null, 2));
  if (!res.ok) process.exit(1);
}

function cmdExportInx(args) {
  const inputPath = args.find((a) => !a.startsWith('--'));
  const outPath = extractFlag(args, '--out') || extractFlag(args, '-o');
  if (!inputPath || !outPath) {
    console.error(
      'Usage: node scripts/l2rig-cli.mjs export-inx <model.l2rig.json> --out <file.inx|file.inp|dir> [--format inx|inp] [--id <id>] [--name <name>] [--author <name>] [--no-physics] [--no-params] [--no-ext]'
    );
    process.exit(1);
  }
  const result = exportInochiModel({
    inputPath,
    outPath,
    format: extractFlag(args, '--format') || undefined,
    id: extractFlag(args, '--id') || undefined,
    name: extractFlag(args, '--name') || undefined,
    author: extractFlag(args, '--author') || undefined,
    includePhysics: !args.includes('--no-physics'),
    includeParams: !args.includes('--no-params'),
    includeExtMeta: !args.includes('--no-ext'),
  });
  console.log(JSON.stringify(result, null, 2));
}

async function cmdStudio(args) {
  const [sub, ...rest] = args;
  const baseUrl = resolveStudioBaseUrl(rest);

  if (!sub) {
    printUsage();
    process.exit(1);
  }

  switch (sub) {
    case 'status': {
      const data = await studioFetch(baseUrl, 'GET', '/api/agent/status');
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'import': {
      const filePath = rest.find((a) => !a.startsWith('--'));
      if (!filePath) {
        console.error('Usage: node scripts/l2rig-cli.mjs studio import <file> [--out <dir>] [--name <name>] [--height 1328]');
        process.exit(1);
      }
      const heightRaw = extractFlag(rest, '--height');
      const outDirRaw = extractFlag(rest, '--out') || extractFlag(rest, '-o');
      const payload = {
        path: path.resolve(filePath),
        outDir: outDirRaw ? path.resolve(outDirRaw) : undefined,
        id: extractFlag(rest, '--id') || undefined,
        name: extractFlag(rest, '--name') || undefined,
        height: heightRaw ? Number(heightRaw) : undefined,
        backend: extractFlag(rest, '--backend') || undefined,
        nativeCanvas: rest.includes('--native-canvas'),
        includeHidden: rest.includes('--include-hidden'),
        load: !rest.includes('--no-load'),
      };
      const data = await studioFetch(baseUrl, 'POST', '/api/rig/import', payload);
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'export-inx':
    case 'export-inochi': {
      const outRaw = extractFlag(rest, '--out') || extractFlag(rest, '-o');
      const payload = {
        outPath: outRaw ? path.resolve(outRaw) : undefined,
        format: extractFlag(rest, '--format') || undefined,
        id: extractFlag(rest, '--id') || undefined,
        name: extractFlag(rest, '--name') || undefined,
        author: extractFlag(rest, '--author') || undefined,
        includePhysics: !rest.includes('--no-physics'),
        includeParams: !rest.includes('--no-params'),
        includeExtMeta: !rest.includes('--no-ext'),
      };
      const data = await studioFetch(baseUrl, 'POST', '/api/rig/export-inochi', payload);
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'exporters': {
      const data = await studioFetch(baseUrl, 'GET', '/api/rig/exporters');
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'export-external': {
      const pluginId = extractFlag(rest, '--plugin') || extractFlag(rest, '-p');
      const outRaw = extractFlag(rest, '--out') || extractFlag(rest, '-o');
      if (!pluginId) {
        console.error(
          'Usage: node scripts/l2rig-cli.mjs studio export-external --plugin <id> --out <dir|file> [--id <id>] [--name <name>] [--opt key=val ...]'
        );
        process.exit(1);
      }
      const payload = {
        pluginId,
        outPath: outRaw ? path.resolve(outRaw) : undefined,
        id: extractFlag(rest, '--id') || undefined,
        name: extractFlag(rest, '--name') || undefined,
        options: parseKeyValOptions(rest),
      };
      const data = await studioFetch(baseUrl, 'POST', '/api/rig/export-external', payload);
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'rig': {
      const data = await studioFetch(baseUrl, 'GET', '/api/rig');
      const section = extractFlag(rest, '--section') || extractFlag(rest, '--path');
      const rig = data.rig || {};
      if (section) {
        console.log(JSON.stringify(getByDotPath(rig, section), null, 2));
      } else {
        console.log(
          JSON.stringify(
            {
              format: rig.format,
              version: rig.version,
              meta: rig.meta,
              kinematics: rig.kinematics,
              parts: (rig.parts || []).length,
            },
            null,
            2
          )
        );
      }
      return;
    }
    case 'motion': {
      const action = rest.find((a) => !a.startsWith('--')) || 'play';
      const id = extractFlag(rest, '--id') || rest.filter((a) => !a.startsWith('--'))[1];
      const speedRaw = extractFlag(rest, '--speed');
      const timeRaw = extractFlag(rest, '--time');
      const payload = {
        action,
        ...(id ? { id } : {}),
        ...(rest.includes('--loop') ? { loop: true } : {}),
        ...(rest.includes('--no-loop') ? { loop: false } : {}),
        ...(speedRaw ? { speed: Number(speedRaw) } : {}),
        ...(timeRaw ? { time: Number(timeRaw) } : {}),
      };
      const data = await studioFetch(baseUrl, 'POST', '/api/rig/motion', payload);
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'expr': {
      const id = rest.find((a) => !a.startsWith('--'));
      if (!id) {
        console.error('Missing expression id');
        process.exit(1);
      }
      const data = await studioFetch(baseUrl, 'POST', '/api/rig/expression', { id });
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'params': {
      const pairs = parseSetPairs(extractAllSets(rest));
      const params = {};
      for (const { key, value } of pairs) {
        if (typeof value === 'number') params[key] = value;
      }
      const data = await studioFetch(baseUrl, 'POST', '/api/rig/params', {
        params,
        resetOthers: rest.includes('--reset'),
      });
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'ear': {
      const pos = rest.filter((a) => !a.startsWith('--'));
      const side = pos[0] || 'both';
      const strength = pos[1] ? Number(pos[1]) : 1.0;
      const data = await studioFetch(baseUrl, 'POST', '/api/rig/ear-twitch', { side, strength });
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'tail': {
      const pos = rest.filter((a) => !a.startsWith('--'));
      const strength = pos[0] ? Number(pos[0]) : 1.0;
      const data = await studioFetch(baseUrl, 'POST', '/api/rig/tail-wag', { strength });
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'patch': {
      const pairs = parseSetPairs(extractAllSets(rest));
      const save = rest.includes('--save');
      if (pairs.length === 0) {
        console.error('Missing --set path=value');
        process.exit(1);
      }
      const results = [];
      for (let i = 0; i < pairs.length; i++) {
        const isLast = i === pairs.length - 1;
        const r = await studioFetch(baseUrl, 'POST', '/api/rig/patch', {
          path: pairs[i].key,
          value: pairs[i].value,
          save: save && isLast,
        });
        results.push({ path: pairs[i].key, value: pairs[i].value, ok: r.ok });
      }
      console.log(JSON.stringify({ ok: true, saved: save, results }, null, 2));
      return;
    }
    case 'reload': {
      const data = await studioFetch(baseUrl, 'POST', '/api/rig/reload', {});
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'load': {
      const target = rest.find((a) => !a.startsWith('--'));
      if (!target) {
        console.error('Usage: studio load <path/to/model.l2rig.json>');
        process.exit(1);
      }
      const data = await studioFetch(baseUrl, 'POST', '/api/rig/load', { path: path.resolve(target) });
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'save': {
      const data = await studioFetch(baseUrl, 'POST', '/api/rig/save', {});
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'parts': {
      const pairs = parseSetPairs(extractAllSets(rest));
      const opacityRaw = extractFlag(rest, '--opacity');
      const parts = {};
      for (const { key, value } of pairs) {
        parts[key] = {
          visible: Boolean(value),
          ...(opacityRaw !== null ? { opacity: Number(opacityRaw) } : {}),
        };
      }
      const data = await studioFetch(baseUrl, 'POST', '/api/rig/parts', { parts });
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'skeleton': {
      const body = {};
      if (rest.includes('--reset')) body.reset = true;
      const skin = extractFlag(rest, '--skin');
      if (skin !== null) body.skin = skin;
      const overlay = extractFlag(rest, '--overlay');
      if (overlay !== null) body.showSkeletonOverlay = overlay === 'true' || overlay === '1' || overlay === 'on';
      const jsonArg = extractFlag(rest, '--json');
      if (jsonArg) Object.assign(body, JSON.parse(jsonArg));
      for (let i = 0; i < rest.length; i++) {
        if (rest[i] === '--slot' && rest[i + 1]) {
          const [sId, att] = rest[++i].split('=');
          body.slots = body.slots || {};
          body.slots[sId] = att ?? '';
        } else if (rest[i] === '--bone' && rest[i + 1]) {
          const [bId, props] = rest[++i].split(':');
          body.bones = body.bones || {};
          const bp = {};
          for (const kv of (props || '').split(',').filter(Boolean)) {
            const [k, v] = kv.split('=');
            const key = k === 'rot' ? 'rotation' : k;
            bp[key] = Number(v);
          }
          body.bones[bId] = bp;
        } else if (rest[i] === '--ik' && rest[i + 1]) {
          const [ikId, props] = rest[++i].split(':');
          body.ik = body.ik || {};
          const ip = {};
          for (const kv of (props || '').split(',').filter(Boolean)) {
            const [k, v] = kv.split('=');
            const key = k === 'x' ? 'targetX' : k === 'y' ? 'targetY' : k === 'bend' ? 'bendDirection' : k;
            ip[key] = Number(v);
          }
          body.ik[ikId] = ip;
        }
      }
      const data =
        Object.keys(body).length === 0
          ? await studioFetch(baseUrl, 'GET', '/api/rig/skeleton')
          : await studioFetch(baseUrl, 'POST', '/api/rig/skeleton', body);
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'clip': {
      const pos = rest.filter((a) => !a.startsWith('--'));
      const action = pos[0] || 'status';
      const body = { action };
      if (action === 'play' && pos[1]) body.id = pos[1];
      if (action === 'seek' && pos[1] !== undefined) body.time = Number(pos[1]);
      const idFlag = extractFlag(rest, '--id');
      if (idFlag) body.id = idFlag;
      const loopFlag = extractFlag(rest, '--loop');
      if (loopFlag !== null) body.loop = loopFlag === 'true' || loopFlag === '1';
      const speedFlag = extractFlag(rest, '--speed');
      if (speedFlag !== null) body.speed = Number(speedFlag);
      const timeFlag = extractFlag(rest, '--time');
      if (timeFlag !== null) body.time = Number(timeFlag);
      const data = await studioFetch(baseUrl, 'POST', '/api/rig/clip', body);
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'physics': {
      const body = { reset: rest.includes('--reset') };
      for (const { key, value } of parseSetPairs(extractAllSets(rest))) {
        body[key] = value;
      }
      const data = await studioFetch(baseUrl, 'POST', '/api/rig/physics', body);
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'view': {
      const body = {};
      const fps = extractFlag(rest, '--fps');
      const zoom = extractFlag(rest, '--zoom');
      const panX = extractFlag(rest, '--pan-x');
      const panY = extractFlag(rest, '--pan-y');
      const bg = extractFlag(rest, '--bg');
      const wf = extractFlag(rest, '--wireframe');
      const skOv = extractFlag(rest, '--skeleton');
      const h9 = extractFlag(rest, '--head9axis');
      const theme = extractFlag(rest, '--theme');
      const palette = extractFlag(rest, '--palette');
      if (fps !== null) body.targetFps = Number(fps);
      if (zoom !== null) body.zoom = Number(zoom);
      if (panX !== null) body.panX = Number(panX);
      if (panY !== null) body.panY = Number(panY);
      if (bg !== null) body.backdrop = bg;
      if (wf !== null) body.showMeshWireframe = wf === 'true';
      if (skOv !== null) body.showSkeletonOverlay = skOv === 'true';
      if (h9 !== null) body.head9AxisEnabled = h9 === 'true';
      if (theme !== null) body.theme = theme;
      if (palette !== null) body.palette = palette;
      const data = await studioFetch(baseUrl, 'POST', '/api/studio/view', body);
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'obs': {
      const pos = rest.filter((a) => !a.startsWith('--'));
      const action = pos[0] || 'status';
      if (action === 'status') {
        const data = await studioFetch(baseUrl, 'GET', '/api/obs/status');
        console.log(JSON.stringify(data, null, 2));
        return;
      }
      const body = {};
      const width = extractFlag(rest, '--width');
      const height = extractFlag(rest, '--height');
      const bg = extractFlag(rest, '--bg');
      const name = extractFlag(rest, '--name');
      const top = extractFlag(rest, '--top');
      const clickThrough = extractFlag(rest, '--click-through');
      const follow = extractFlag(rest, '--follow');
      const zoom = extractFlag(rest, '--zoom');
      const panX = extractFlag(rest, '--pan-x');
      const panY = extractFlag(rest, '--pan-y');
      if (width !== null) body.width = Number(width);
      if (height !== null) body.height = Number(height);
      if (bg !== null) body.backdrop = bg;
      if (name !== null) body.spoutSenderName = name;
      if (top !== null) body.alwaysOnTop = top === 'true';
      if (clickThrough !== null) body.clickThrough = clickThrough === 'true';
      if (follow !== null) body.followStudioView = follow === 'true';
      if (zoom !== null) body.zoom = Number(zoom);
      if (panX !== null) body.panX = Number(panX);
      if (panY !== null) body.panY = Number(panY);

      if (action === 'spout') {
        const arg = (pos[1] || 'on').toLowerCase();
        body.spoutEnabled = arg === 'on' || arg === 'true' || arg === '1';
      } else if (action === 'window') {
        const arg = (pos[1] || 'open').toLowerCase();
        body.cleanWindowOpen = arg === 'open' || arg === 'on' || arg === 'true' || arg === '1';
      } else if (action === 'pure') {
        const arg = (pos[1] || 'on').toLowerCase();
        body.pureObsMode = arg === 'on' || arg === 'true' || arg === '1';
      } else if (action !== 'config') {
        console.error('Usage: studio obs <status | spout <on|off> | window <open|close> | pure <on|off> | config>');
        process.exit(1);
      }

      const data = await studioFetch(baseUrl, 'POST', '/api/studio/obs', body);
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'vts': {
      const [action, ip, port] = rest.filter((a) => !a.startsWith('--'));
      if (!action) {
        console.error('Usage: studio vts <connect <ip> [port]|disconnect|calibrate>');
        process.exit(1);
      }
      const body = { action };
      if (action === 'connect') {
        body.ip = ip || '';
        body.port = port ? Number(port) : 21412;
      }
      const data = await studioFetch(baseUrl, 'POST', '/api/studio/vts', body);
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'perform': {
      const text = extractFlag(rest, '--text');
      const expression = extractFlag(rest, '--expr');
      const dur = extractFlag(rest, '--duration');
      const mode = extractFlag(rest, '--mode') || 'queue';
      const body = {
        mode,
        ...(expression ? { expression } : {}),
        ...(dur ? { durationSec: Number(dur) } : {}),
        ...(text ? { speech: { text } } : {}),
      };
      const data = await studioFetch(baseUrl, 'POST', '/api/agent/perform', body);
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'interrupt': {
      const data = await studioFetch(baseUrl, 'POST', '/api/agent/interrupt', { resetState: true });
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'render': {
      const outPath = extractFlag(rest, '--out');
      const expression = extractFlag(rest, '--expr');
      const width = extractFlag(rest, '--width');
      const height = extractFlag(rest, '--height');
      const zoom = extractFlag(rest, '--zoom');
      const panX = extractFlag(rest, '--pan-x');
      const panY = extractFlag(rest, '--pan-y');
      const bgHex = extractFlag(rest, '--bg');
      const transparent = rest.includes('--transparent');
      const params = {};
      for (const { key, value } of parseSetPairs(extractAllSets(rest))) {
        if (typeof value === 'number') params[key] = value;
      }
      const body = {
        ...(Object.keys(params).length > 0 ? { params } : {}),
        ...(expression ? { expression } : {}),
        ...(width ? { width: Number(width) } : {}),
        ...(height ? { height: Number(height) } : {}),
        ...(zoom ? { zoom: Number(zoom) } : {}),
        ...(panX ? { panX: Number(panX) } : {}),
        ...(panY ? { panY: Number(panY) } : {}),
        ...(bgHex ? { bgHex } : {}),
        transparent,
        ...(outPath ? { outPath: path.resolve(outPath) } : {}),
      };
      const data = await studioFetch(baseUrl, 'POST', '/api/studio/render', body);
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'postfx': {
      const preset = extractFlag(rest, '--preset');
      const sample = extractFlag(rest, '--sample');
      const shader = extractFlag(rest, '--shader');
      const intensity = extractFlag(rest, '--intensity');
      const obsFlag = extractFlag(rest, '--obs');
      const off = rest.includes('--off') || rest[0] === 'off';
      const reload = rest.includes('--reload') || rest[0] === 'reload';
      const body = {};
      if (off) body.preset = 'none';
      if (preset) body.preset = preset;
      if (sample) body.sample = sample;
      if (shader) body.customShaderPath = path.resolve(shader);
      if (intensity !== null && intensity !== undefined) body.intensity = Number(intensity);
      if (obsFlag !== null && obsFlag !== undefined) {
        body.applyToObs = obsFlag === 'true' || obsFlag === 'on' || obsFlag === '1';
      }
      if (reload) body.reloadShader = true;
      for (const { key, value } of parseSetPairs(extractAllSets(rest))) {
        body[key] = value;
      }
      const data = Object.keys(body).length === 0
        ? await studioFetch(baseUrl, 'GET', '/api/studio/postfx')
        : await studioFetch(baseUrl, 'POST', '/api/studio/postfx', body);
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'screenshot': {
      const outPath = extractFlag(rest, '--out');
      const ratio = extractFlag(rest, '--pixel-ratio');
      const data = await studioFetch(baseUrl, 'POST', '/api/studio/screenshot', {
        ...(outPath ? { outPath: path.resolve(outPath) } : {}),
        ...(ratio ? { pixelRatio: Number(ratio) } : {}),
      });
      console.log(JSON.stringify(data, null, 2));
      return;
    }
    case 'launch': {
      const flutterExe = path.join(
        REPO_ROOT,
        'flutter_studio',
        'build',
        'windows',
        'x64',
        'runner',
        'Release',
        'qitide_studio.exe'
      );
      if (!fs.existsSync(flutterExe)) {
        console.error(`Flutter Studio binary not found at ${flutterExe}. Run npm run flutter:build first.`);
        process.exit(1);
      }
      const child = spawn(flutterExe, rest, {
        cwd: path.dirname(flutterExe),
        detached: true,
        stdio: 'ignore',
      });
      child.unref();
      console.log(JSON.stringify({ ok: true, pid: child.pid, exe: flutterExe }, null, 2));
      return;
    }
    default:
      printUsage();
      process.exit(1);
  }
}

function cmdMcp() {
  const serverPath = path.join(__dirname, 'agent-mcp-server.mjs');
  const res = spawnSync(process.execPath, [serverPath], { stdio: 'inherit' });
  process.exit(res.status ?? 0);
}

async function main() {
  const [cmd, ...rest] = process.argv.slice(2);
  switch (cmd) {
    case 'validate':
      cmdValidate(rest);
      break;
    case 'inspect':
      cmdInspect(rest);
      break;
    case 'patch':
      cmdPatch(rest);
      break;
    case 'diff':
      cmdDiff(rest);
      break;
    case 'import-moc3':
      cmdImportMoc3(rest);
      break;
    case 'import-inx':
    case 'import-inp':
    case 'import-inochi':
      cmdImportInx(rest);
      break;
    case 'export-inx':
    case 'export-inp':
    case 'export-inochi':
      cmdExportInx(rest);
      break;
    case 'exporters':
      cmdExporters();
      break;
    case 'export-external':
      cmdExportExternal(rest);
      break;
    case 'migrate-v2':
      cmdMigrateV2(rest);
      break;
    case 'pack-v2':
      cmdPackV2(rest);
      break;
    case 'unpack-v2':
      cmdUnpackV2(rest);
      break;
    case 'validate-v2':
      cmdValidateV2(rest);
      break;
    case 'import-spine':
      cmdImportSpine(rest);
      break;
    case 'import-psd':
      cmdImportPsd(rest);
      break;
    case 'studio':
      await cmdStudio(rest);
      break;
    case 'mcp':
      cmdMcp();
      break;
    default:
      printUsage();
      process.exit(1);
  }
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  main().catch((err) => {
    console.error(`[l2rig] Error: ${err instanceof Error ? err.message : String(err)}`);
    process.exit(1);
  });
}
