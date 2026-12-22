#!/usr/bin/env node
/**
 * Zero-dependency stdio MCP (Model Context Protocol) server for
 * QiTide LangRig Native Studio (Flutter + Valance UI + C++20 Direct3D 11).
 *
 * Environment:
 *   LANGRIG_STUDIO_URL  Flutter Studio loopback control URL (default: http://127.0.0.1:17355)
 *   AGENT_DRIVER_URL    Optional legacy alias for LANGRIG_STUDIO_URL
 */

import fs from 'node:fs';
import path from 'node:path';
import readline from 'node:readline';
import { fileURLToPath } from 'node:url';
import {
  getByDotPath,
  loadLangRigFile,
  setByDotPath,
  validateLangRig,
} from './l2rig-core.mjs';
import { importMoc3Model } from './moc3-importer.mjs';
import { exportInochiModel, importInochiModel } from './inochi-codec.mjs';
import { discoverExternalExporters, runExternalExporter } from './external-exporters.mjs';
import { importPsdModel } from './psd-importer.mjs';
import { importSpineModel } from './spine-importer.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, '..');

const EXPLICIT_URL = (process.env.AGENT_DRIVER_URL || process.env.LANGRIG_STUDIO_URL || '').replace(/\/+$/, '');
const DEFAULT_STUDIO_URL = 'http://127.0.0.1:17355';

const SERVER_INFO = {
  name: 'langcore-live2d-agent-driver',
  version: '2.0.0',
};
const PROTOCOL_VERSION = '2024-11-05';

