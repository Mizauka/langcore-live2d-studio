import fs from 'node:fs';
import path from 'node:path';
import {
  DEFAULT_FACE_TRACKING_CONFIG,
  EXPRESSION_PRESETS,
  PARAM_DEFINITIONS,
} from '../src/types/live2d.ts';
import { listExpressionPresets } from '../src/characters/expressions.ts';
import { classifyPartRole, PartRole } from '../src/engine/partRole.ts';
import { readPsdLayers } from './psd-codec.mjs';

const ROLE_NAME_BY_ID = Object.freeze(
  Object.fromEntries(Object.entries(PartRole).map(([name, code]) => [code, name]))
);

export const DEFAULT_KINEMATICS = Object.freeze({
  neck: {
    rollFollow: 0.08,
    overTabRoll: 0.12,
    followX: 0.025,
    uprightOnBodyRoll: 1.0,
    pitchLengthScale: 0.08,
    collarPinned: true,
  },
  head: {
    skull3D: true,
    turnRad: 0.66,
    turnSqueeze: 0.717,
    rollScale: 0.65,
    chinLockStrength: 0.68,
    chinLockStartV: 0.58,
    noseProfileShadow: true,
    faceTurnPlaneShade: true,
  },
  hair: {
    backGravityRelax: 0.80,
    sideGravityRelax: 0.58,
    chestDarkConstantWidth: true,
  },
  mouth: {
    mode: 'continuous-bend',
    noTeeth: true,
    tongueOutMinOpen: 0.30,
  },
  eyes: {
    lashBend: true,
    overBangsLashAlpha: 0.28,
    overBangsBrowAlpha: 0.68,
  },
});

export const DEFAULT_PHYSICS_SPEC = Object.freeze({
  defaults: {
    enabled: true,
    hairStiffness: 1.0,
    hairDamping: 0.72,
    eyeJellyIntensity: 1.0,
    clothIntensity: 1.15,
    earBounce: 1.1,
    bustIntensity: 1.0,
    bustSoftness: 1.0,
    breathEnabled: true,
    breathSpeed: 1.0,
    breathAmp: 1.0,
    autoBlink: true,
    blinkInterval: 3.4,
    ledPulse: true,
  },
  softLimits: {
    outKnee: 0.70,
    outLimit: 1.25,
    brakeStart: 0.52,
    brakeEnd: 1.18,
    springKnee: 0.84,
  },
  chains: {
    hairFront: {
      nodes: [{ length: 0.8, reaction: 0.95, damping: 6.4, stiffness: 52, scale: 1.0 }],
    },
    hairSide: {
      nodes: [
        { length: 0.95, reaction: 1.0, damping: 5.5, stiffness: 46, scale: 0.85 },
        { length: 1.25, reaction: 1.15, damping: 4.4, stiffness: 36, scale: 1.15 },
      ],
    },
    hairSideL: {
      nodes: [
        { length: 0.95, reaction: 1.0, damping: 5.5, stiffness: 46, scale: 0.85 },
        { length: 1.25, reaction: 1.15, damping: 4.4, stiffness: 36, scale: 1.15 },
      ],
      asymmetry: { outwardSign: 1, inwardKnee: 0.16, inwardSpan: 0.14, approachStart: 0.45 },
    },
    hairSideR: {
      nodes: [
        { length: 0.95, reaction: 1.0, damping: 5.5, stiffness: 46, scale: 0.85 },
        { length: 1.25, reaction: 1.15, damping: 4.4, stiffness: 36, scale: 1.15 },
      ],
      asymmetry: { outwardSign: -1, inwardKnee: 0.16, inwardSpan: 0.14, approachStart: 0.45 },
    },
    hairBack: {
      nodes: [
        { length: 1.15, reaction: 0.92, damping: 5.0, stiffness: 38, scale: 0.85 },
        { length: 1.45, reaction: 1.1, damping: 4.0, stiffness: 30, scale: 1.15 },
      ],
    },
    ahoge: {
      nodes: [{ length: 0.65, reaction: 1.45, damping: 3.6, stiffness: 68, scale: 1.15 }],
    },
    catEar: {
      nodes: [{ length: 0.6, reaction: 1.25, damping: 5.4, stiffness: 88, scale: 1.0 }],
    },
    eyeJellyX: {
      nodes: [{ length: 0.55, reaction: 1.35, damping: 4.2, stiffness: 95, scale: 1.0 }],
    },
    eyeJellyY: {
      nodes: [{ length: 0.55, reaction: 1.45, damping: 4.0, stiffness: 98, scale: 1.0 }],
    },
    lashWiggle: {
      nodes: [{ length: 0.45, reaction: 1.5, damping: 5.8, stiffness: 120, scale: 1.0 }],
    },
    skirt: {
      nodes: [{ length: 1.45, reaction: 0.95, damping: 4.3, stiffness: 32, scale: 1.05 }],
    },
    ribbon: {
      nodes: [
        { length: 1.1, reaction: 1.15, damping: 3.8, stiffness: 34, scale: 0.85 },
        { length: 1.4, reaction: 1.35, damping: 3.1, stiffness: 26, scale: 1.2 },
      ],
    },
    tail: {
      nodes: [
        { length: 1.05, reaction: 0.9, damping: 3.4, stiffness: 28, scale: 0.85 },
        { length: 1.35, reaction: 1.15, damping: 2.8, stiffness: 22, scale: 1.05 },
        { length: 1.65, reaction: 1.35, damping: 2.3, stiffness: 17, scale: 1.2 },
      ],
    },
  },
});

