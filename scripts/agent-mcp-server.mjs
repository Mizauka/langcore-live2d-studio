#!/usr/bin/env node
/**
 * Zero-dependency stdio MCP (Model Context Protocol) server for
 * LangCore / QiTide LangRig Native Studio (Flutter + Valance UI + C++20 D3D11)
 * and WebGL Agent Driver.
 *
 * Environment:
 *   AGENT_DRIVER_URL    Explicit bridge URL override (highest priority)
 *   LANGRIG_STUDIO_URL  Flutter Studio loopback control URL (default: http://127.0.0.1:17355)
 */

import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import readline from 'node:readline';
import { fileURLToPath } from 'node:url';
import {
  getByDotPath,
  loadLangRigFile,
  setByDotPath,
  validateLangRig,
} from './l2rig-core.mjs';
import { exportWebglPackToLangRig, importLangRigToWebglPack } from './l2rig-convert.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, '..');

const EXPLICIT_URL = (process.env.AGENT_DRIVER_URL || process.env.LANGRIG_STUDIO_URL || '').replace(/\/+$/, '');
const DEFAULT_STUDIO_URL = 'http://127.0.0.1:17355';
const FALLBACK_WEB_URL = 'http://127.0.0.1:5173';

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
    description: 'Update visibility and opacity for one or more of the 83 LangRig parts.',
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
    name: 'rig_render_pose',
    description:
      'Render a lossless Direct3D 11 PNG snapshot of any pose/expression using the running Studio GPU or offline headless renderer.',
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
        outPath: { type: 'string' },
        modelPath: { type: 'string' },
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
    description: 'Validate a LangRig v1 (.l2rig.json) manifest and its referenced textures/head9axis.',
    inputSchema: {
      type: 'object',
      properties: {
        filePath: { type: 'string' },
        checkFiles: { type: 'boolean' },
      },
    },
  },
  {
    name: 'rig_convert',
    description: 'Lossless bidirectional conversion between WebGL pack.json+rig.json and LangRig v1 (.l2rig.json).',
    inputSchema: {
      type: 'object',
      properties: {
        direction: { type: 'string', enum: ['export', 'import'] },
        characterId: { type: 'string' },
        modelPath: { type: 'string' },
      },
      required: ['direction'],
    },
  },
];

function writeResponse(obj) {
  process.stdout.write(`${JSON.stringify(obj)}\n`);
}

function getCandidateBaseUrls() {
  if (EXPLICIT_URL) return [EXPLICIT_URL];
  return [DEFAULT_STUDIO_URL, FALLBACK_WEB_URL];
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

function findOfflineRendererExe() {
  const candidates = [
    path.join(REPO_ROOT, 'native', 'build', 'bin', 'QiTideNativeStudio.exe'),
  ];
  for (const c of candidates) {
    if (fs.existsSync(c)) return c;
  }
  return null;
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

    case 'rig_render_pose': {
      try {
        return await callBridge('POST', '/api/studio/render', safeArgs);
      } catch {
        // Fallback to offline headless C++20 D3D11 CLI renderer if Studio isn't open
        const exe = findOfflineRendererExe();
        if (!exe) {
          return {
            ok: false,
            status: 503,
            data: { ok: false, error: 'STUDIO_UNREACHABLE_AND_NO_HEADLESS_EXE' },
          };
        }
        const modelFile = resolveDefaultModelPath(safeArgs.modelPath);
        const outPath = safeArgs.outPath
          ? path.resolve(safeArgs.outPath)
          : path.join(os.tmpdir(), `langrig_mcp_pose_${Date.now()}.png`);
        const tmpPose = path.join(os.tmpdir(), `langrig_mcp_spec_${Date.now()}.json`);
        const poseObj = {
          ...(safeArgs.expression ? { expression: safeArgs.expression } : {}),
          ...(safeArgs.params && typeof safeArgs.params === 'object' ? safeArgs.params : {}),
        };
        fs.writeFileSync(tmpPose, JSON.stringify(poseObj), 'utf8');
        const cliArgs = [
          `--model=${modelFile}`,
          `--render-pose-file=${tmpPose}`,
          `--out=${outPath}`,
          `--width=${Math.round(safeArgs.width || 960)}`,
          `--height=${Math.round(safeArgs.height || 1200)}`,
        ];
        if (safeArgs.zoom != null) cliArgs.push(`--zoom=${safeArgs.zoom}`);
        if (safeArgs.panX != null) cliArgs.push(`--pan-x=${safeArgs.panX}`);
        if (safeArgs.panY != null) cliArgs.push(`--pan-y=${safeArgs.panY}`);
        if (safeArgs.bgHex) cliArgs.push(`--bg=${safeArgs.bgHex}`);
        if (safeArgs.transparent) cliArgs.push('--transparent');
        const proc = spawnSync(exe, cliArgs, { encoding: 'utf8' });
        try { fs.unlinkSync(tmpPose); } catch { /* ignore */ }
        const ok = proc.status === 0 && fs.existsSync(outPath);
        return {
          ok,
          status: ok ? 200 : 500,
          data: { ok, source: 'headless-d3d11', path: outPath, exitCode: proc.status },
        };
      }
    }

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

    case 'rig_convert': {
      if (safeArgs.direction === 'export') {
        const res = exportWebglPackToLangRig(safeArgs.characterId || 'qitide');
        return { ok: true, status: 200, data: { ok: true, direction: 'export', ...res } };
      }
      if (safeArgs.direction === 'import') {
        const res = importLangRigToWebglPack(resolveDefaultModelPath(safeArgs.modelPath));
        return { ok: true, status: 200, data: { ok: true, direction: 'import', ...res } };
      }
      return { ok: false, status: 400, data: { ok: false, error: 'INVALID_DIRECTION' } };
    }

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
