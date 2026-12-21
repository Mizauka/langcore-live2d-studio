import fs from 'node:fs';
import path from 'node:path';
import { readPsdLayers } from './psd-codec.mjs';

export const VALID_BLEND_MODES = Object.freeze([
  'auto',
  'normal',
  'darken',
  'multiply',
  'color_burn',
  'linear_burn',
  'darker_color',
  'lighten',
  'screen',
  'color_dodge',
  'linear_dodge',
  'lighter_color',
  'glow',
  'overlay',
  'soft_light',
  'hard_light',
  'vivid_light',
  'linear_light',
  'pin_light',
  'hard_mix',
  'difference',
  'exclusion',
  'subtract',
  'divide',
  'hue',
  'saturation',
  'color',
  'luminosity',
]);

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

  // Validate optional embedded native .moc3 runtime bundle
  if (langRig.moc3Runtime && typeof langRig.moc3Runtime === 'object' && checkFiles) {
    const mr = langRig.moc3Runtime;
    if (typeof mr.moc3 === 'string' && mr.moc3.length > 0) {
      const mp = path.resolve(baseDir, mr.moc3);
      if (!fs.existsSync(mp)) errors.push(`moc3Runtime.moc3 missing: ${mr.moc3}`);
    }
    if (Array.isArray(mr.textures)) {
      for (const relTex of mr.textures) {
        const tp = path.resolve(baseDir, relTex);
        if (!fs.existsSync(tp)) errors.push(`moc3Runtime texture missing: ${relTex}`);
      }
    }
    if (Array.isArray(mr.motions)) {
      for (const m of mr.motions) {
        if (!m || typeof m.file !== 'string' || !m.file) continue;
        const mp = path.resolve(baseDir, m.file);
        if (!fs.existsSync(mp)) errors.push(`moc3Runtime motion missing: ${m.file}`);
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
      if (p.blendMode !== undefined && !VALID_BLEND_MODES.includes(p.blendMode)) {
        errors.push(`${prefix}: invalid blendMode "${p.blendMode}"`);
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
      if (p.customMesh !== undefined) {
        const cm = p.customMesh;
        if (
          !cm ||
          typeof cm !== 'object' ||
          !Array.isArray(cm.vertices) ||
          cm.vertices.length < 3 ||
          !Array.isArray(cm.indices) ||
          cm.indices.length < 3 ||
          cm.indices.length % 3 !== 0
        ) {
          errors.push(`part "${p.id}": customMesh requires vertices (>=3) and triangle indices (multiple of 3)`);
        }
      }
      if (p.skinning !== undefined) {
        const sk = p.skinning;
        const validModes = new Set(['rigid', 'auto-chain', 'explicit']);
        if (!sk || typeof sk !== 'object' || !validModes.has(sk.mode)) {
          errors.push(`part "${p.id}": skinning.mode must be "rigid", "auto-chain", or "explicit"`);
        }
      }
    }
  }

  // Validate optional Spine-compatible skeleton
  if (langRig.skeleton !== undefined) {
    const sk = langRig.skeleton;
    if (!sk || typeof sk !== 'object') {
      errors.push('skeleton must be an object');
    } else {
      const boneIds = new Set();
      if (Array.isArray(sk.bones)) {
        for (let i = 0; i < sk.bones.length; i++) {
          const b = sk.bones[i];
          if (!b || typeof b.id !== 'string' || !b.id) {
            errors.push(`skeleton.bones[${i}]: missing id`);
            continue;
          }
          if (boneIds.has(b.id)) errors.push(`skeleton.bones[${i}]: duplicate bone id "${b.id}"`);
          boneIds.add(b.id);
        }
        for (const b of sk.bones) {
          if (b?.parent && !boneIds.has(b.parent)) {
            errors.push(`skeleton.bones("${b.id}"): parent "${b.parent}" not found`);
          }
        }
      }
      if (Array.isArray(sk.ikConstraints)) {
        for (let i = 0; i < sk.ikConstraints.length; i++) {
          const ik = sk.ikConstraints[i];
          if (!ik || !Array.isArray(ik.bones) || ik.bones.length === 0 || ik.bones.length > 2) {
            errors.push(`skeleton.ikConstraints[${i}]: bones must contain 1 or 2 bone ids`);
          } else {
            for (const bid of ik.bones) {
              if (!boneIds.has(bid)) errors.push(`skeleton.ikConstraints[${i}]: unknown bone "${bid}"`);
            }
          }
          if (!ik?.target || !boneIds.has(ik.target)) {
            errors.push(`skeleton.ikConstraints[${i}]: unknown target bone "${ik?.target}"`);
          }
        }
      }
      if (Array.isArray(sk.transformConstraints)) {
        for (let i = 0; i < sk.transformConstraints.length; i++) {
          const tc = sk.transformConstraints[i];
          if (!tc?.target || !boneIds.has(tc.target)) {
            errors.push(`skeleton.transformConstraints[${i}]: unknown target bone "${tc?.target}"`);
          }
        }
      }
      if (Array.isArray(sk.slots)) {
        for (let i = 0; i < sk.slots.length; i++) {
          const sl = sk.slots[i];
          if (!sl?.id) errors.push(`skeleton.slots[${i}]: missing id`);
          if (sl?.bone && !boneIds.has(sl.bone)) {
            errors.push(`skeleton.slots("${sl.id}"): unknown bone "${sl.bone}"`);
          }
        }
      }
      if (Array.isArray(langRig.parts)) {
        for (const p of langRig.parts) {
          if (p.bone && !boneIds.has(p.bone)) {
            errors.push(`part "${p.id}": unknown bone "${p.bone}"`);
          }
          if (p.skinning?.mode === 'auto-chain' && Array.isArray(p.skinning.bones)) {
            for (const bid of p.skinning.bones) {
              if (!boneIds.has(bid)) errors.push(`part "${p.id}": skinning.bones unknown bone "${bid}"`);
            }
          }
        }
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
