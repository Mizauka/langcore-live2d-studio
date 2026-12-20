#!/usr/bin/env node
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { PNG } from 'pngjs';
import {
  buildLangRigFromWebgl,
  buildWebglFromLangRig,
  loadLangRigFile,
  validateLangRig,
} from './l2rig-core.mjs';
import { readPsdLayers, writePsdFromLayers } from './psd-codec.mjs';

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

function resolveWebglPartPngPath(publicDir, part, pack) {
  const raw = String(part.src || '').replace(/\\/g, '/');
  const idx = raw.lastIndexOf('parts/');
  if (idx >= 0) {
    return path.join(publicDir, raw.slice(idx));
  }
  const baseNorm = String(pack.assetBase || '').replace(/\\/g, '/').replace(/\/+$/, '');
  if (baseNorm && raw.startsWith(baseNorm + '/')) {
    return path.join(publicDir, raw.slice(baseNorm.length + 1));
  }
  return path.join(publicDir, 'parts', `${part.id}.png`);
}

/**
 * Packs a WebGL rig's loose `parts/*.png` into a standard Photoshop PSD v1 file
 * ordered bottom-to-top by ascending `zIndex`.
 */
export function packWebglPartsToPsd(pack, rig, publicDir, outPsdPath) {
  const sortedParts = [...(rig.parts || [])].sort((a, b) => a.zIndex - b.zIndex);
  const psdLayers = [];
  for (const p of sortedParts) {
    const pngPath = resolveWebglPartPngPath(publicDir, p, pack);
    if (!fs.existsSync(pngPath)) {
      throw new Error(`Missing part PNG for PSD packing: ${pngPath}`);
    }
    const png = PNG.sync.read(fs.readFileSync(pngPath));
    psdLayers.push({
      name: p.id,
      left: Math.round(p.bounds.x),
      top: Math.round(p.bounds.y),
      width: png.width,
      height: png.height,
      opacity: typeof p.opacity === 'number' ? p.opacity : 1.0,
      visible: Boolean(p.visible),
      rgba: png.data,
    });
  }
  const psdBuf = writePsdFromLayers({
    width: rig.canvasWidth,
    height: rig.canvasHeight,
    layers: psdLayers,
  });
  fs.mkdirSync(path.dirname(outPsdPath), { recursive: true });
  fs.writeFileSync(outPsdPath, psdBuf);
  return { layerCount: psdLayers.length, byteLength: psdBuf.length };
}

/**
 * Unpacks layers from a LangRig source PSD into standalone PNG files (`outPartsDir/<partId>.png`)
 * using union/pad rect alignment so Photoshop transparent-border trimming never stretches UVs.
 */
export function unpackPsdPartsToDir(psdPath, parts, outPartsDir) {
  const parsed = readPsdLayers(fs.readFileSync(psdPath));
  const byName = new Map();
  for (const layer of parsed.layers) {
    if (!layer.isGroupDivider && layer.name) {
      byName.set(layer.name, layer);
    }
  }
  fs.mkdirSync(outPartsDir, { recursive: true });
  let count = 0;
  for (const p of parts) {
    const targetName = (typeof p.layer === 'string' && p.layer.length > 0) ? p.layer : p.id;
    const layer = byName.get(targetName) || byName.get(p.id);
    if (!layer) {
      throw new Error(`PSD layer "${targetName}" not found in ${psdPath}`);
    }
    const bx = Math.round(p.bounds.x);
    const by = Math.round(p.bounds.y);
    const bw = Math.round(p.bounds.w);
    const bh = Math.round(p.bounds.h);

    let ux0 = layer.left;
    let uy0 = layer.top;
    let ux1 = layer.right;
    let uy1 = layer.bottom;
    if (bw > 0 && bh > 0) {
      if (layer.width === 0 || layer.height === 0) {
        ux0 = bx;
        uy0 = by;
        ux1 = bx + bw;
        uy1 = by + bh;
      } else {
        ux0 = Math.min(bx, layer.left);
        uy0 = Math.min(by, layer.top);
        ux1 = Math.max(bx + bw, layer.right);
        uy1 = Math.max(by + bh, layer.bottom);
      }
    }
    const outW = Math.max(1, ux1 - ux0);
    const outH = Math.max(1, uy1 - uy0);
    const png = new PNG({ width: outW, height: outH });
    png.data.fill(0);
    if (layer.width > 0 && layer.height > 0) {
      const dx = layer.left - ux0;
      const dy = layer.top - uy0;
      for (let ly = 0; ly < layer.height; ly++) {
        const srcRow = ly * layer.width * 4;
        const dstRow = ((dy + ly) * outW + dx) * 4;
        png.data.set(layer.rgba.subarray(srcRow, srcRow + layer.width * 4), dstRow);
      }
    }
    const relName = p.src ? path.basename(p.src) : `${p.id}.png`;
    fs.writeFileSync(path.join(outPartsDir, relName), PNG.sync.write(png));
    count++;
  }
  return count;
}

