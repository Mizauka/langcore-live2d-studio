#!/usr/bin/env node
import fs from 'node:fs';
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

function printUsage() {
  console.log(`LangRig v1 Agent-Native CLI

Usage:
  node scripts/l2rig-cli.mjs validate <model.l2rig.json> [--no-files]
  node scripts/l2rig-cli.mjs inspect  <model.l2rig.json> [--section meta|canvas|anchors|render|kinematics|physics|expressions|tracking|parts] [--part <id>]
  node scripts/l2rig-cli.mjs patch    <model.l2rig.json> --set key.path=val [--set ...] [--dry-run]
  node scripts/l2rig-cli.mjs diff     <a.l2rig.json> <b.l2rig.json>
`);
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
  let section = null;
  let partId = null;
  for (let i = 0; i < args.length; i++) {
    if (args[i] === '--section' && args[i + 1]) section = args[++i];
    else if (args[i].startsWith('--section=')) section = args[i].slice(10);
    else if (args[i] === '--part' && args[i + 1]) partId = args[++i];
    else if (args[i].startsWith('--part=')) partId = args[i].slice(7);
  }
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
  // Compact summary overview
  const summary = {
    format: langRig.format,
    version: langRig.version,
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
  const sets = [];
  let dryRun = false;
  for (let i = 0; i < args.length; i++) {
    if (args[i] === '--set' && args[i + 1]) sets.push(args[++i]);
    else if (args[i].startsWith('--set=')) sets.push(args[i].slice(6));
    else if (args[i] === '--dry-run') dryRun = true;
  }
  if (!filePath || sets.length === 0) {
    printUsage();
    process.exit(1);
  }

  const { absPath, baseDir, langRig, externalHead9Axis } = loadLangRigFile(filePath);
  const applied = [];
  for (const expr of sets) {
    const eq = expr.indexOf('=');
    if (eq <= 0) {
      console.error(`Invalid --set expression "${expr}", expected key.path=value`);
      process.exit(1);
    }
    const dotPath = expr.slice(0, eq).trim();
    const val = parseTypedCliValue(expr.slice(eq + 1).trim());
    const { prev, next } = setByDotPath(langRig, dotPath, val);
    applied.push({ path: dotPath, before: prev, after: next });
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

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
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
    default:
      printUsage();
      process.exit(1);
  }
}