export const TOOLS = [
  // --- Legacy Agent Driver compatible tools (100% backward-compatible) ---
  {
    name: 'avatar_get_capabilities',
    description:
      'Discover connected Live2D / LangRig Studio clients, active model, expressions, parts/props, VTS status, and rendering capabilities.',
    inputSchema: {
      type: 'object',
      properties: {},
      additionalProperties: false,
    },
  },
  {
    name: 'avatar_perform',
    description:
      'Drive the Live2D character with an atomic performance clip: speech (text visemes, audioUrl, or audioBase64), parameter keyframes, expression, props, and optional recording. Supports FIFO queue or barge-in interrupt.',
    inputSchema: {
      type: 'object',
      properties: {
        requestId: { type: 'string' },
        target: { type: 'string', enum: ['primary', 'studio', 'pet', 'all'] },
        mode: { type: 'string', enum: ['queue', 'interrupt'] },
        characterId: { type: 'string' },
        expression: { type: 'string' },
        props: {
          type: 'object',
          additionalProperties: { type: 'boolean' },
        },
        speech: {
          type: 'object',
          properties: {
            text: { type: 'string' },
            audioUrl: { type: 'string' },
            audioBase64: { type: 'string' },
            audioMime: { type: 'string' },
            rate: { type: 'number' },
            durationSec: { type: 'number' },
          },
        },
        keyframes: {
          type: 'array',
          items: {
            type: 'object',
            properties: {
              t: { type: 'number' },
              ease: { type: 'string', enum: ['linear', 'easeIn', 'easeOut', 'easeInOut'] },
              params: {
                type: 'object',
                additionalProperties: { type: 'number' },
              },
            },
            required: ['t', 'params'],
          },
        },
        durationSec: { type: 'number' },
        record: {
          type: 'object',
          properties: {
            outputPath: { type: 'string' },
            fps: { type: 'number' },
            videoBitsPerSecond: { type: 'number' },
            mimeType: { type: 'string' },
          },
          required: ['outputPath'],
        },
      },
    },
  },
  {
    name: 'avatar_set_state',
    description:
      'Set semantic state (idle, listening, thinking, speaking, working, error), switch expression or character, toggle props, or patch Live2D parameters.',
    inputSchema: {
      type: 'object',
      properties: {
        state: {
          type: 'string',
          enum: ['idle', 'listening', 'thinking', 'speaking', 'working', 'error'],
        },
        characterId: { type: 'string' },
        expression: { type: 'string' },
        props: {
          type: 'object',
          additionalProperties: { type: 'boolean' },
        },
        params: {
          type: 'object',
          additionalProperties: { type: 'number' },
        },
        target: { type: 'string', enum: ['primary', 'studio', 'pet', 'all'] },
      },
    },
  },
  {
    name: 'avatar_toggle_props',
    description:
      'Toggle declarative character props or part visibility (use avatar_get_capabilities first to inspect available IDs).',
    inputSchema: {
      type: 'object',
      properties: {
        props: {
          type: 'object',
          additionalProperties: { type: 'boolean' },
        },
        target: { type: 'string', enum: ['primary', 'studio', 'pet', 'all'] },
      },
      required: ['props'],
    },
  },
  {
    name: 'avatar_interrupt',
    description:
      'Immediately interrupt the active speech/performance clip and flush queued clips (barge-in), smoothly blending back to idle.',
    inputSchema: {
      type: 'object',
      properties: {
        resetState: { type: 'boolean' },
        target: { type: 'string', enum: ['primary', 'studio', 'pet', 'all'] },
      },
    },
  },

  // --- Native LangRig v1 & Flutter Studio MCP tools ---
  {
    name: 'rig_get_manifest',
    description:
      'Inspect the active LangRig v1 (.l2rig.json) manifest from the live Studio or from a file path. Supports optional dot-path section or partId filtering.',
    inputSchema: {
      type: 'object',
      properties: {
        filePath: { type: 'string' },
        section: { type: 'string' },
        partId: { type: 'string' },
      },
    },
  },
  {
    name: 'rig_patch',
    description:
      'Patch a dot-path field in LangRig v1 (e.g., kinematics.hair.backGravityRelax, kinematics.neck.rollFollow, render.bangsShadow.alpha) live on the running Flutter D3D11 Studio or directly on a .l2rig.json file.',
    inputSchema: {
      type: 'object',
      properties: {
        path: { type: 'string' },
        value: {},
        save: { type: 'boolean' },
        filePath: { type: 'string' },
      },
      required: ['path', 'value'],
    },
  },
  {
    name: 'rig_reload',
    description: 'Hot-reload the active .l2rig.json model from disk in the running Studio.',
    inputSchema: {
      type: 'object',
      properties: {},
      additionalProperties: false,
    },
  },
  {
    name: 'rig_set_params',
    description:
      'Set any of the 68 LangRig Live2D parameters (ParamAngleX/Y/Z, ParamEarL/R, ParamTailSide/Pos/Height/Sway, ParamMouthOpenY/TongueOut, etc.) and optionally switch expression.',
    inputSchema: {
      type: 'object',
      properties: {
        params: {
          type: 'object',
          additionalProperties: { type: 'number' },
        },
        expression: { type: 'string' },
        resetOthers: { type: 'boolean' },
      },
    },
  },
  {
    name: 'rig_trigger_action',
    description:
      'Trigger an instant Studio action: ear_twitch (L/R/both), tail_wag, reset_physics, vts_connect, vts_disconnect, or vts_calibrate.',
    inputSchema: {
      type: 'object',
      properties: {
        action: {
          type: 'string',
          enum: [
            'ear_twitch',
            'tail_wag',
            'reset_physics',
            'vts_connect',
            'vts_disconnect',
            'vts_calibrate',
          ],
        },
        side: { type: 'string', enum: ['L', 'R', 'both'] },
        strength: { type: 'number' },
        ip: { type: 'string' },
        port: { type: 'number' },
      },
      required: ['action'],
    },
  },
  {
    name: 'rig_set_parts',
    description:
      'Update visibility, opacity, and Photoshop layer blendMode (normal, darken, multiply, color_burn, linear_burn, darker_color, lighten, screen, color_dodge, linear_dodge, lighter_color, glow, overlay, soft_light, hard_light, vivid_light, linear_light, pin_light, hard_mix, difference, exclusion, subtract, divide, hue, saturation, color, luminosity) for one or more LangRig parts.',
    inputSchema: {
      type: 'object',
      properties: {
        parts: {
          type: 'object',
          additionalProperties: {
            type: 'object',
            properties: {
              visible: { type: 'boolean' },
              opacity: { type: 'number' },
              blendMode: { type: 'string' },
            },
          },
        },
      },
      required: ['parts'],
    },
  },
  {
    name: 'rig_set_physics',
    description:
      'Configure live 480Hz secondary physics (hairStiffness, hairDamping, earBounce, clothIntensity, bustIntensity, bustSoftness, breathEnabled, autoBlink, reset).',
    inputSchema: {
      type: 'object',
      properties: {
        enabled: { type: 'boolean' },
        hairStiffness: { type: 'number' },
        hairDamping: { type: 'number' },
        eyeJellyIntensity: { type: 'number' },
        clothIntensity: { type: 'number' },
        earBounce: { type: 'number' },
        bustIntensity: { type: 'number' },
        bustSoftness: { type: 'number' },
        breathEnabled: { type: 'boolean' },
        autoBlink: { type: 'boolean' },
        blinkInterval: { type: 'number' },
        ledPulse: { type: 'boolean' },
        reset: { type: 'boolean' },
      },
    },
  },
  {
    name: 'rig_set_view',
    description:
      'Control Flutter Valance Studio camera, target FPS cap (0 = unlimited, or 30/60/90/120/144/240), backdrop (valance/studio/dark/chroma/transparent), wireframe, 9-axis head grid, and light/dark theme or Valance palette.',
    inputSchema: {
      type: 'object',
      properties: {
        zoom: { type: 'number' },
        panX: { type: 'number' },
        panY: { type: 'number' },
        targetFps: { type: 'number' },
        backdrop: {
          type: 'string',
          enum: ['valance', 'studio', 'dark', 'chroma', 'transparent'],
        },
        showMeshWireframe: { type: 'boolean' },
        showSkeletonOverlay: { type: 'boolean' },
        head9AxisEnabled: { type: 'boolean' },
        gazeFollowCursor: { type: 'boolean' },
        renderPaused: { type: 'boolean' },
        theme: { type: 'string', enum: ['light', 'dark', 'system'] },
        palette: { type: 'string' },
      },
    },
  },
  {
    name: 'rig_set_obs',
    description:
      'Configure OBS Studio broadcast integration: toggle zero-copy Spout2 GPU sender, open/close frameless D3D11 OBS clean-feed window, set OBS resolution/backdrop (transparent/chromaGreen/chromaBlue/dark), always-on-top, click-through, pure OBS stage mode (F11), or query OBS status & browser source URL.',
    inputSchema: {
      type: 'object',
      properties: {
        spoutEnabled: { type: 'boolean' },
        spoutSenderName: { type: 'string' },
        cleanWindowOpen: { type: 'boolean' },
        width: { type: 'number' },
        height: { type: 'number' },
        backdrop: {
          type: 'string',
          enum: ['transparent', 'chromaGreen', 'chromaBlue', 'dark'],
        },
        alwaysOnTop: { type: 'boolean' },
        clickThrough: { type: 'boolean' },
        followStudioView: { type: 'boolean' },
        zoom: { type: 'number' },
        panX: { type: 'number' },
        panY: { type: 'number' },
        pureObsMode: { type: 'boolean' },
      },
    },
  },
  {
    name: 'studio_postfx',
    description:
      'Inspect or configure lightweight D3D11 Post-Processing presets (none, anime_bloom, cyber_neon, crt_retro, manga_ink, dreamy_pastel) and hot-reloadable custom HLSL pixel shaders (including bundled samples like 01_hologram_scan, 02_pixel_retro, 03_golden_aura_rim, 04_manga_sketch, 05_cyber_glitch). Call with empty args or action="status" to list available samples and current state.',
    inputSchema: {
      type: 'object',
      properties: {
        action: { type: 'string', enum: ['status', 'patch'] },
        enabled: { type: 'boolean' },
        applyToObs: { type: 'boolean' },
        preset: {
          type: 'string',
          enum: ['none', 'anime_bloom', 'cyber_neon', 'crt_retro', 'manga_ink', 'dreamy_pastel'],
        },
        sample: { type: 'string' },
        customShaderPath: { type: 'string' },
        reloadShader: { type: 'boolean' },
        intensity: { type: 'number' },
        bloomIntensity: { type: 'number' },
        bloomThreshold: { type: 'number' },
        bloomRadius: { type: 'number' },
        outlineWidth: { type: 'number' },
        outlineGlow: { type: 'number' },
        outlineHex: { type: 'string' },
        chromaticAberration: { type: 'number' },
        scanlineIntensity: { type: 'number' },
        vignette: { type: 'number' },
        saturation: { type: 'number' },
        contrast: { type: 'number' },
        temperature: { type: 'number' },
        grain: { type: 'number' },
        halftone: { type: 'number' },
        customParams: {
          type: 'array',
          items: { type: 'number' },
        },
      },
    },
  },
  {
    name: 'rig_render_pose',
    description:
      'Render a lossless Direct3D 11 PNG snapshot of any pose/expression using the running Flutter Studio GPU.',
    inputSchema: {
      type: 'object',
      properties: {
        params: {
          type: 'object',
          additionalProperties: { type: 'number' },
        },
        expression: { type: 'string' },
        width: { type: 'number' },
        height: { type: 'number' },
        zoom: { type: 'number' },
        panX: { type: 'number' },
        panY: { type: 'number' },
        bgHex: { type: 'string' },
        transparent: { type: 'boolean' },
        showSkeletonOverlay: { type: 'boolean' },
        showMeshWireframe: { type: 'boolean' },
        outPath: { type: 'string' },
      },
    },
  },
  {
    name: 'rig_screenshot',
    description:
      'Capture a full PNG screenshot of the live Flutter Valance UI Studio window (including the embedded Direct3D 11 Live2D stage).',
    inputSchema: {
      type: 'object',
      properties: {
        outPath: { type: 'string' },
        pixelRatio: { type: 'number' },
      },
    },
  },
  {
    name: 'rig_validate',
    description: 'Validate a LangRig v1 (.l2rig.json) manifest and its referenced PSD layers/head9axis.',
    inputSchema: {
      type: 'object',
      properties: {
        filePath: { type: 'string' },
        checkFiles: { type: 'boolean' },
      },
    },
  },
  {
    name: 'rig_import_moc3',
    description:
      'Convert a Live2D Cubism .model3.json / .moc3 model into an editable LangRig v1 model (.psd with Photoshop folder hierarchy & native user masks + .l2rig.json + .migration-report.json) using the built-in Zero-DLL C++20 .moc3 v1..v6 parser by default (or optional Live2DCubismCore.dll via backend="cubism-core"). Optionally loads the converted model immediately into the running Studio.',
    inputSchema: {
      type: 'object',
      properties: {
        inputPath: { type: 'string', description: 'Path to .model3.json or .moc3 file' },
        outDir: { type: 'string', description: 'Destination directory for generated .psd, .l2rig.json, and report' },
        id: { type: 'string', description: 'Optional model id (default derived from input filename)' },
        name: { type: 'string', description: 'Optional human display name' },
        height: { type: 'number', description: 'Output canvas height in pixels (default 1328)' },
        backend: { type: 'string', enum: ['auto', 'native', 'cubism-core'], description: 'Extractor backend (default "auto" -> Zero-DLL native C++20 parser)' },
        cubismCorePath: { type: 'string', description: 'Optional explicit path to official Live2DCubismCore.dll' },
        nativeCanvas: { type: 'boolean', description: 'Keep original Cubism canvas instead of tight crop/rescale' },
        includeHidden: { type: 'boolean', description: 'Also extract drawables that remain invisible across all probes' },
        loadInStudio: { type: 'boolean', description: 'If true, immediately load the converted .l2rig.json in the running Studio' },
      },
      required: ['inputPath', 'outDir'],
    },
  },
  {
    name: 'rig_import_spine',
    description:
      'Convert a Spine (3.8-4.3) JSON + .atlas skeleton into a fully editable LangRig v1 model (.psd + .l2rig.json) preserving bones, 2-bone IK constraints, transform constraints, slots/skins, weighted LBS meshes, and animation clips.',
    inputSchema: {
      type: 'object',
      properties: {
        inputPath: { type: 'string', description: 'Path to Spine .json skeleton file' },
        outDir: { type: 'string', description: 'Output directory for generated .psd, .l2rig.json, and report' },
        atlasPath: { type: 'string', description: 'Optional explicit path to .atlas file' },
        imagesDir: { type: 'string', description: 'Optional directory of loose PNGs if no atlas is present' },
        id: { type: 'string' },
        name: { type: 'string' },
        height: { type: 'number' },
        nativeCanvas: { type: 'boolean' },
        loadInStudio: { type: 'boolean' },
      },
      required: ['inputPath', 'outDir'],
    },
  },
  {
    name: 'rig_import_psd',
    description:
      'Convert a multi-layer Adobe Photoshop / CLIP STUDIO PAINT (.psd) character file directly into a validated LangRig v1 model (.psd + .l2rig.json + .migration-report.json) with auto-inferred part roles, anchors, blend modes, and clipping masks. Optionally loads the model immediately into the running Studio.',
    inputSchema: {
      type: 'object',
      properties: {
        inputPath: { type: 'string', description: 'Path to multi-layer .psd file' },
        outDir: { type: 'string', description: 'Destination directory for generated .psd, .l2rig.json, and report' },
        id: { type: 'string' },
        name: { type: 'string' },
        loadInStudio: { type: 'boolean' },
      },
      required: ['inputPath', 'outDir'],
    },
  },
  {
    name: 'rig_import_inochi',
    description:
      'Import an open-source Inochi2D puppet/project (.inx or .inp) into a standard PSD-backed LangRig v1 model (.l2rig.json + human-editable .psd) preserving layer hierarchy, masks, blend modes, and SimplePhysics.',
    inputSchema: {
      type: 'object',
      properties: {
        inputPath: { type: 'string', description: 'Path to .inx or .inp Inochi2D file' },
        outDir: { type: 'string', description: 'Destination directory for generated .psd, .l2rig.json, and migration report' },
        id: { type: 'string' },
        name: { type: 'string' },
        height: { type: 'number' },
        nativeCanvas: { type: 'boolean' },
        loadInStudio: { type: 'boolean' },
      },
      required: ['inputPath', 'outDir'],
    },
  },
  {
    name: 'rig_export_inochi',
    description:
      'Export a LangRig v1 model (either the active model in running Studio or an offline .l2rig.json file) to an open BSD-2-Clause Inochi2D .inx (Inochi Creator project) or .inp (Inochi Session puppet) binary container.',
    inputSchema: {
      type: 'object',
      properties: {
        inputPath: { type: 'string', description: 'Optional offline .l2rig.json path (omit to export the currently loaded model in live Studio)' },
        outPath: { type: 'string', description: 'Destination .inx/.inp file path or directory' },
        format: { type: 'string', enum: ['inx', 'inp'], description: 'Output container type: inx (Inochi Creator) or inp (Inochi Session)' },
        id: { type: 'string' },
        name: { type: 'string' },
        author: { type: 'string' },
        includePhysics: { type: 'boolean' },
        includeParams: { type: 'boolean' },
        includeExtMeta: { type: 'boolean' },
      },
      required: ['outPath'],
    },
  },
  {
    name: 'rig_list_exporters',
    description:
      'Discover locally installed external exporter plugins (declarative exporter.plugin.json manifests in sibling directories, LANGRIG_EXTERNAL_EXPORTERS, or user app-data exporters folder).',
    inputSchema: {
      type: 'object',
      properties: {
        fromStudio: {
          type: 'boolean',
          description: 'If true, query the running Studio loopback server instead of local Node discovery',
        },
      },
    },
  },
  {
    name: 'rig_export_external',
    description:
      'Invoke a locally installed external exporter plugin (discovered via exporter.plugin.json) on either an offline .l2rig.json file or the currently loaded model in running Studio.',
    inputSchema: {
      type: 'object',
      properties: {
        pluginId: { type: 'string', description: 'Plugin ID from rig_list_exporters' },
        inputPath: {
          type: 'string',
          description: 'Optional offline .l2rig.json path (omit to export the currently loaded model in live Studio)',
        },
        outPath: { type: 'string', description: 'Output directory or file path' },
        id: { type: 'string' },
        name: { type: 'string' },
        options: {
          type: 'object',
          description: 'Key-value map of plugin-specific option overrides declared in exporter.plugin.json',
        },
      },
      required: ['pluginId', 'outPath'],
    },
  },
  {
    name: 'rig_set_skeleton',
    description:
      'Inspect or live-control the active Spine-compatible skeleton in LangRig Studio: switch skins, toggle slot attachments, override bone x/y/rotation/scale, drive 2-bone IK targets/mix/bendDirection, toggle bone/IK debug overlay, or reset overrides. Call with empty args to inspect skeleton state.',
    inputSchema: {
      type: 'object',
      properties: {
        reset: { type: 'boolean' },
        skin: { type: 'string' },
        showSkeletonOverlay: { type: 'boolean' },
        slots: {
          type: 'object',
          additionalProperties: { type: ['string', 'null'] },
        },
        bones: {
          type: 'object',
          additionalProperties: {
            type: ['object', 'null'],
            properties: {
              x: { type: 'number' },
              y: { type: 'number' },
              rotation: { type: 'number' },
              scaleX: { type: 'number' },
              scaleY: { type: 'number' },
            },
          },
        },
        ik: {
          type: 'object',
          additionalProperties: {
            type: 'object',
            properties: {
              mix: { type: 'number' },
              bendDirection: { type: 'number' },
              targetX: { type: 'number' },
              targetY: { type: 'number' },
            },
          },
        },
      },
    },
  },
  {
    name: 'rig_control_motion',
    description:
      'Play, pause, resume, stop, seek, loop, or change speed of bundled Live2D .motion3.json animations imported with the active model in running LangRig Studio.',
    inputSchema: {
      type: 'object',
      properties: {
        action: { type: 'string', enum: ['play', 'pause', 'resume', 'stop', 'seek', 'speed', 'loop'] },
        id: { type: 'string', description: 'Motion ID to play (see capabilities.motions in status)' },
        loop: { type: 'boolean' },
        speed: { type: 'number' },
        time: { type: 'number' },
        immediate: { type: 'boolean' },
      },
    },
  },
  {
    name: 'rig_play_clip',
    description:
      'Control Spine-compatible skeleton timeline clips in the running LangRig Studio: play, pause, resume, stop, or seek a named clip with optional loop/speed/time.',
    inputSchema: {
      type: 'object',
      properties: {
        action: { type: 'string', enum: ['play', 'pause', 'resume', 'stop', 'seek', 'status'] },
        id: { type: 'string', description: 'Clip ID to play' },
        loop: { type: 'boolean' },
        speed: { type: 'number' },
        time: { type: 'number' },
        playing: { type: 'boolean' },
      },
    },
  },
];

