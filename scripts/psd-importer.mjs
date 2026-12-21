/**
 * Adobe Photoshop / CLIP STUDIO PAINT (.psd) -> LangRig v1 (.psd + .l2rig.json)
 * Direct Multi-Layer Character Importer.
 *
 * Reads all non-divider pixel layers from any standard 8-bit RGB/RGBA PSD using
 * our zero-dependency `psd-codec.mjs`, classifies each layer by EN/JA/ZH layer &
 * folder path heuristics + spatial geometry, computes empirical head/eye/mouth/
 * body anchors, preserves exact blend modes & opacity, copies the source PSD
 * losslessly into the target model folder, and outputs a schema-validated
 * `<id>.l2rig.json` + `<id>.migration-report.json`.
 */

import fs from 'node:fs';
import path from 'node:path';
import {
  DEFAULT_KINEMATICS,
  DEFAULT_PHYSICS_SPEC,
  VALID_BLEND_MODES,
  cloneJson,
  validateLangRig,
} from './l2rig-core.mjs';
import { readPsdLayers } from './psd-codec.mjs';

const STANDARD_PARAMS = [
  { id: 'ParamAngleX', label: 'Angle X', labelZh: '左右转 (X)', group: 'head', min: -30, max: 30, defaultValue: 0, step: 0.5, unit: '°' },
  { id: 'ParamAngleY', label: 'Angle Y', labelZh: '上下抬 (Y)', group: 'head', min: -30, max: 30, defaultValue: 0, step: 0.5, unit: '°' },
  { id: 'ParamAngleZ', label: 'Angle Z', labelZh: '倾斜 (Z)', group: 'head', min: -30, max: 30, defaultValue: 0, step: 0.5, unit: '°' },
  { id: 'ParamEyeLOpen', label: 'Left Eye Open', labelZh: '左眼开合', group: 'eyes', min: 0, max: 1.25, defaultValue: 1, step: 0.01 },
  { id: 'ParamEyeROpen', label: 'Right Eye Open', labelZh: '右眼开合', group: 'eyes', min: 0, max: 1.25, defaultValue: 1, step: 0.01 },
  { id: 'ParamEyeLSmile', label: 'Left Eye Smile', labelZh: '左眼微笑', group: 'eyes', min: 0, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamEyeRSmile', label: 'Right Eye Smile', labelZh: '右眼微笑', group: 'eyes', min: 0, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamEyeBallX', label: 'Gaze X', labelZh: '视线水平', group: 'eyes', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamEyeBallY', label: 'Gaze Y', labelZh: '视线垂直', group: 'eyes', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamBrowLY', label: 'Left Brow Y', labelZh: '左眉上下', group: 'brows', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamBrowRY', label: 'Right Brow Y', labelZh: '右眉上下', group: 'brows', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamMouthOpenY', label: 'Mouth Open', labelZh: '张嘴', group: 'mouth', min: 0, max: 1.25, defaultValue: 0, step: 0.01 },
  { id: 'ParamMouthForm', label: 'Mouth Form', labelZh: '嘴型笑撇', group: 'mouth', min: -1, max: 1, defaultValue: 0.2, step: 0.01 },
  { id: 'ParamCheek', label: 'Blush', labelZh: '脸红', group: 'face', min: 0, max: 1, defaultValue: 0.15, step: 0.01 },
  { id: 'ParamBodyAngleX', label: 'Body X', labelZh: '身体左右', group: 'body', min: -10, max: 10, defaultValue: 0, step: 0.2, unit: '°' },
  { id: 'ParamBodyAngleY', label: 'Body Y', labelZh: '身体上下', group: 'body', min: -10, max: 10, defaultValue: 0, step: 0.2, unit: '°' },
  { id: 'ParamBodyAngleZ', label: 'Body Z', labelZh: '身体倾斜', group: 'body', min: -10, max: 10, defaultValue: 0, step: 0.2, unit: '°' },
  { id: 'ParamBreath', label: 'Breath', labelZh: '呼吸', group: 'body', min: 0, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamHairFront', label: 'Hair Front', labelZh: '前发物理', group: 'physics', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamHairSide', label: 'Hair Side', labelZh: '侧发物理', group: 'physics', min: -1, max: 1, defaultValue: 0, step: 0.01 },
  { id: 'ParamHairBack', label: 'Hair Back', labelZh: '后发物理', group: 'physics', min: -1, max: 1, defaultValue: 0, step: 0.01 },
];