export function cloneJson(value) {
  return JSON.parse(JSON.stringify(value));
}

function normalizeRelativePartSrc(rawSrc, assetBase) {
  const s = String(rawSrc || '').replace(/\\/g, '/');
  const idx = s.lastIndexOf('parts/');
  if (idx >= 0) return s.slice(idx);
  const baseNorm = String(assetBase || '').replace(/\\/g, '/').replace(/\/+$/, '');
  if (baseNorm && s.startsWith(baseNorm + '/')) {
    return s.slice(baseNorm.length + 1);
  }
  return s.replace(/^\.\//, '');
}

function detectPartSrcPrefix(parts) {
  for (const part of parts || []) {
    const s = String(part?.src || '').replace(/\\/g, '/');
    const idx = s.lastIndexOf('parts/');
    if (idx > 0) return s.slice(0, idx);
  }
  return '';
}

/**
 * Converts a WebGL character pack (`pack.json` + `rig.json`) into a LangRig v1 object
 * plus optional external `head9Axis` payload.
 */
export function buildLangRigFromWebgl(pack, rig, options = {}) {
  const splitHead9Axis = options.splitHead9Axis !== false;
  const usePsd = options.usePsd !== false;
  const sourcePsd = usePsd ? (options.sourcePsd || `${pack.id}.psd`) : null;
  const schemaRef = options.schemaRef ?? '../../schemas/l2rig.schema.json';
  const partSrcPrefix = detectPartSrcPrefix(rig.parts);
  const renderCfg = cloneJson(pack.render || {});

  const kinematics = cloneJson(DEFAULT_KINEMATICS);
  kinematics.neck.collarPinned = renderCfg.collarTop !== undefined && renderCfg.collarTop !== null;
  kinematics.head.skull3D = Boolean(rig.faceTurn);
  kinematics.mouth.mode = renderCfg.mouthBend === false ? 'classic' : 'continuous-bend';
  kinematics.mouth.noTeeth = !(rig.parts || []).some((p) => p.id.startsWith('mouth_teeth'));
  kinematics.eyes.lashBend = renderCfg.lashBend !== false;

  const expressions = listExpressionPresets(pack).map((e) => cloneJson(e));
  const hasPackExpressions = Array.isArray(pack.expressions) && pack.expressions.length > 0;

  const nonDefaultSrcById = {};
  const parts = (rig.parts || []).map((p) => {
    const classified = classifyPartRole(p);
    const relSrc = normalizeRelativePartSrc(p.src, pack.assetBase);
    if (relSrc !== `parts/${p.id}.png`) {
      nonDefaultSrcById[p.id] = relSrc;
    }
    const out = {
      id: p.id,
      name: p.name,
      nameZh: p.nameZh,
      group: p.group,
      role: ROLE_NAME_BY_ID[classified.role] || 'FALLBACK_BODY',
      ...(usePsd ? { layer: p.id } : { src: relSrc }),
      zIndex: p.zIndex,
      pivot: [...p.pivot],
      bounds: { x: p.bounds.x, y: p.bounds.y, w: p.bounds.w, h: p.bounds.h },
      meshCols: p.meshCols,
      meshRows: p.meshRows,
      visible: Boolean(p.visible),
      opacity: p.opacity,
    };
    if (p.clipBy !== undefined) out.clipBy = p.clipBy;
    if (p.grip !== undefined) out.grip = cloneJson(p.grip);
    if (p.angleOpacity !== undefined) out.angleOpacity = cloneJson(p.angleOpacity);
    if (p.zShiftByAngleX !== undefined) out.zShiftByAngleX = cloneJson(p.zShiftByAngleX);
    if (p.physicsScale !== undefined) out.physicsScale = p.physicsScale;
    if (p.attach !== undefined) out.attach = p.attach;
    if (p.overBangs !== undefined) out.overBangs = p.overBangs;
    if (p.glowOverlay !== undefined) out.glowOverlay = p.glowOverlay;
    if (p.glowPhase !== undefined) out.glowPhase = p.glowPhase;
    return out;
  });

  const head9AxisData = rig.head9Axis ? cloneJson(rig.head9Axis) : null;

  const langRig = {
    $schema: schemaRef,
    format: 'langcore-rig',
    version: '1.0.0',
    meta: {
      id: pack.id,
      name: rig.modelName || pack.id,
      rigVersion: rig.version || '1.0.0',
      accent: pack.accent || '#18B8A8',
      order: pack.order ?? 0,
      ...(pack.license ? { license: pack.license } : {}),
      ...(pack.creator ? { creator: cloneJson(pack.creator) } : {}),
      ...(pack.avatar ? { avatar: cloneJson(pack.avatar) } : {}),
      ...(pack.i18n ? { i18n: cloneJson(pack.i18n) } : {}),
      ...(hasPackExpressions ? { packExpressions: cloneJson(pack.expressions) } : {}),
      webglOrigin: {
        packSchema: pack.schema ?? 1,
        rigSchema: rig.schema ?? 2,
        assetBase: pack.assetBase || `./characters/${pack.id}`,
        rigFile: pack.rig || 'rig.json',
        partSrcPrefix,
        ...(Object.keys(nonDefaultSrcById).length > 0 ? { partSrcById: nonDefaultSrcById } : {}),
      },
    },
    ...(sourcePsd ? { sourcePsd } : {}),
    canvas: {
      width: rig.canvasWidth,
      height: rig.canvasHeight,
    },
    anchors: {
      headPivot: [...rig.headPivot],
      neckPivot: [...rig.neckPivot],
      eyeLCenter: [...rig.eyeLCenter],
      eyeRCenter: [...rig.eyeRCenter],
      mouthCenter: [...rig.mouthCenter],
      ...(rig.bust ? { bust: cloneJson(rig.bust) } : {}),
      ...(rig.faceTurn ? { faceTurn: cloneJson(rig.faceTurn) } : {}),
      ...(rig.expressionAxes ? { expressionAxes: cloneJson(rig.expressionAxes) } : {}),
    },
    render: renderCfg,
    kinematics,
    physics: cloneJson(DEFAULT_PHYSICS_SPEC),
    parameters: PARAM_DEFINITIONS.map((d) => cloneJson(d)),
    expressions,
    tracking: {
      mirror: DEFAULT_FACE_TRACKING_CONFIG.mirror,
      smoothing: DEFAULT_FACE_TRACKING_CONFIG.smoothing,
      headSensitivity: DEFAULT_FACE_TRACKING_CONFIG.headSensitivity,
      eyeSensitivity: DEFAULT_FACE_TRACKING_CONFIG.eyeSensitivity,
      mouthSensitivity: DEFAULT_FACE_TRACKING_CONFIG.mouthSensitivity,
    },
    head9AxisRef: head9AxisData && splitHead9Axis ? 'head9axis.json' : null,
    ...(head9AxisData && !splitHead9Axis ? { head9Axis: head9AxisData } : {}),
    parts,
  };

  return {
    langRig,
    head9Axis: head9AxisData && splitHead9Axis ? head9AxisData : null,
  };
}

/**
 * Reconstructs exact WebGL `pack.json` and `rig.json` from a LangRig v1 object
 * (and optional resolved external `head9Axis`).
 */
export function buildWebglFromLangRig(langRig, externalHead9Axis = null) {
  const origin = langRig.meta?.webglOrigin || {};
  const id = langRig.meta.id;
  const partSrcPrefix =
    typeof origin.partSrcPrefix === 'string' && origin.partSrcPrefix.length > 0
      ? origin.partSrcPrefix
      : '';

  const pack = {
    schema: origin.packSchema ?? 1,
    id,
    ...(langRig.meta.creator ? { creator: cloneJson(langRig.meta.creator) } : {}),
    order: langRig.meta.order ?? 0,
    ...(langRig.meta.accent ? { accent: langRig.meta.accent } : {}),
    assetBase: origin.assetBase || `./characters/${id}`,
    rig: origin.rigFile || 'rig.json',
    ...(langRig.meta.avatar ? { avatar: cloneJson(langRig.meta.avatar) } : {}),
    ...(langRig.render ? { render: cloneJson(langRig.render) } : {}),
    ...(langRig.meta.license ? { license: langRig.meta.license } : {}),
    ...(langRig.meta.i18n ? { i18n: cloneJson(langRig.meta.i18n) } : {}),
    ...(langRig.meta.packExpressions ? { expressions: cloneJson(langRig.meta.packExpressions) } : {}),
  };

  const head9Axis = externalHead9Axis
    ? cloneJson(externalHead9Axis)
    : langRig.head9Axis
      ? cloneJson(langRig.head9Axis)
      : undefined;

  const parts = (langRig.parts || []).map((p) => {
    const rawRel = p.src || origin.partSrcById?.[p.id] || `parts/${p.id}.png`;
    const src =
      partSrcPrefix && !rawRel.startsWith(partSrcPrefix)
        ? partSrcPrefix + rawRel.replace(/^\.\//, '')
        : rawRel;
    const out = {
      id: p.id,
      name: p.name,
      nameZh: p.nameZh,
      group: p.group,
      src,
      zIndex: p.zIndex,
      pivot: [...p.pivot],
      bounds: { x: p.bounds.x, y: p.bounds.y, w: p.bounds.w, h: p.bounds.h },
      meshCols: p.meshCols,
      meshRows: p.meshRows,
      visible: Boolean(p.visible),
      opacity: p.opacity,
    };
    if (p.clipBy !== undefined) out.clipBy = p.clipBy;
    if (p.grip !== undefined) out.grip = cloneJson(p.grip);
    if (p.angleOpacity !== undefined) out.angleOpacity = cloneJson(p.angleOpacity);
    if (p.zShiftByAngleX !== undefined) out.zShiftByAngleX = cloneJson(p.zShiftByAngleX);
    if (p.physicsScale !== undefined) out.physicsScale = p.physicsScale;
    if (p.attach !== undefined) out.attach = p.attach;
    if (p.overBangs !== undefined) out.overBangs = p.overBangs;
    if (p.glowOverlay !== undefined) out.glowOverlay = p.glowOverlay;
    if (p.glowPhase !== undefined) out.glowPhase = p.glowPhase;
    return out;
  });

  const rig = {
    schema: origin.rigSchema ?? 2,
    modelName: langRig.meta.name,
    version: langRig.meta.rigVersion || '1.0.0',
    headPivot: [...langRig.anchors.headPivot],
    neckPivot: [...langRig.anchors.neckPivot],
    eyeLCenter: [...langRig.anchors.eyeLCenter],
    eyeRCenter: [...langRig.anchors.eyeRCenter],
    mouthCenter: [...langRig.anchors.mouthCenter],
    ...(langRig.anchors.bust ? { bust: cloneJson(langRig.anchors.bust) } : {}),
    ...(langRig.anchors.faceTurn ? { faceTurn: cloneJson(langRig.anchors.faceTurn) } : {}),
    ...(langRig.anchors.expressionAxes
      ? { expressionAxes: cloneJson(langRig.anchors.expressionAxes) }
      : {}),
    ...(head9Axis ? { head9Axis } : {}),
    canvasWidth: langRig.canvas.width,
    canvasHeight: langRig.canvas.height,
    parts,
  };

  return { pack, rig };
}

export function loadLangRigFile(l2rigPath) {
  const absPath = path.resolve(l2rigPath);
  const baseDir = path.dirname(absPath);
  const langRig = JSON.parse(fs.readFileSync(absPath, 'utf8'));
  let externalHead9Axis = null;
  if (typeof langRig.head9AxisRef === 'string' && langRig.head9AxisRef.length > 0) {
    const h9Path = path.resolve(baseDir, langRig.head9AxisRef);
    if (fs.existsSync(h9Path)) {
      externalHead9Axis = JSON.parse(fs.readFileSync(h9Path, 'utf8'));
    }
  }
  return { absPath, baseDir, langRig, externalHead9Axis };
}

function isVec2(v) {
  return Array.isArray(v) && v.length === 2 && Number.isFinite(v[0]) && Number.isFinite(v[1]);
}

function validateGridSet(gridSet, label, errors) {
  if (!gridSet || typeof gridSet !== 'object') return;
  const poseKeys = [
    'center',
    'left',
    'right',
    'up',
    'down',
    'upLeft',
    'upRight',
    'downLeft',
    'downRight',
  ];
  for (const key of poseKeys) {
    const pose = gridSet[key];
    if (!pose) continue;
    if (!Array.isArray(pose.dx) || pose.dx.length !== 16 || !pose.dx.every(Number.isFinite)) {
      errors.push(`${label}.${key}.dx must be a finite 16-element number array`);
    }
    if (!Array.isArray(pose.dy) || pose.dy.length !== 16 || !pose.dy.every(Number.isFinite)) {
      errors.push(`${label}.${key}.dy must be a finite 16-element number array`);
    }
  }
}

/**
 * Full structural & semantic validator for LangRig v1 files.
 */
export function validateLangRig(langRig, options = {}) {
  const errors = [];
  const warnings = [];
  const baseDir = options.baseDir || null;
  const checkFiles = Boolean(options.checkFiles && baseDir);

  if (!langRig || typeof langRig !== 'object') {
    return { ok: false, errors: ['Root document must be a JSON object'], warnings };
  }
  if (langRig.format !== 'langcore-rig') {
    errors.push(`format must be "langcore-rig" (got ${JSON.stringify(langRig.format)})`);
  }
  if (typeof langRig.version !== 'string' || !/^1\.\d+\.\d+$/.test(langRig.version)) {
    errors.push(`version must match 1.x.y (got ${JSON.stringify(langRig.version)})`);
  }
  if (!langRig.meta?.id || !langRig.meta?.name) {
    errors.push('meta.id and meta.name are required');
  }
  if (!langRig.canvas || !(langRig.canvas.width > 0) || !(langRig.canvas.height > 0)) {
    errors.push('canvas.width and canvas.height must be positive numbers');
  }
  const anchors = langRig.anchors;
  if (!anchors) {
    errors.push('anchors object is required');
  } else {
    for (const k of ['headPivot', 'neckPivot', 'eyeLCenter', 'eyeRCenter', 'mouthCenter']) {
      if (!isVec2(anchors[k])) errors.push(`anchors.${k} must be [x, y]`);
    }
    if (anchors.bust) {
      if (!isVec2(anchors.bust.left) || !isVec2(anchors.bust.right) || !isVec2(anchors.bust.radius)) {
        errors.push('anchors.bust requires left, right, radius vec2 arrays');
      }
      if (!(anchors.bust.amount >= 0 && anchors.bust.amount <= 2)) {
        errors.push('anchors.bust.amount must be in [0, 2]');
      }
    }
  }

  // Kinematics bounds checks
  const kin = langRig.kinematics;
  if (kin?.neck) {
    if (kin.neck.rollFollow !== undefined && (kin.neck.rollFollow < 0 || kin.neck.rollFollow > 0.6)) {
      errors.push('kinematics.neck.rollFollow must be in [0, 0.6]');
    }
    if (kin.neck.overTabRoll !== undefined && (kin.neck.overTabRoll < 0 || kin.neck.overTabRoll > 0.6)) {
      errors.push('kinematics.neck.overTabRoll must be in [0, 0.6]');
    }
  }
  if (kin?.hair) {
    if (
      kin.hair.backGravityRelax !== undefined &&
      (kin.hair.backGravityRelax < 0 || kin.hair.backGravityRelax > 1)
    ) {
      errors.push('kinematics.hair.backGravityRelax must be in [0, 1]');
    }
    if (
      kin.hair.sideGravityRelax !== undefined &&
      (kin.hair.sideGravityRelax < 0 || kin.hair.sideGravityRelax > 1)
    ) {
      errors.push('kinematics.hair.sideGravityRelax must be in [0, 1]');
    }
  }

  // Validate optional sourcePsd (standard editable PSD artwork source)
  const hasSourcePsd = typeof langRig.sourcePsd === 'string' && langRig.sourcePsd.length > 0;
  let psdLayerNames = null;
  if (hasSourcePsd && checkFiles) {
    const psdPath = path.resolve(baseDir, langRig.sourcePsd);
    if (!fs.existsSync(psdPath)) {
      errors.push(`sourcePsd file missing: ${langRig.sourcePsd}`);
    } else {
      try {
        const parsedPsd = readPsdLayers(fs.readFileSync(psdPath));
        psdLayerNames = new Set(
          parsedPsd.layers.filter((l) => !l.isGroupDivider && l.name).map((l) => l.name)
        );
      } catch (err) {
        errors.push(`sourcePsd parse error (${langRig.sourcePsd}): ${err.message}`);
      }
    }
  }

  // Validate parts
  if (!Array.isArray(langRig.parts) || langRig.parts.length === 0) {
    errors.push('parts must be a non-empty array');
  } else {
    const validGroups = new Set(['hair', 'head', 'face', 'accessory', 'body']);
    const idSet = new Set();
    for (let i = 0; i < langRig.parts.length; i++) {
      const p = langRig.parts[i];
      const prefix = `parts[${i}] (${p?.id || '?'})`;
      if (!p || typeof p.id !== 'string' || !p.id) {
        errors.push(`${prefix}: missing id`);
        continue;
      }
      if (idSet.has(p.id)) errors.push(`${prefix}: duplicate part id`);
      idSet.add(p.id);
      if (!validGroups.has(p.group)) errors.push(`${prefix}: invalid group "${p.group}"`);
      if (!hasSourcePsd && (typeof p.src !== 'string' || !p.src)) {
        errors.push(`${prefix}: missing src (or set top-level sourcePsd)`);
      }
      if (!isVec2(p.pivot)) errors.push(`${prefix}: invalid pivot`);
      if (!p.bounds || !(p.bounds.w > 0) || !(p.bounds.h > 0)) {
        errors.push(`${prefix}: bounds.w and bounds.h must be > 0`);
      }
      if (!Number.isInteger(p.meshCols) || p.meshCols < 1 || !Number.isInteger(p.meshRows) || p.meshRows < 1) {
        errors.push(`${prefix}: meshCols/meshRows must be positive integers`);
      }
      if (typeof p.opacity !== 'number' || p.opacity < 0 || p.opacity > 1) {
        errors.push(`${prefix}: opacity must be in [0, 1]`);
      }
      if (checkFiles) {
        if (hasSourcePsd) {
          const targetLayer = typeof p.layer === 'string' && p.layer.length > 0 ? p.layer : p.id;
          if (psdLayerNames && !psdLayerNames.has(targetLayer) && !psdLayerNames.has(p.id)) {
            errors.push(`${prefix}: PSD layer "${targetLayer}" not found in ${langRig.sourcePsd}`);
          }
        } else if (p.src) {
          const imgPath = path.resolve(baseDir, p.src);
          if (!fs.existsSync(imgPath)) {
            errors.push(`${prefix}: texture file missing (${p.src})`);
          }
        }
      }
    }
    // Cross-part reference checks
    for (const p of langRig.parts) {
      if (p.clipBy && !idSet.has(p.clipBy)) {
        errors.push(`part "${p.id}": clipBy target "${p.clipBy}" not found`);
      }
      if (p.grip?.part && !idSet.has(p.grip.part)) {
        errors.push(`part "${p.id}": grip.part "${p.grip.part}" not found`);
      }
    }
  }

  // Validate head9Axis (external ref or inline)
  let h9 = langRig.head9Axis || options.externalHead9Axis || null;
  if (typeof langRig.head9AxisRef === 'string' && langRig.head9AxisRef.length > 0 && baseDir) {
    const h9Path = path.resolve(baseDir, langRig.head9AxisRef);
    if (!fs.existsSync(h9Path)) {
      errors.push(`head9AxisRef file missing: ${langRig.head9AxisRef}`);
    } else if (!h9) {
      try {
        h9 = JSON.parse(fs.readFileSync(h9Path, 'utf8'));
      } catch (err) {
        errors.push(`head9AxisRef JSON parse error: ${err.message}`);
      }
    }
  }
  if (h9) {
    if (h9.version !== 1) errors.push('head9Axis.version must be 1');
    if (h9.parts && typeof h9.parts === 'object') {
      for (const [partId, gridSet] of Object.entries(h9.parts)) {
        validateGridSet(gridSet, `head9Axis.parts.${partId}`, errors);
      }
    }
    if (h9.groups && typeof h9.groups === 'object') {
      for (const [groupId, gridSet] of Object.entries(h9.groups)) {
        validateGridSet(gridSet, `head9Axis.groups.${groupId}`, errors);
      }
    }
  }

  return { ok: errors.length === 0, errors, warnings };
}

export function parseTypedCliValue(raw) {
  if (raw === 'true') return true;
  if (raw === 'false') return false;
  if (raw === 'null') return null;
  if (/^-?\d+(?:\.\d+)?$/.test(raw)) return Number(raw);
  if ((raw.startsWith('{') && raw.endsWith('}')) || (raw.startsWith('[') && raw.endsWith(']'))) {
    return JSON.parse(raw);
  }
  if ((raw.startsWith('"') && raw.endsWith('"')) || (raw.startsWith("'") && raw.endsWith("'"))) {
    return raw.slice(1, -1);
  }
  return raw;
}

export function getByDotPath(obj, dotPath) {
  const segs = dotPath.split('.').filter(Boolean);
  let cur = obj;
  for (const s of segs) {
    if (cur == null || typeof cur !== 'object') return undefined;
    if (Array.isArray(cur) && /^\d+$/.test(s)) {
      cur = cur[Number(s)];
    } else if (Array.isArray(cur)) {
      cur = cur.find((item) => item && item.id === s);
    } else {
      cur = cur[s];
    }
  }
  return cur;
}

export function setByDotPath(obj, dotPath, value) {
  const segs = dotPath.split('.').filter(Boolean);
  if (segs.length === 0) throw new Error('Empty patch path');
  let cur = obj;
  for (let i = 0; i < segs.length - 1; i++) {
    const s = segs[i];
    if (Array.isArray(cur)) {
      const target = /^\d+$/.test(s) ? cur[Number(s)] : cur.find((item) => item && item.id === s);
      if (!target || typeof target !== 'object') {
        throw new Error(`Path segment "${s}" not found in array at "${segs.slice(0, i + 1).join('.')}"`);
      }
      cur = target;
    } else {
      if (cur[s] == null || typeof cur[s] !== 'object') {
        cur[s] = {};
      }
      cur = cur[s];
    }
  }
  const last = segs[segs.length - 1];
  const prev = Array.isArray(cur) && /^\d+$/.test(last) ? cur[Number(last)] : cur[last];
  if (Array.isArray(cur) && /^\d+$/.test(last)) {
    cur[Number(last)] = value;
  } else {
    cur[last] = value;
  }
  return { prev, next: value };
}

export function diffObjects(a, b, prefix = '') {
  const changes = [];
  if (a === b) return changes;
  if (a == null || b == null || typeof a !== 'object' || typeof b !== 'object' || Array.isArray(a) !== Array.isArray(b)) {
    changes.push({ path: prefix || '$', before: a, after: b });
    return changes;
  }
  if (Array.isArray(a)) {
    if (JSON.stringify(a) !== JSON.stringify(b)) {
      changes.push({ path: prefix || '$', before: a, after: b });
    }
    return changes;
  }
  const keys = new Set([...Object.keys(a), ...Object.keys(b)]);
  for (const k of keys) {
    const nextPath = prefix ? `${prefix}.${k}` : k;
    changes.push(...diffObjects(a[k], b[k], nextPath));
  }
  return changes;
}