function writeResponse(obj) {
  process.stdout.write(`${JSON.stringify(obj)}\n`);
}

function getCandidateBaseUrls() {
  if (EXPLICIT_URL) return [EXPLICIT_URL];
  return [DEFAULT_STUDIO_URL];
}

async function callBridge(method, pathname, body) {
  const candidates = getCandidateBaseUrls();
  let lastErr = null;
  for (const base of candidates) {
    try {
      const res = await fetch(`${base}${pathname}`, {
        method,
        headers: body !== undefined ? { 'Content-Type': 'application/json' } : undefined,
        body: body !== undefined ? JSON.stringify(body) : undefined,
      });
      const text = await res.text();
      let parsed;
      try {
        parsed = JSON.parse(text);
      } catch {
        parsed = { raw: text };
      }
      return { ok: res.ok, status: res.status, baseUrl: base, data: parsed };
    } catch (err) {
      lastErr = err;
    }
  }
  throw lastErr || new Error(`Bridge unreachable at ${candidates.join(', ')}`);
}

function resolveDefaultModelPath(explicitPath) {
  if (explicitPath) return path.resolve(REPO_ROOT, explicitPath);
  return path.join(REPO_ROOT, 'models', 'qitide', 'qitide.l2rig.json');
}

function filterManifest(rig, section, partId) {
  if (partId) {
    const part = (rig.parts || []).find((p) => p.id === partId) || null;
    return { ok: Boolean(part), part };
  }
  if (section) {
    if (section === 'parts') {
      return {
        ok: true,
        parts: (rig.parts || []).map((p) => ({
          id: p.id,
          group: p.group,
          zIndex: p.zIndex,
          visible: p.visible,
          opacity: p.opacity,
        })),
      };
    }
    return { ok: true, section, value: getByDotPath(rig, section) };
  }
  return {
    ok: true,
    format: rig.format,
    version: rig.version,
    meta: rig.meta ? { id: rig.meta.id, name: rig.meta.name, rigVersion: rig.meta.rigVersion } : {},
    canvas: rig.canvas,
    anchors: rig.anchors,
    render: rig.render,
    kinematics: rig.kinematics,
    tracking: rig.tracking,
    counts: {
      parts: (rig.parts || []).length,
      parameters: (rig.parameters || []).length,
      expressions: (rig.expressions || []).length,
    },
  };
}

