import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import { loadLangRigFile, VALID_BLEND_MODES } from './l2rig-core.mjs';

const VALID_BLEND_SET = new Set(VALID_BLEND_MODES);
const SAFE_REL_RE = /^(?!\/)(?!.*\.\.(?:\/|$))[^\\]+$/;

// ---------------------------------------------------------------------------
// Zero-Dependency PKZIP Writer & Reader (STORE + DEFLATE, UTF-8 GPBF bit 11)
// ---------------------------------------------------------------------------

const CRC_TABLE = (() => {
  const t = new Uint32Array(256);
  for (let i = 0; i < 256; i++) {
    let c = i;
    for (let k = 0; k < 8; k++) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
    t[i] = c >>> 0;
  }
  return t;
})();

export function crc32Buffer(buf) {
  let crc = 0xffffffff;
  for (let i = 0; i < buf.length; i++) {
    crc = CRC_TABLE[(crc ^ buf[i]) & 0xff] ^ (crc >>> 8);
  }
  return (crc ^ 0xffffffff) >>> 0;
}

export function normalizeSafeRelPath(raw) {
  if (typeof raw !== 'string' || !raw.trim()) return null;
  const cleaned = raw.trim().replace(/^\.\//, '');
  if (!SAFE_REL_RE.test(cleaned)) return null;
  return cleaned;
}

/**
 * Packs a map/array of `{ name, data: Buffer|string, compress?: boolean }` entries
 * into a standard PKZIP buffer (`.l2rig`).
 * Binary artwork (`.psd`, `.png`) defaults to STORE (method 0) for instant zero-inflate load;
 * JSON/text defaults to DEFLATE (method 8).
 */
export function writeZipBuffer(entries) {
  const localParts = [];
  const cdParts = [];
  let offset = 0;

  for (const item of entries) {
    const safeName = normalizeSafeRelPath(item.name);
    if (!safeName) throw new Error(`Unsafe ZIP entry path: "${item.name}"`);
    const nameBuf = Buffer.from(safeName, 'utf8');
    const rawBuf = Buffer.isBuffer(item.data) ? item.data : Buffer.from(String(item.data), 'utf8');
    const crc = crc32Buffer(rawBuf);

    const ext = path.extname(safeName).toLowerCase();
    const shouldCompress =
      item.compress !== undefined ? Boolean(item.compress) : !(ext === '.psd' || ext === '.psb' || ext === '.png');

    let method = 0;
    let payload = rawBuf;
    if (shouldCompress && rawBuf.length > 64) {
      const deflated = zlib.deflateRawSync(rawBuf, { level: 6 });
      if (deflated.length < rawBuf.length) {
        method = 8;
        payload = deflated;
      }
    }

    const gpbf = 0x0800; // UTF-8 filename flag
    const lfh = Buffer.alloc(30);
    lfh.writeUInt32LE(0x04034b50, 0);
    lfh.writeUInt16LE(20, 4); // version needed 2.0
    lfh.writeUInt16LE(gpbf, 6);
    lfh.writeUInt16LE(method, 8);
    lfh.writeUInt16LE(0, 10); // mod time
    lfh.writeUInt16LE(0x5421, 12); // mod date
    lfh.writeUInt32LE(crc, 14);
    lfh.writeUInt32LE(payload.length, 18);
    lfh.writeUInt32LE(rawBuf.length, 22);
    lfh.writeUInt16LE(nameBuf.length, 26);
    lfh.writeUInt16LE(0, 28);

    localParts.push(lfh, nameBuf, payload);

    const cdh = Buffer.alloc(46);
    cdh.writeUInt32LE(0x02014b50, 0);
    cdh.writeUInt16LE(20, 4);
    cdh.writeUInt16LE(20, 6);
    cdh.writeUInt16LE(gpbf, 8);
    cdh.writeUInt16LE(method, 10);
    cdh.writeUInt16LE(0, 12);
    cdh.writeUInt16LE(0x5421, 14);
    cdh.writeUInt32LE(crc, 16);
    cdh.writeUInt32LE(payload.length, 20);
    cdh.writeUInt32LE(rawBuf.length, 24);
    cdh.writeUInt16LE(nameBuf.length, 28);
    cdh.writeUInt16LE(0, 30);
    cdh.writeUInt16LE(0, 32);
    cdh.writeUInt16LE(0, 34);
    cdh.writeUInt16LE(0, 36);
    cdh.writeUInt32LE(0, 38);
    cdh.writeUInt32LE(offset, 42);

    cdParts.push(cdh, nameBuf);
    offset += 30 + nameBuf.length + payload.length;
  }

  const cdBuf = Buffer.concat(cdParts);
  const eocd = Buffer.alloc(22);
  eocd.writeUInt32LE(0x06054b50, 0);
  eocd.writeUInt16LE(0, 4);
  eocd.writeUInt16LE(0, 6);
  eocd.writeUInt16LE(entries.length, 8);
  eocd.writeUInt16LE(entries.length, 10);
  eocd.writeUInt32LE(cdBuf.length, 12);
  eocd.writeUInt32LE(offset, 16);
  eocd.writeUInt16LE(0, 20);

  return Buffer.concat([...localParts, cdBuf, eocd]);
}

export function readZipBuffer(buf) {
  if (!Buffer.isBuffer(buf) || buf.length < 22) {
    throw new Error('Invalid ZIP buffer (too small)');
  }
  const minOff = Math.max(0, buf.length - 65557);
  let eocdOff = -1;
  for (let i = buf.length - 22; i >= minOff; i--) {
    if (buf.readUInt32LE(i) === 0x06054b50) {
      const commentLen = buf.readUInt16LE(i + 20);
      if (i + 22 + commentLen === buf.length) {
        eocdOff = i;
        break;
      }
    }
  }
  if (eocdOff < 0) throw new Error('ZIP EOCD signature not found');

  const count = buf.readUInt16LE(eocdOff + 10);
  const cdSize = buf.readUInt32LE(eocdOff + 12);
  const cdOff = buf.readUInt32LE(eocdOff + 16);
  const out = new Map();

  let pos = cdOff;
  for (let i = 0; i < count && pos + 46 <= cdOff + cdSize; i++) {
    if (buf.readUInt32LE(pos) !== 0x02014b50) throw new Error('Corrupt ZIP central directory');
    const method = buf.readUInt16LE(pos + 10);
    const crc = buf.readUInt32LE(pos + 16);
    const compSz = buf.readUInt32LE(pos + 20);
    const uncompSz = buf.readUInt32LE(pos + 24);
    const nameLen = buf.readUInt16LE(pos + 28);
    const extraLen = buf.readUInt16LE(pos + 30);
    const commentLen = buf.readUInt16LE(pos + 32);
    const localOff = buf.readUInt32LE(pos + 42);
    const rawName = buf.subarray(pos + 46, pos + 46 + nameLen).toString('utf8');
    pos += 46 + nameLen + extraLen + commentLen;

    if (rawName.endsWith('/')) continue;
    const safeName = normalizeSafeRelPath(rawName);
    if (!safeName) continue;

    if (buf.readUInt32LE(localOff) !== 0x04034b50) throw new Error('Corrupt ZIP local header');
    const lfNameLen = buf.readUInt16LE(localOff + 26);
    const lfExtraLen = buf.readUInt16LE(localOff + 28);
    const dataOff = localOff + 30 + lfNameLen + lfExtraLen;
    const slice = buf.subarray(dataOff, dataOff + compSz);
    let data;
    if (method === 0) data = Buffer.from(slice);
    else if (method === 8) data = zlib.inflateRawSync(slice);
    else throw new Error(`Unsupported ZIP compression method: ${method}`);

    if (data.length !== uncompSz) throw new Error(`ZIP size mismatch for ${safeName}`);
    if (crc !== 0 && crc32Buffer(data) !== crc) throw new Error(`ZIP CRC32 mismatch for ${safeName}`);
    out.set(safeName, data);
  }
  return out;
}

// ---------------------------------------------------------------------------
// Isomorphic Package Read/Write/Pack/Unpack/Validate
// ---------------------------------------------------------------------------

function collectFilesRecursive(rootDir, curDir = rootDir, out = []) {
  const entries = fs.readdirSync(curDir, { withFileTypes: true });
  for (const e of entries) {
    if (e.name === 'cache' || e.name === '.cache' || e.name === '.DS_Store') continue;
    const abs = path.join(curDir, e.name);
    if (e.isDirectory()) {
      collectFilesRecursive(rootDir, abs, out);
    } else if (e.isFile()) {
      const rel = path.relative(rootDir, abs).split(path.sep).join('/');
      out.push({ name: rel, data: fs.readFileSync(abs) });
    }
  }
  return out;
}

export function packDirectoryToL2Rig(dirPath, outZipPath) {
  const absDir = path.resolve(dirPath);
  const absOut = path.resolve(outZipPath);
  if (!fs.existsSync(path.join(absDir, 'manifest.json'))) {
    throw new Error(`Not a LangRig v2 directory (missing manifest.json): ${absDir}`);
  }
  const entries = collectFilesRecursive(absDir);
  entries.sort((a, b) => a.name.localeCompare(b.name));
  const zipBuf = writeZipBuffer(entries);
  fs.mkdirSync(path.dirname(absOut), { recursive: true });
  const tmpPath = `${absOut}.tmp`;
  fs.writeFileSync(tmpPath, zipBuf);
  fs.renameSync(tmpPath, absOut);
  return { ok: true, outPath: absOut, entryCount: entries.length, bytes: zipBuf.length };
}

export function unpackL2RigToDirectory(zipPath, outDir) {
  const absZip = path.resolve(zipPath);
  const absOut = path.resolve(outDir);
  const map = readZipBuffer(fs.readFileSync(absZip));
  fs.mkdirSync(absOut, { recursive: true });
  for (const [rel, data] of map.entries()) {
    const dst = path.join(absOut, ...rel.split('/'));
    fs.mkdirSync(path.dirname(dst), { recursive: true });
    fs.writeFileSync(dst, data);
  }
  return { ok: true, outDir: absOut, entryCount: map.size };
}

export function loadL2RigPackageMap(packagePath) {
  const abs = path.resolve(packagePath);
  const st = fs.statSync(abs);
  if (st.isDirectory()) {
    const entries = collectFilesRecursive(abs);
    const map = new Map();
    for (const e of entries) map.set(e.name, e.data);
    return { isArchive: false, rootPath: abs, files: map };
  }
  if (path.basename(abs).toLowerCase() === 'manifest.json') {
    const dir = path.dirname(abs);
    const entries = collectFilesRecursive(dir);
    const map = new Map();
    for (const e of entries) map.set(e.name, e.data);
    return { isArchive: false, rootPath: dir, files: map };
  }
  return { isArchive: true, rootPath: abs, files: readZipBuffer(fs.readFileSync(abs)) };
}

export function validateLangRigV2(packagePath) {
  const errors = [];
  let pkg;
  try {
    pkg = loadL2RigPackageMap(packagePath);
  } catch (err) {
    return { ok: false, errors: [`Failed to open package: ${err.message}`] };
  }

  const readJson = (rel) => {
    if (!pkg.files.has(rel)) {
      errors.push(`Missing required entry: ${rel}`);
      return null;
    }
    try {
      return JSON.parse(pkg.files.get(rel).toString('utf8'));
    } catch (err) {
      errors.push(`Invalid JSON in ${rel}: ${err.message}`);
      return null;
    }
  };

  const manifest = readJson('manifest.json');
  if (!manifest) return { ok: false, errors };
  if (manifest.schema !== 'langrig/2.0') errors.push(`manifest.schema must be "langrig/2.0", got ${manifest.schema}`);
  if (!manifest.id || typeof manifest.id !== 'string') errors.push('manifest.id must be a non-empty string');
  if (!manifest.canvas || !(manifest.canvas.width >= 16) || !(manifest.canvas.height >= 16)) {
    errors.push('manifest.canvas width/height must be >= 16');
  }
  if (!manifest.entrypoints || !manifest.entrypoints.graph || !manifest.entrypoints.params) {
    errors.push('manifest.entrypoints.graph and manifest.entrypoints.params are required');
  }

  if (manifest.artwork?.primary && !pkg.files.has(manifest.artwork.primary)) {
    errors.push(`Missing artwork.primary: ${manifest.artwork.primary}`);
  }

  const graph = manifest.entrypoints?.graph ? readJson(manifest.entrypoints.graph) : null;
  const params = manifest.entrypoints?.params ? readJson(manifest.entrypoints.params) : null;

  const nodeIds = new Set();
  if (graph) {
    if (graph.schema !== 'langrig.graph/2.0') errors.push('graph.schema must be "langrig.graph/2.0"');
    if (!Array.isArray(graph.nodes) || graph.nodes.length === 0) {
      errors.push('graph.nodes must be a non-empty array');
    } else {
      for (const n of graph.nodes) {
        if (!n.id) errors.push('graph node missing id');
        else if (nodeIds.has(n.id)) errors.push(`Duplicate node id: ${n.id}`);
        else nodeIds.add(n.id);
        if (n.blendMode && !VALID_BLEND_SET.has(n.blendMode)) {
          errors.push(`Node "${n.id}" has invalid blendMode "${n.blendMode}"`);
        }
      }
      for (const n of graph.nodes) {
        if (n.parentId && !nodeIds.has(n.parentId)) {
          errors.push(`Node "${n.id}" references unknown parentId "${n.parentId}"`);
        }
        const clips = Array.isArray(n.clipBy) ? n.clipBy : n.clipBy ? [n.clipBy] : [];
        for (const c of clips) {
          if (!nodeIds.has(c)) errors.push(`Node "${n.id}" clipBy references unknown node "${c}"`);
        }
      }
    }
  }

  const paramIds = new Set();
  if (params) {
    if (params.schema !== 'langrig.params/2.0') errors.push('params.schema must be "langrig.params/2.0"');
    for (const p of params.parameters || []) {
      if (!p.id) errors.push('parameter missing id');
      else paramIds.add(p.id);
      if (!(p.min <= p.default && p.default <= p.max)) {
        errors.push(`Parameter "${p.id}" violates min <= default <= max`);
      }
    }
    for (const b of params.bindings || []) {
      if (!nodeIds.has(b.targetNodeId)) {
        errors.push(`Binding "${b.id}" targets unknown node "${b.targetNodeId}"`);
      }
      for (const inp of b.inputs || []) {
        if (!paramIds.has(inp)) errors.push(`Binding "${b.id}" references unknown param "${inp}"`);
      }
    }
  }

  if (manifest.entrypoints?.physics) {
    const phys = readJson(manifest.entrypoints.physics);
    if (phys && phys.schema !== 'langrig.physics/2.0') {
      errors.push('physics.schema must be "langrig.physics/2.0"');
    }
  }
  if (manifest.entrypoints?.semantics) {
    const sem = readJson(manifest.entrypoints.semantics);
    if (sem && sem.schema !== 'langrig.semantics/2.0') {
      errors.push('semantics.schema must be "langrig.semantics/2.0"');
    }
  }
  for (const expRel of manifest.entrypoints?.expressions || []) {
    const exp = readJson(expRel);
    if (exp && exp.schema !== 'langrig.expression/2.0') {
      errors.push(`${expRel}: schema must be "langrig.expression/2.0"`);
    }
  }

  return {
    ok: errors.length === 0,
    isArchive: pkg.isArchive,
    id: manifest?.id || null,
    name: manifest?.name || null,
    nodeCount: nodeIds.size,
    paramCount: paramIds.size,
    entryCount: pkg.files.size,
    errors,
  };
}

// ---------------------------------------------------------------------------
// Lossless LangRig v1 (*.l2rig.json) -> LangRig v2 (.l2rig ZIP or Directory)
// ---------------------------------------------------------------------------

const HEAD_ATTACHED_ROLES = new Set([
  'HEAD_FIN',
  'CAT_EAR',
  'MAID_HEADDRESS',
  'EAR',
  'FACE_BASE',
  'FACE_EXTRA',
  'BLUSH',
  'NOSE',
  'GLASSES',
  'EYE_SCLERA',
  'EYE_IRIS',
  'EYE_PUPIL',
  'EYE_HIGHLIGHT_MAIN',
  'EYE_HIGHLIGHT_SUB',
  'EYE_STARRY',
  'EYE_LASHES_UPPER',
  'EYE_LASHES_LOWER',
  'EYE_CREASE',
  'EYE_CLOSED',
  'EYE_GENERIC',
  'BROW',
  'MOUTH_CLOSED',
  'MOUTH_POUT',
  'MOUTH_CAVITY',
  'MOUTH_TEETH',
  'MOUTH_TONGUE',
  'MOUTH_TONGUE_OUT',
  'MOUTH_GENERIC',
  'HAIR_SIDE',
  'HAIR_BANGS',
  'HAIR_BACK_STRAND',
  'BACK_HAIR_WARP',
  'TWINTAIL',
  'AHOGE',
  'PROP_HEAD',
  'FALLBACK_HEAD',
]);

export function migrateV1ToV2({ inputPath, outPath, packZip = true }) {
  const { baseDir, langRig, externalHead9Axis } = loadLangRigFile(inputPath);
  const modelId = langRig.meta?.id || 'model';
  const modelName = langRig.meta?.name || modelId;
  const psdSourceAbs = langRig.sourcePsd ? path.resolve(baseDir, langRig.sourcePsd) : null;
  if (!psdSourceAbs || !fs.existsSync(psdSourceAbs)) {
    throw new Error(`v1 sourcePsd not found: ${psdSourceAbs || '(empty)'}`);
  }

  const headPivot = langRig.anchors?.headPivot || [
    Math.round((langRig.canvas?.width || 996) * 0.5),
    Math.round((langRig.canvas?.height || 1328) * 0.34),
  ];
  const neckPivot = langRig.anchors?.neckPivot || [headPivot[0], headPivot[1] + 90];

  // Build hierarchical v2 graph.json (Root -> Body -> Head -> MeshParts)
  const nodes = [
    { id: 'Root', type: 'group', name: 'Root', parentId: null, pivot: [neckPivot[0], neckPivot[1]] },
    { id: 'Body', type: 'group', name: 'Body', parentId: 'Root', pivot: [neckPivot[0], neckPivot[1]] },
    { id: 'Head', type: 'group', name: 'Head', parentId: 'Body', pivot: [headPivot[0], headPivot[1]] },
  ];

  const nodeTags = {};
  const legacyPartMeta = {};

  for (const part of langRig.parts || []) {
    const isHead =
      HEAD_ATTACHED_ROLES.has(part.role) ||
      part.group === 'head' ||
      part.group === 'face' ||
      part.group === 'hair';
    const node = {
      id: part.id,
      type: 'mesh_part',
      name: part.name || part.id,
      ...(part.nameZh ? { nameZh: part.nameZh } : {}),
      parentId: isHead ? 'Head' : 'Body',
      visible: part.visible !== false,
      opacity: typeof part.opacity === 'number' ? part.opacity : 1.0,
      zIndex: typeof part.zIndex === 'number' ? part.zIndex : 0,
      blendMode: part.blendMode || 'auto',
      pivot: Array.isArray(part.pivot) ? part.pivot : [0, 0],
      bounds: part.bounds || { x: 0, y: 0, w: 1, h: 1 },
      clipBy: part.clipBy || null,
      source: {
        psd: 'artwork/main.psd',
        layerName: part.layer || part.id,
      },
      mesh: {
        cols: part.meshCols || 4,
        rows: part.meshRows || 4,
      },
    };
    nodes.push(node);

    nodeTags[part.id] = {
      semanticRole: part.role || 'BODY_GENERIC',
      side: part.id.includes('_L') ? 'L' : part.id.includes('_R') ? 'R' : 'center',
      tags: [part.group || 'body', ...(part.role ? [part.role.toLowerCase()] : [])],
    };

    legacyPartMeta[part.id] = {
      group: part.group || 'body',
      ...(part.attach ? { attach: part.attach } : {}),
      ...(typeof part.physicsScale === 'number' ? { physicsScale: part.physicsScale } : {}),
      ...(part.overBangs === false ? { overBangs: false } : {}),
      ...(part.glowOverlay ? { glowOverlay: true, glowPhase: part.glowPhase || 0 } : {}),
      ...(part.zShiftByAngleX ? { zShiftByAngleX: part.zShiftByAngleX } : {}),
      ...(part.grip ? { grip: part.grip } : {}),
    };
  }

  const graphDoc = {
    schema: 'langrig.graph/2.0',
    nodes,
  };

  const parameters = (langRig.parameters || []).map((p) => ({
    id: p.id,
    name: p.name || p.label || p.id,
    ...(p.nameZh || p.labelZh ? { nameZh: p.nameZh || p.labelZh } : {}),
    ...(p.group ? { group: p.group } : {}),
    min: Number(p.min ?? -1),
    default: Number(p.default ?? p.defaultValue ?? 0),
    max: Number(p.max ?? 1),
  }));

  const paramsDoc = {
    schema: 'langrig.params/2.0',
    parameters,
    bindings: [
      {
        id: 'head_yaw_x',
        targetNodeId: 'Head',
        property: 'translateX',
        inputs: ['ParamAngleX'],
        combine: 'add',
        keyforms: [
          { coords: [-30], value: -18 },
          { coords: [0], value: 0 },
          { coords: [30], value: 18 },
        ],
      },
      {
        id: 'head_roll_z',
        targetNodeId: 'Head',
        property: 'rotation',
        inputs: ['ParamAngleZ'],
        combine: 'add',
        keyforms: [
          { coords: [-30], value: -18 },
          { coords: [0], value: 0 },
          { coords: [30], value: 18 },
        ],
      },
    ].filter((b) => parameters.some((p) => p.id === b.inputs[0])),
  };

  // Physics chains from v1 physics.chains
  const v1Chains = langRig.physics?.chains || {};
  const physicsChains = Object.entries(v1Chains).map(([chainId, def]) => ({
    id: chainId,
    name: chainId,
    enabled: true,
    ...(def.asymmetry ? { asymmetry: def.asymmetry } : {}),
    inputs: [{ paramId: 'ParamAngleX', weight: 1.0, axis: 'x' }],
    pendulums: (def.nodes || []).map((n) => ({
      length: n.length,
      reaction: n.reaction ?? 1.0,
      damping: n.damping,
      stiffness: n.stiffness,
      scale: n.scale ?? 1.0,
    })),
    outputs: [],
  }));

  const physicsDoc = {
    schema: 'langrig.physics/2.0',
    substepHz: 480,
    gravity: [0, 1],
    wind: [0, 0],
    ...(langRig.physics?.softLimits ? { softLimits: langRig.physics.softLimits } : {}),
    chains: physicsChains,
  };

  const semanticsDoc = {
    schema: 'langrig.semantics/2.0',
    anchors: {
      ...(langRig.anchors?.headPivot ? { headPivot: langRig.anchors.headPivot } : {}),
      ...(langRig.anchors?.neckPivot ? { neckPivot: langRig.anchors.neckPivot } : {}),
      ...(langRig.anchors?.eyeLCenter ? { eyeLCenter: langRig.anchors.eyeLCenter } : {}),
      ...(langRig.anchors?.eyeRCenter ? { eyeRCenter: langRig.anchors.eyeRCenter } : {}),
      ...(langRig.anchors?.mouthCenter ? { mouthCenter: langRig.anchors.mouthCenter } : {}),
    },
    nodeTags,
    kinematicsHints: {
      ...(langRig.anchors?.bust ? { bust: langRig.anchors.bust } : {}),
      ...(langRig.anchors?.faceTurn ? { faceTurn: langRig.anchors.faceTurn } : {}),
      ...(langRig.anchors?.expressionAxes ? { expressionAxes: langRig.anchors.expressionAxes } : {}),
      legacyPartMeta,
    },
  };

  const expressionFiles = [];
  const expressionEntrypoints = [];
  for (const exp of langRig.expressions || []) {
    const expId = String(exp.id || 'expr').replace(/[^A-Za-z0-9_.-]+/g, '_');
    const rel = `animation/expressions/${expId}.exp.json`;
    expressionEntrypoints.push(rel);
    expressionFiles.push({
      name: rel,
      data: JSON.stringify(
        {
          schema: 'langrig.expression/2.0',
          id: exp.id,
          name: exp.name || exp.id,
          ...(exp.nameZh ? { nameZh: exp.nameZh } : {}),
          fadeInSec: 0.25,
          fadeOutSec: 0.25,
          params: Object.entries(exp.params || {}).map(([pid, val]) => ({
            id: pid,
            value: Number(val),
            blend: 'override',
          })),
        },
        null,
        2
      ),
    });
  }

  const head9Obj = externalHead9Axis || langRig.head9Axis || null;
  const h9Rel = head9Obj ? 'rig/head9axis.v1.json' : null;

  const manifestDoc = {
    schema: 'langrig/2.0',
    id: modelId,
    name: modelName,
    version: langRig.meta?.rigVersion || langRig.version || '2.0.0',
    canvas: {
      width: langRig.canvas?.width || 996,
      height: langRig.canvas?.height || 1328,
      origin: 'top-left',
    },
    artwork: {
      primary: 'artwork/main.psd',
    },
    entrypoints: {
      graph: 'rig/graph.json',
      params: 'rig/params.json',
      physics: 'rig/physics.json',
      semantics: 'rig/semantics.json',
      ...(expressionEntrypoints.length > 0 ? { expressions: expressionEntrypoints } : {}),
    },
    legacyCompat: {
      sourceVersion: langRig.version || '1.0.0',
      proceduralProfile: 'langrig-v1',
      ...(langRig.render ? { render: langRig.render } : {}),
      ...(langRig.kinematics ? { kinematics: langRig.kinematics } : {}),
      ...(langRig.physics?.defaults ? { physicsDefaults: langRig.physics.defaults } : {}),
      ...(h9Rel ? { head9AxisRef: h9Rel } : {}),
    },
  };

  const entries = [
    { name: 'manifest.json', data: JSON.stringify(manifestDoc, null, 2) + '\n' },
    { name: 'artwork/main.psd', data: fs.readFileSync(psdSourceAbs), compress: false },
    { name: 'rig/graph.json', data: JSON.stringify(graphDoc, null, 2) + '\n' },
    { name: 'rig/params.json', data: JSON.stringify(paramsDoc, null, 2) + '\n' },
    { name: 'rig/physics.json', data: JSON.stringify(physicsDoc, null, 2) + '\n' },
    { name: 'rig/semantics.json', data: JSON.stringify(semanticsDoc, null, 2) + '\n' },
    ...expressionFiles,
  ];
  if (head9Obj && h9Rel) {
    entries.push({ name: h9Rel, data: JSON.stringify(head9Obj) });
  }
  const avatarPng = path.join(baseDir, 'avatar.png');
  if (fs.existsSync(avatarPng)) {
    manifestDoc.preview = 'preview.png';
    entries[0].data = JSON.stringify(manifestDoc, null, 2) + '\n';
    entries.push({ name: 'preview.png', data: fs.readFileSync(avatarPng), compress: false });
  }

  const absOut = path.resolve(outPath);
  if (packZip) {
    const zipBuf = writeZipBuffer(entries);
    fs.mkdirSync(path.dirname(absOut), { recursive: true });
    const tmpPath = `${absOut}.tmp`;
    fs.writeFileSync(tmpPath, zipBuf);
    fs.renameSync(tmpPath, absOut);
    const val = validateLangRigV2(absOut);
    if (!val.ok) {
      throw new Error(`Migrated v2 ZIP failed validation: ${val.errors.join('; ')}`);
    }
    return {
      ok: true,
      mode: 'zip',
      outPath: absOut,
      bytes: zipBuf.length,
      entryCount: entries.length,
      partCount: (langRig.parts || []).length,
      expressionCount: expressionFiles.length,
      hasHead9Axis: Boolean(head9Obj),
    };
  }

  fs.mkdirSync(absOut, { recursive: true });
  for (const e of entries) {
    const dst = path.join(absOut, ...e.name.split('/'));
    fs.mkdirSync(path.dirname(dst), { recursive: true });
    fs.writeFileSync(dst, Buffer.isBuffer(e.data) ? e.data : Buffer.from(String(e.data), 'utf8'));
  }
  const val = validateLangRigV2(absOut);
  if (!val.ok) {
    throw new Error(`Migrated v2 directory failed validation: ${val.errors.join('; ')}`);
  }
  return {
    ok: true,
    mode: 'directory',
    outDir: absOut,
    entryCount: entries.length,
    partCount: (langRig.parts || []).length,
    expressionCount: expressionFiles.length,
    hasHead9Axis: Boolean(head9Obj),
  };
}