const DEFAULT_EXPRESSIONS = [
  {
    id: 'default',
    name: 'Neutral',
    nameZh: '默认',
    accent: '#2E66E5',
    description: 'Standard neutral idle expression',
    params: { ParamEyeLOpen: 1, ParamEyeROpen: 1, ParamMouthOpenY: 0, ParamMouthForm: 0.2, ParamCheek: 0.15 },
  },
  {
    id: 'happy',
    name: 'Happy',
    nameZh: '开心',
    accent: '#3BA0F2',
    description: 'Cheerful smile',
    params: {
      ParamEyeLOpen: 0.92,
      ParamEyeROpen: 0.92,
      ParamEyeLSmile: 0.72,
      ParamEyeRSmile: 0.72,
      ParamBrowLY: 0.35,
      ParamBrowRY: 0.35,
      ParamMouthOpenY: 0.4,
      ParamMouthForm: 0.9,
      ParamCheek: 0.65,
    },
  },
  {
    id: 'surprised',
    name: 'Surprised',
    nameZh: '惊讶',
    accent: '#F59E0B',
    description: 'Wide eyes and open mouth',
    params: { ParamEyeLOpen: 1.2, ParamEyeROpen: 1.2, ParamBrowLY: 0.8, ParamBrowRY: 0.8, ParamMouthOpenY: 0.78, ParamMouthForm: -0.2 },
  },
  {
    id: 'shy',
    name: 'Shy',
    nameZh: '害羞',
    accent: '#EC4899',
    description: 'Blushing shy look',
    params: { ParamEyeLOpen: 0.82, ParamEyeROpen: 0.82, ParamBrowLY: -0.25, ParamBrowRY: -0.25, ParamMouthOpenY: 0.06, ParamCheek: 1.0 },
  },
];

function sanitizeId(raw, fallback = 'psd_model') {
  const cleaned = String(raw || '')
    .toLowerCase()
    .replace(/[^a-z0-9_]+/g, '_')
    .replace(/^_+|_+$/g, '');
  return cleaned || fallback;
}

function round2(n) {
  return Math.round(n * 100) / 100;
}

function clamp(v, lo, hi) {
  return Math.max(lo, Math.min(hi, v));
}

function detectSide(text, cx, centerX) {
  if (/(?:^|[_\s\-\/])(?:l|left)(?:$|[_\s\-\/\d])|左/i.test(text)) return 'L';
  if (/(?:^|[_\s\-\/])(?:r|right)(?:$|[_\s\-\/\d])|右/i.test(text)) return 'R';
  return cx >= centerX ? 'L' : 'R';
}

function chooseMeshGrid(role, w, h) {
  if (/back_hair|hair_back|twintail|tail|skirt|apron/.test(role)) return [12, 16];
  if (/hair_side|hair_bangs|ahoge/.test(role)) return [8, 12];
  if (/face_base|jacket_torso|body_inner/.test(role)) return [10, 12];
  if (/eye_|brow_|mouth_/.test(role)) return [8, 8];
  if (w * h > 80000) return [10, 10];
  return [6, 6];
}