export async function executeTool(name, args) {
  const safeArgs = args && typeof args === 'object' ? args : {};
  switch (name) {
    // --- Legacy Agent Driver tools ---
    case 'avatar_get_capabilities':
      return callBridge('GET', '/api/agent/status');
    case 'avatar_perform':
      return callBridge('POST', '/api/agent/perform', safeArgs);
    case 'avatar_set_state':
      return callBridge('POST', '/api/agent/state', safeArgs);
    case 'avatar_toggle_props':
      return callBridge('POST', '/api/agent/state', {
        props: safeArgs.props ?? {},
        target: safeArgs.target,
      });
    case 'avatar_interrupt':
      return callBridge('POST', '/api/agent/interrupt', safeArgs);

    // --- Native LangRig Studio tools ---
    case 'rig_get_manifest': {
      if (safeArgs.filePath) {
        const { langRig } = loadLangRigFile(resolveDefaultModelPath(safeArgs.filePath));
        return { ok: true, status: 200, data: filterManifest(langRig, safeArgs.section, safeArgs.partId) };
      }
      try {
        const live = await callBridge('GET', '/api/rig');
        if (live.ok && live.data?.rig) {
          return {
            ok: true,
            status: 200,
            data: { source: 'live-studio', ...filterManifest(live.data.rig, safeArgs.section, safeArgs.partId) },
          };
        }
      } catch {
        // Fallback to local default model on disk
      }
      const { langRig } = loadLangRigFile(resolveDefaultModelPath());
      return {
        ok: true,
        status: 200,
        data: { source: 'disk', ...filterManifest(langRig, safeArgs.section, safeArgs.partId) },
      };
    }

    case 'rig_patch': {
      if (safeArgs.filePath) {
        const { absPath, baseDir, langRig, externalHead9Axis } = loadLangRigFile(
          resolveDefaultModelPath(safeArgs.filePath)
        );
        const { prev, next } = setByDotPath(langRig, String(safeArgs.path), safeArgs.value);
        const check = validateLangRig(langRig, { baseDir, checkFiles: true, externalHead9Axis });
        if (!check.ok) {
          return { ok: false, status: 400, data: { ok: false, errors: check.errors } };
        }
        if (safeArgs.save !== false) {
          fs.writeFileSync(absPath, JSON.stringify(langRig, null, 2) + '\n', 'utf8');
        }
        return {
          ok: true,
          status: 200,
          data: { ok: true, source: 'disk', file: absPath, path: safeArgs.path, before: prev, after: next },
        };
      }
      return callBridge('POST', '/api/rig/patch', {
        path: safeArgs.path,
        value: safeArgs.value,
        save: Boolean(safeArgs.save),
      });
    }

    case 'rig_reload':
      return callBridge('POST', '/api/rig/reload', {});

    case 'rig_set_params': {
      let lastRes = { ok: true, status: 200, data: { ok: true } };
      if (typeof safeArgs.expression === 'string' && safeArgs.expression.length > 0) {
        lastRes = await callBridge('POST', '/api/rig/expression', { id: safeArgs.expression });
      }
      if (safeArgs.params && typeof safeArgs.params === 'object') {
        lastRes = await callBridge('POST', '/api/rig/params', {
          params: safeArgs.params,
          resetOthers: Boolean(safeArgs.resetOthers),
        });
      }
      return lastRes;
    }

    case 'rig_trigger_action': {
      switch (safeArgs.action) {
        case 'ear_twitch':
          return callBridge('POST', '/api/rig/ear-twitch', {
            side: safeArgs.side || 'both',
            strength: safeArgs.strength ?? 1.0,
          });
        case 'tail_wag':
          return callBridge('POST', '/api/rig/tail-wag', {
            strength: safeArgs.strength ?? 1.0,
          });
        case 'reset_physics':
          return callBridge('POST', '/api/rig/physics', { reset: true });
        case 'vts_connect':
          return callBridge('POST', '/api/studio/vts', {
            action: 'connect',
            ip: safeArgs.ip || '',
            port: safeArgs.port || 21412,
          });
        case 'vts_disconnect':
          return callBridge('POST', '/api/studio/vts', { action: 'disconnect' });
        case 'vts_calibrate':
          return callBridge('POST', '/api/studio/vts', { action: 'calibrate' });
        default:
          return { ok: false, status: 400, data: { ok: false, error: `Unknown action: ${safeArgs.action}` } };
      }
    }

    case 'rig_set_parts':
      return callBridge('POST', '/api/rig/parts', { parts: safeArgs.parts ?? {} });

    case 'rig_set_physics':
      return callBridge('POST', '/api/rig/physics', safeArgs);

    case 'rig_set_view':
      return callBridge('POST', '/api/studio/view', safeArgs);

    case 'rig_set_obs':
      if (Object.keys(safeArgs).length === 0) {
        return callBridge('GET', '/api/obs/status');
      }
      return callBridge('POST', '/api/studio/obs', safeArgs);

    case 'studio_postfx': {
      const { action, ...patch } = safeArgs;
      if (action === 'status' || Object.keys(patch).length === 0) {
        return callBridge('GET', '/api/studio/postfx');
      }
      return callBridge('POST', '/api/studio/postfx', patch);
    }

    case 'rig_render_pose':
      return callBridge('POST', '/api/studio/render', safeArgs);

    case 'rig_screenshot':
      return callBridge('POST', '/api/studio/screenshot', safeArgs);

    case 'rig_validate': {
      const target = resolveDefaultModelPath(safeArgs.filePath);
      const { absPath, baseDir, langRig, externalHead9Axis } = loadLangRigFile(target);
      const res = validateLangRig(langRig, {
        baseDir,
        checkFiles: safeArgs.checkFiles !== false,
        externalHead9Axis,
      });
      return {
        ok: res.ok,
        status: res.ok ? 200 : 400,
        data: {
          ok: res.ok,
          file: absPath,
          errors: res.errors,
          parts: (langRig.parts || []).length,
          expressions: (langRig.expressions || []).length,
        },
      };
    }

    case 'rig_import_moc3': {
      const result = importMoc3Model({
        inputPath: safeArgs.inputPath,
        outDir: safeArgs.outDir,
        id: safeArgs.id,
        name: safeArgs.name,
        height: safeArgs.height,
        backend: safeArgs.backend,
        cubismCorePath: safeArgs.cubismCorePath,
        nativeCanvas: Boolean(safeArgs.nativeCanvas),
        includeHidden: Boolean(safeArgs.includeHidden),
      });
      if (safeArgs.loadInStudio) {
        const loaded = await callBridge('POST', '/api/rig/load', { path: result.rigPath });
        return {
          ok: loaded.ok,
          status: loaded.status,
          data: { ...result, studioLoad: loaded.data },
        };
      }
      return { ok: true, status: 200, data: result };
    }

    case 'rig_import_spine': {
      const result = importSpineModel({
        inputPath: safeArgs.inputPath,
        outDir: safeArgs.outDir,
        atlasPath: safeArgs.atlasPath,
        imagesDir: safeArgs.imagesDir,
        id: safeArgs.id,
        name: safeArgs.name,
        height: safeArgs.height,
        nativeCanvas: Boolean(safeArgs.nativeCanvas),
      });
      if (safeArgs.loadInStudio) {
        const loaded = await callBridge('POST', '/api/rig/load', { path: result.rigPath });
        return {
          ok: loaded.ok,
          status: loaded.status,
          data: { ...result, studioLoad: loaded.data },
        };
      }
      return { ok: true, status: 200, data: result };
    }

    case 'rig_import_psd': {
      const result = importPsdModel({
        inputPath: safeArgs.inputPath,
        outDir: safeArgs.outDir,
        id: safeArgs.id,
        name: safeArgs.name,
      });
      if (safeArgs.loadInStudio) {
        const loaded = await callBridge('POST', '/api/rig/load', { path: result.rigPath });
        return {
          ok: loaded.ok,
          status: loaded.status,
          data: { ...result, studioLoad: loaded.data },
        };
      }
      return { ok: true, status: 200, data: result };
    }

    case 'rig_import_inochi': {
      const result = importInochiModel({
        inputPath: safeArgs.inputPath,
        outDir: safeArgs.outDir,
        id: safeArgs.id,
        name: safeArgs.name,
        height: safeArgs.height,
        nativeCanvas: Boolean(safeArgs.nativeCanvas),
      });
      if (safeArgs.loadInStudio) {
        const loaded = await callBridge('POST', '/api/rig/load', { path: result.rigPath });
        return {
          ok: loaded.ok,
          status: loaded.status,
          data: { ...result, studioLoad: loaded.data },
        };
      }
      return { ok: true, status: 200, data: result };
    }

    case 'rig_export_inochi': {
      if (typeof safeArgs.inputPath === 'string' && safeArgs.inputPath.trim()) {
        const result = exportInochiModel({
          inputPath: safeArgs.inputPath.trim(),
          outPath: safeArgs.outPath,
          format: safeArgs.format,
          id: safeArgs.id,
          name: safeArgs.name,
          author: safeArgs.author,
          includePhysics: safeArgs.includePhysics,
          includeParams: safeArgs.includeParams,
          includeExtMeta: safeArgs.includeExtMeta,
        });
        return { ok: true, status: 200, data: result };
      }
      return callBridge('POST', '/api/rig/export-inochi', safeArgs);
    }

    case 'rig_list_exporters': {
      if (safeArgs.fromStudio) {
        return callBridge('GET', '/api/rig/exporters');
      }
      const exporters = discoverExternalExporters({ repoRoot: REPO_ROOT });
      return { ok: true, status: 200, data: { ok: true, count: exporters.length, exporters } };
    }

    case 'rig_export_external': {
      if (typeof safeArgs.inputPath === 'string' && safeArgs.inputPath.trim()) {
        const result = runExternalExporter({
          pluginId: safeArgs.pluginId,
          inputPath: safeArgs.inputPath.trim(),
          outPath: safeArgs.outPath,
          id: safeArgs.id,
          name: safeArgs.name,
          options: safeArgs.options,
          repoRoot: REPO_ROOT,
        });
        return { ok: Boolean(result.ok), status: result.ok ? 200 : 400, data: result };
      }
      return callBridge('POST', '/api/rig/export-external', safeArgs);
    }

    case 'rig_set_skeleton': {
      if (Object.keys(safeArgs).length === 0) {
        return callBridge('GET', '/api/rig/skeleton');
      }
      return callBridge('POST', '/api/rig/skeleton', safeArgs);
    }

    case 'rig_control_motion':
      return callBridge('POST', '/api/rig/motion', safeArgs);

    case 'rig_play_clip':
      return callBridge('POST', '/api/rig/clip', safeArgs);

    default:
      return { ok: false, status: 400, data: { error: `Unknown tool: ${name}` } };
  }
}