export function exportWebglPackToLangRig(packId, options = {}) {
  const packDir = path.resolve(options.packDir || path.join(REPO_ROOT, 'src', 'characters', packId));
  const publicDir = path.resolve(options.publicDir || path.join(REPO_ROOT, 'public', 'characters', packId));
  const outDir = path.resolve(options.outDir || path.join(REPO_ROOT, 'models', packId));
  const splitHead9Axis = options.inlineHead9Axis ? false : true;
  const usePsd = !options.looseParts;

  const packPath = path.join(packDir, 'pack.json');
  const pack = JSON.parse(fs.readFileSync(packPath, 'utf8'));
  const rigPath = path.join(publicDir, pack.rig || 'rig.json');
  const rig = JSON.parse(fs.readFileSync(rigPath, 'utf8'));

  const relSchema = path
    .relative(outDir, path.join(REPO_ROOT, 'schemas', 'l2rig.schema.json'))
    .replace(/\\/g, '/');

  const { langRig, head9Axis } = buildLangRigFromWebgl(pack, rig, {
    splitHead9Axis,
    usePsd,
    sourcePsd: usePsd ? `${pack.id}.psd` : null,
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
  let sourcePsdPath = null;
  let psdBytes = 0;

  if (options.copyAssets !== false) {
    if (usePsd) {
      sourcePsdPath = path.join(outDir, langRig.sourcePsd);
      const packed = packWebglPartsToPsd(pack, rig, publicDir, sourcePsdPath);
      copiedTextures = packed.layerCount;
      psdBytes = packed.byteLength;
      // Remove legacy loose parts/ directory so the standard model directory only ships the editable PSD!
      const stalePartsDir = path.join(outDir, 'parts');
      if (fs.existsSync(stalePartsDir)) {
        fs.rmSync(stalePartsDir, { recursive: true, force: true });
      }
    } else {
      copiedTextures = copyDirFiles(path.join(publicDir, 'parts'), path.join(outDir, 'parts'));
    }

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
    sourcePsdPath,
    psdBytes,
    partCount: langRig.parts.length,
    copiedTextures,
  };
}

export function importLangRigToWebglPack(l2rigPath, options = {}) {
  const { baseDir, langRig, externalHead9Axis } = loadLangRigFile(l2rigPath);
  const check = validateLangRig(langRig, {
    baseDir,
    checkFiles: options.copyAssets !== false,
    externalHead9Axis,
  });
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
    if (typeof langRig.sourcePsd === 'string' && langRig.sourcePsd.length > 0) {
      const psdPath = path.resolve(baseDir, langRig.sourcePsd);
      copiedTextures = unpackPsdPartsToDir(psdPath, langRig.parts, path.join(outPublicDir, 'parts'));
    } else {
      copiedTextures = copyDirFiles(path.join(baseDir, 'parts'), path.join(outPublicDir, 'parts'));
    }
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
  node scripts/l2rig-convert.mjs export <packId> [--out <dir>] [--inline-head9axis] [--loose-parts]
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
      looseParts: Boolean(flags['loose-parts']),
      copyAssets: !flags['no-assets'],
    });
    const assetSummary = res.sourcePsdPath
      ? `${path.basename(res.sourcePsdPath)} (${(res.psdBytes / 1024 / 1024).toFixed(2)} MB, ${res.copiedTextures} layers)`
      : `${res.copiedTextures} PNGs`;
    console.log(
      `[l2rig-convert] Exported "${packId}" -> ${res.l2rigPath} (${res.partCount} parts, ${assetSummary}${res.head9AxisPath ? ', +head9axis.json' : ''})`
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