function inferRole(layer, canvasW, canvasH, faceRef) {
  const folderStr = (layer.folderPath || []).join('/');
  const txt = `${folderStr}/${layer.name}`.toLowerCase();
  const cx = layer.left + layer.width * 0.5;
  const cy = layer.top + layer.height * 0.5;
  const headCenterX = faceRef ? faceRef.cx : canvasW * 0.5;
  const side = detectSide(txt, cx, headCenterX);

  if (/blush|cheek|腮红|脸红|頬|ほほ/i.test(txt)) {
    return { stem: `blush_${side}`, group: 'face', reason: 'blush_name' };
  }
  if (/brow|eyebrow|眉/i.test(txt)) {
    return { stem: `brow_${side}`, group: 'face', reason: 'brow_name' };
  }
  if (/eye|目|眼|瞳|iris|sclera|lash|まつ毛|睫毛|白目|眼白/i.test(txt)) {
    if (/highlight|高光|ハイライト|star|星/i.test(txt)) {
      return { stem: `eye_${side}_highlight_main`, group: 'face', reason: 'eye_highlight_name' };
    }
    if (/sclera|white|白目|眼白/i.test(txt)) {
      return { stem: `eye_${side}_sclera`, group: 'face', reason: 'eye_sclera_name' };
    }
    if (/iris|pupil|瞳|虹膜|眼珠/i.test(txt)) {
      return { stem: `eye_${side}_iris`, group: 'face', reason: 'eye_iris_name' };
    }
    if (/closed|smile|闭眼|笑眼|閉じ/i.test(txt)) {
      return { stem: `eye_${side}_closed`, group: 'face', reason: 'eye_closed_name' };
    }
    if (/lower|下睫|下まつ/i.test(txt)) {
      return { stem: `eye_${side}_lashes_lower`, group: 'face', reason: 'eye_lower_lash_name' };
    }
    if (/crease|double|双眼皮|二重/i.test(txt)) {
      return { stem: `eye_${side}_crease`, group: 'face', reason: 'eye_crease_name' };
    }
    return { stem: `eye_${side}_lashes_upper`, group: 'face', reason: 'eye_upper_lash_name' };
  }
  if (/mouth|lip|tongue|口|嘴|唇|舌/i.test(txt)) {
    if (/tongue|舌/i.test(txt)) return { stem: 'mouth_tongue', group: 'face', reason: 'mouth_tongue_name' };
    if (/cavity|inside|inner|口腔|口内|嘴内/i.test(txt)) return { stem: 'mouth_cavity', group: 'face', reason: 'mouth_cavity_name' };
    if (/open|张嘴|開/i.test(txt)) return { stem: 'mouth_cavity', group: 'face', reason: 'mouth_open_name' };
    return { stem: 'mouth_closed', group: 'face', reason: 'mouth_lip_name' };
  }
  if (/nose|鼻/i.test(txt)) {
    return { stem: 'nose', group: 'face', reason: 'nose_name' };
  }
  if (/face|head_base|脸|臉|顔|肌.*顔/i.test(txt) && !/hair|髪|发|shadow|影/i.test(txt)) {
    return { stem: 'face_base', group: 'head', reason: 'face_name' };
  }
  if (/ahoge|呆毛|アホ毛/i.test(txt)) {
    return { stem: 'ahoge', group: 'hair', reason: 'ahoge_name' };
  }
  if (/twintail|ponytail|sideup|双马尾|马尾|ツインテ/i.test(txt)) {
    return { stem: `twintail_${side}`, group: 'hair', reason: 'twintail_name' };
  }
  if (/back_?hair|hair_?back|后发|後髪|後ろ髪/i.test(txt)) {
    return { stem: 'back_hair', group: 'hair', reason: 'back_hair_name' };
  }
  if (/side_?hair|hair_?side|侧发|鬓角|横髪|サイド/i.test(txt)) {
    return { stem: `hair_side_${side}`, group: 'hair', reason: 'side_hair_name' };
  }
  if (/bangs|front_?hair|hair_?front|刘海|前发|前髪|hair|髪|发/i.test(txt)) {
    return { stem: 'hair_bangs', group: 'hair', reason: 'front_hair_name' };
  }
  if (/cat_?ear|kemonomimi|兽耳|猫耳|狐耳|ケモ耳/i.test(txt)) {
    return { stem: `cat_ear_${side}`, group: 'head', reason: 'cat_ear_name' };
  }
  if (/(?:^|[_\s\-\/])ear|耳/i.test(txt)) {
    const isTop = faceRef ? cy < faceRef.top + faceRef.height * 0.25 : cy < canvasH * 0.25;
    return { stem: isTop ? `cat_ear_${side}` : `ear_${side}`, group: 'head', reason: 'ear_name' };
  }
  if (/tail|尾|しっぽ/i.test(txt)) {
    return { stem: 'tail', group: 'body', reason: 'tail_name' };
  }
  if (/neck_?shadow|脖.*影|首.*影/i.test(txt)) {
    return { stem: 'neck_shadow', group: 'body', reason: 'neck_shadow_name' };
  }
  if (/neck|脖|首/i.test(txt)) {
    return { stem: 'body_inner', group: 'body', reason: 'neck_name' };
  }
  if (/headdress|maid|ribbon|bow|hairpin|头饰|发饰|蝴蝶结|リボン|カチューシャ/i.test(txt)) {
    const isHead = faceRef ? cy < faceRef.bottom + faceRef.height * 0.15 : cy < canvasH * 0.4;
    return { stem: isHead ? 'maid_headdress' : 'ribbon_chest', group: 'accessory', reason: 'accessory_name' };
  }
  if (/arm|hand|sleeve|手|腕|臂|袖/i.test(txt)) {
    return { stem: `arm_${side}`, group: 'body', reason: 'arm_name' };
  }
  if (/skirt|裙|スカート/i.test(txt)) {
    return { stem: 'skirt_pleated', group: 'body', reason: 'skirt_name' };
  }
  if (/apron|围裙|エプロン/i.test(txt)) {
    return { stem: 'apron_main', group: 'body', reason: 'apron_name' };
  }
  if (/leg|foot|shoe|sock|thigh|腿|脚|靴|袜/i.test(txt)) {
    return { stem: `leg_${side}`, group: 'body', reason: 'leg_name' };
  }
  if (/body|torso|cloth|jacket|shirt|dress|chest|bust|身|衣|胸|服/i.test(txt)) {
    return { stem: 'jacket_torso', group: 'body', reason: 'body_name' };
  }

  // Spatial fallback: upper 42% of canvas -> head/hair accessory, lower -> body
  if (cy < canvasH * 0.42) {
    return { stem: 'face_extra', group: 'head', reason: 'upper_spatial_fallback' };
  }
  return { stem: 'body_extra', group: 'body', reason: 'lower_spatial_fallback' };
}