async function handleRequest(msg) {
  const { id, method, params } = msg;

  // Notifications have no id and expect no reply
  if (id === undefined || id === null) {
    return;
  }

  if (method === 'initialize') {
    writeResponse({
      jsonrpc: '2.0',
      id,
      result: {
        protocolVersion: PROTOCOL_VERSION,
        capabilities: { tools: {} },
        serverInfo: SERVER_INFO,
      },
    });
    return;
  }

  if (method === 'ping') {
    writeResponse({ jsonrpc: '2.0', id, result: {} });
    return;
  }

  if (method === 'tools/list') {
    writeResponse({
      jsonrpc: '2.0',
      id,
      result: { tools: TOOLS },
    });
    return;
  }

  if (method === 'tools/call') {
    const toolName = params?.name;
    const toolArgs = params?.arguments;
    try {
      const outcome = await executeTool(toolName, toolArgs);
      writeResponse({
        jsonrpc: '2.0',
        id,
        result: {
          content: [
            {
              type: 'text',
              text: JSON.stringify(outcome.data, null, 2),
            },
          ],
          isError: !outcome.ok,
        },
      });
    } catch (err) {
      writeResponse({
        jsonrpc: '2.0',
        id,
        result: {
          content: [
            {
              type: 'text',
              text: JSON.stringify({
                ok: false,
                error: `Bridge unreachable (${getCandidateBaseUrls().join(' / ')}): ${
                  err instanceof Error ? err.message : String(err)
                }`,
              }),
            },
          ],
          isError: true,
        },
      });
    }
    return;
  }

  writeResponse({
    jsonrpc: '2.0',
    id,
    error: {
      code: -32601,
      message: `Method not found: ${String(method)}`,
    },
  });
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const rl = readline.createInterface({
    input: process.stdin,
    crlfDelay: Infinity,
  });

  rl.on('line', (line) => {
    const trimmed = line.trim();
    if (!trimmed) return;
    let parsed;
    try {
      parsed = JSON.parse(trimmed);
    } catch {
      writeResponse({
        jsonrpc: '2.0',
        id: null,
        error: { code: -32700, message: 'Parse error' },
      });
      return;
    }
    void handleRequest(parsed);
  });
}