/**
 * Pure data-level builder (unit-testable without disk I/O).
 */
export function buildLangRigFromPsdBuffer(psdBuffer, options = {}) {
  const parsed = readPsdLayers(psdBuffer);
  const canvasW = parsed.width;
  const canvasH = parsed.height;

  const pixelLayers = parsed.layers.filter(
    (l) => !l.isGroupDivider && l.width > 0 && l.height > 0
  );
  if (pixelLayers.length === 0) {
    throw new Error('PSD contains no non-empty pixel layers.');
  }

  // Deduplicate exact layer names (native psd_reader matches layer name!)
  const seenLayerNames = new Map();
  const normalizedLayers = pixelLayers.map((l, idx) => {
    const rawName = (l.name || `layer_${idx}`).trim() || `layer_${idx}`;
    const count = seenLayerNames.get(rawName) || 0;
    seenLayerNames.set(rawName, count + 1);
    return { ...l, psdIndex: idx, uniqueLayerName: rawName, duplicateIndex: count };
  });

  // First pass: locate face reference bounds for spatial side/anchor inference
  let faceRef = null;
  for (const l of normalizedLayers) {
    const txt = `${(l.folderPath || []).join('/')}/${l.name}`;
    if (/face|顔|脸|臉/i.test(txt) && !/hair|髪|发|shadow|影|blush|eye|mouth/i.test(txt)) {
      const area = l.width * l.height;
      if (!faceRef || area > faceRef.area) {
        faceRef = {
          left: l.left,
          top: l.top,
          width: l.width,
          height: l.height,
          bottom: l.top + l.height,
          cx: l.left + l.width * 0.5,
          cy: l.top + l.height * 0.5,
          area,
        };
      }
    }
  }

  // Compute global visible artwork bounds for sensible fallback anchors
  let minX = canvasW;
  let minY = canvasH;
  let maxX = 0;
  let maxY = 0;
  for (const l of normalizedLayers) {
    if (!l.visible) continue;
    if (l.left < minX) minX = l.left;
    if (l.top < minY) minY = l.top;
    if (l.left + l.width > maxX) maxX = l.left + l.width;
    if (l.top + l.height > maxY) maxY = l.top + l.height;
  }
  if (maxX <= minX || maxY <= minY) {
    minX = 0;
    minY = 0;
    maxX = canvasW;
    maxY = canvasH;
  }

  const usedIds = new Set();
  const allocId = (stem) => {
    const base = sanitizeId(stem, 'part');
    if (!usedIds.has(base)) {
      usedIds.add(base);
      return base;
    }
    let n = 2;
    while (usedIds.has(`${base}_${n}`)) n++;
    const next = `${base}_${n}`;
    usedIds.add(next);
    return next;
  };

  const parts = [];
  const reportParts = [];
  const warnings = [];
  const anchorBuckets = {
    eyeL: null,
    eyeR: null,
    mouth: null,
    face: faceRef,
  };

  for (let i = 0; i < normalizedLayers.length; i++) {
    const l = normalizedLayers[i];
    const cls = inferRole(l, canvasW, canvasH, faceRef);
    const id = allocId(cls.stem);
    const role = cls.stem;
    const blendMode = VALID_BLEND_MODES.includes(l.blendMode) ? l.blendMode : 'normal';
    const [gridCols, gridRows] = chooseMeshGrid(role, l.width, l.height);

    const cx = l.left + l.width * 0.5;
    const cy = l.top + l.height * 0.5;
    if ((role === 'eye_L_sclera' || role === 'eye_L_iris') && !anchorBuckets.eyeL) {
      anchorBuckets.eyeL = [cx, cy];
    }
    if ((role === 'eye_R_sclera' || role === 'eye_R_iris') && !anchorBuckets.eyeR) {
      anchorBuckets.eyeR = [cx, cy];
    }
    if ((role === 'mouth_closed' || role === 'mouth_cavity') && !anchorBuckets.mouth) {
      anchorBuckets.mouth = [cx, cy];
    }
    if (role === 'face_base' && !anchorBuckets.face) {
      anchorBuckets.face = {
        left: l.left,
        top: l.top,
        width: l.width,
        height: l.height,
        bottom: l.top + l.height,
        cx,
        cy,
      };
    }

    // PSD clipping flag (clipping === 1) clips to the nearest previous non-clipped layer
    let clipBy = null;
    if (l.clipping === 1 && parts.length > 0) {
      for (let j = parts.length - 1; j >= 0; j--) {
        if (!parts[j].clipBy) {
          clipBy = parts[j].id;
          break;
        }
      }
    }

    const isHair = cls.group === 'hair';
    const pivot = isHair
      ? [round2(cx), round2(l.top + l.height * 0.12)]
      : [round2(cx), round2(cy)];

    if (l.duplicateIndex > 0) {
      warnings.push(
        `Layer "${l.uniqueLayerName}" appears multiple times in PSD; native PSD loader matches by layer name.`
      );
    }

    parts.push({
      id,
      name: l.uniqueLayerName,
      layer: l.uniqueLayerName,
      group: cls.group,
      role,
      zIndex: i * 10,
      bounds: { x: l.left, y: l.top, w: l.width, h: l.height },
      pivot,
      meshCols: gridCols,
      meshRows: gridRows,
      visible: Boolean(l.visible),
      opacity: round2(clamp(l.opacity ?? 1, 0, 1)),
      blendMode,
      ...(clipBy ? { clipBy } : {}),
      physicsScale: isHair || role === 'tail' || role === 'skirt_pleated' ? 1.0 : 0.4,
    });

    reportParts.push({
      psdLayer: l.uniqueLayerName,
      folderPath: l.folderPath || [],
      langRigId: id,
      role,
      group: cls.group,
      blendMode,
      clipBy,
      reason: cls.reason,
    });
  }

  const artW = maxX - minX;
  const artH = maxY - minY;
  const face = anchorBuckets.face || {
    left: minX + artW * 0.3,
    top: minY + artH * 0.08,
    width: artW * 0.4,
    height: artH * 0.22,
    bottom: minY + artH * 0.3,
    cx: minX + artW * 0.5,
    cy: minY + artH * 0.19,
  };

  const headCenter = [round2(face.cx), round2(face.cy)];
  const headPivot = [round2(face.cx), round2(face.bottom + face.height * 0.08)];
  const eyeLeft = anchorBuckets.eyeL
    ? [round2(anchorBuckets.eyeL[0]), round2(anchorBuckets.eyeL[1])]
    : [round2(face.cx + face.width * 0.19), round2(face.cy + face.height * 0.03)];
  const eyeRight = anchorBuckets.eyeR
    ? [round2(anchorBuckets.eyeR[0]), round2(anchorBuckets.eyeR[1])]
    : [round2(face.cx - face.width * 0.19), round2(face.cy + face.height * 0.03)];
  const mouthCenter = anchorBuckets.mouth
    ? [round2(anchorBuckets.mouth[0]), round2(anchorBuckets.mouth[1])]
    : [round2(face.cx), round2(face.bottom - face.height * 0.22)];
  const neckTop = [round2(face.cx), round2(face.bottom - face.height * 0.04)];
  const bodyCenter = [round2(face.cx), round2(clamp(face.bottom + artH * 0.24, 0, canvasH))];
  const shoulderY = round2(clamp(face.bottom + face.height * 0.16, 0, canvasH));
  const waistY = round2(clamp(face.bottom + artH * 0.38, 0, canvasH));
  const bustY = round2(clamp(face.bottom + artH * 0.19, 0, canvasH));

  const modelId = sanitizeId(options.id || options.name || 'psd_character', 'psd_character');
  const displayName = String(options.name || options.id || 'PSD Character').trim() || modelId;
  const psdFileName = options.psdFileName || `${modelId}.psd`;

  const kinematics = cloneJson(DEFAULT_KINEMATICS);
  // Conservative generic kinematics for raw PSD imports (avoids QiTide-specific skull/mouth warp)
  kinematics.head.skull3D = false;
  kinematics.head.chinLockStrength = 0;
  kinematics.head.noseProfileShadow = false;
  kinematics.head.faceTurnPlaneShade = false;
  kinematics.mouth.mode = 'classic';
  const physics = cloneJson(DEFAULT_PHYSICS_SPEC);

  const langRig = {
    format: 'langcore-rig',
    version: '1.0.0',
    sourcePsd: psdFileName,
    meta: {
      id: modelId,
      name: displayName,
      rigVersion: '1.0.0-psd-import',
      description: `Imported directly from multi-layer Photoshop PSD (${parts.length} layers).`,
    },
    canvas: {
      width: canvasW,
      height: canvasH,
    },
    anchors: {
      headPivot,
      neckPivot: neckTop,
      eyeLCenter: eyeLeft,
      eyeRCenter: eyeRight,
      mouthCenter,
      bodyCenter,
      shoulderY,
      waistY,
      bustCenter: [round2(face.cx), bustY],
      tailBase: [round2(face.cx), waistY],
    },
    render: {
      eyeGaze: {
        irisX: round2(clamp(face.width * 0.035, 3, 18)),
        irisY: round2(clamp(face.height * 0.025, 2, 14)),
      },
    },
    kinematics,
    physics,
    tracking: {
      smoothing: 0.35,
      mirror: true,
    },
    parameters: cloneJson(STANDARD_PARAMS),
    expressions: cloneJson(DEFAULT_EXPRESSIONS),
    parts,
  };

  const folderSet = new Set(
    normalizedLayers
      .map((l) => (l.folderPath || []).join('/'))
      .filter(Boolean)
  );

  const migrationReport = {
    tool: 'psd-to-langrig',
    version: '1.0.0',
    source: {
      inputPath: options.inputPath || null,
      canvas: { width: canvasW, height: canvasH },
      totalPsdRecords: parsed.layers.length,
    },
    summary: {
      finalLangRigParts: parts.length,
      psdFolderGroups: folderSet.size,
      clippedLayers: parts.filter((p) => Boolean(p.clipBy)).length,
      expressionsImported: langRig.expressions.length,
      warningCount: warnings.length,
    },
    anchors: langRig.anchors,
    warnings,
    parts: reportParts,
  };

  return { langRig, migrationReport, modelId, psdFileName };
}

/**
 * End-to-end file importer: <input.psd> -> <outDir>/<id>.psd + <id>.l2rig.json + report
 */
export function importPsdModel(options) {
  const inputPath = path.resolve(options.inputPath);
  if (!fs.existsSync(inputPath)) {
    throw new Error(`Input PSD file not found: ${inputPath}`);
  }
  const outDir = path.resolve(options.outDir);
  fs.mkdirSync(outDir, { recursive: true });

  const baseStem = path.basename(inputPath, path.extname(inputPath));
  const modelId = sanitizeId(options.id || baseStem, 'psd_character');
  const displayName = String(options.name || baseStem || modelId).trim();
  const psdFileName = `${modelId}.psd`;

  const psdBuffer = fs.readFileSync(inputPath);
  const { langRig, migrationReport } = buildLangRigFromPsdBuffer(psdBuffer, {
    id: modelId,
    name: displayName,
    psdFileName,
    inputPath,
  });

  const psdPath = path.join(outDir, psdFileName);
  const rigPath = path.join(outDir, `${modelId}.l2rig.json`);
  const reportPath = path.join(outDir, `${modelId}.migration-report.json`);

  if (path.resolve(inputPath) !== path.resolve(psdPath)) {
    fs.copyFileSync(inputPath, psdPath);
  }
  fs.writeFileSync(rigPath, JSON.stringify(langRig, null, 2) + '\n', 'utf8');
  fs.writeFileSync(reportPath, JSON.stringify(migrationReport, null, 2) + '\n', 'utf8');

  const validation = validateLangRig(langRig, { baseDir: outDir, checkFiles: true });
  if (!validation.ok) {
    throw new Error(`Generated LangRig from PSD failed validation:\n${validation.errors.join('\n')}`);
  }

  return {
    ok: true,
    format: 'psd',
    modelId,
    rigPath,
    psdPath,
    reportPath,
    psdBytes: psdBuffer.length,
    canvas: langRig.canvas,
    summary: migrationReport.summary,
    warnings: migrationReport.warnings,
  };
}
