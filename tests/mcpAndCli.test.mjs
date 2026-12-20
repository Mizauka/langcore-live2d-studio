import test from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import path from 'node:path';
import { spawn, spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, '..');

function startMockStudioServer() {
  const calls = [];
  const server = http.createServer(async (req, res) => {
    const chunks = [];
    for await (const c of req) chunks.push(c);
    const raw = Buffer.concat(chunks).toString('utf8');
    const body = raw ? JSON.parse(raw) : null;
    calls.push({ method: req.method, url: req.url, body });

    res.setHeader('Content-Type', 'application/json');
    if (req.url === '/api/agent/status') {
      res.end(
        JSON.stringify({
          ok: true,
          studio: 'QiTide Flutter Studio (Mock)',
          engineReady: true,
          activeExpression: 'default',
        })
      );
      return;
    }
    if (req.url === '/api/rig') {
      res.end(
        JSON.stringify({
          ok: true,
          rig: {
            format: 'langcore-rig',
            version: '1.0.0',
            meta: { id: 'qitide', name: 'QiTide', rigVersion: '14.0.0' },
            kinematics: { hair: { backGravityRelax: 0.8 } },
            parts: [{ id: 'back_hair', group: 'hair', zIndex: 2, visible: true, opacity: 1 }],
          },
        })
      );
      return;
    }
    if (req.url === '/api/studio/render') {
      res.end(JSON.stringify({ ok: true, path: 'mock_out.png', width: 640, height: 800 }));
      return;
    }
    res.end(JSON.stringify({ ok: true, url: req.url, echo: body }));
  });

  return new Promise((resolve) => {
    server.listen(0, '127.0.0.1', () => {
      const addr = server.address();
      resolve({
        baseUrl: `http://127.0.0.1:${addr.port}`,
        calls,
        close: () =>
          new Promise((r) => {
            server.closeAllConnections?.();
            server.close(r);
          }),
      });
    });
  });
}

function runMcpRpc(env, requests) {
  return new Promise((resolve, reject) => {
    const child = spawn(process.execPath, [path.join(REPO_ROOT, 'scripts', 'agent-mcp-server.mjs')], {
      env: { ...process.env, ...env },
      stdio: ['pipe', 'pipe', 'pipe'],
    });
    const responses = [];
    let buf = '';
    child.stdout.on('data', (chunk) => {
      buf += chunk.toString('utf8');
      let nl;
      while ((nl = buf.indexOf('\n')) >= 0) {
        const line = buf.slice(0, nl).trim();
        buf = buf.slice(nl + 1);
        if (line) responses.push(JSON.parse(line));
        if (responses.length >= requests.length) {
          responses.sort((a, b) => (a.id ?? 0) - (b.id ?? 0));
          child.stdin.end();
          child.kill();
          resolve(responses);
          return;
        }
      }
    });
    child.on('error', reject);
    child.on('close', () => {
      responses.sort((a, b) => (a.id ?? 0) - (b.id ?? 0));
      resolve(responses);
    });
    for (const r of requests) {
      child.stdin.write(`${JSON.stringify(r)}\n`);
    }
  });
}

test('MCP stdio server exposes all legacy avatar_* and LangRig native rig_* tools and calls Studio HTTP API', async () => {
  const srv = await startMockStudioServer();
  try {
    const responses = await runMcpRpc(
      { LANGRIG_STUDIO_URL: srv.baseUrl, AGENT_DRIVER_URL: srv.baseUrl },
      [
        { jsonrpc: '2.0', id: 1, method: 'initialize', params: {} },
        { jsonrpc: '2.0', id: 2, method: 'tools/list', params: {} },
        { jsonrpc: '2.0', id: 3, method: 'tools/call', params: { name: 'rig_get_manifest', arguments: { section: 'kinematics.hair' } } },
        { jsonrpc: '2.0', id: 4, method: 'tools/call', params: { name: 'rig_patch', arguments: { path: 'kinematics.hair.backGravityRelax', value: 0.85, save: true } } },
        { jsonrpc: '2.0', id: 5, method: 'tools/call', params: { name: 'rig_set_params', arguments: { expression: 'surprised', params: { ParamAngleZ: 18 } } } },
        { jsonrpc: '2.0', id: 6, method: 'tools/call', params: { name: 'rig_trigger_action', arguments: { action: 'ear_twitch', side: 'L', strength: 1.0 } } },
        { jsonrpc: '2.0', id: 7, method: 'tools/call', params: { name: 'rig_set_view', arguments: { backdrop: 'chroma', theme: 'dark', zoom: 1.6, targetFps: 120 } } },
        { jsonrpc: '2.0', id: 8, method: 'tools/call', params: { name: 'rig_render_pose', arguments: { transparent: true, width: 640, height: 800 } } },
        { jsonrpc: '2.0', id: 9, method: 'tools/call', params: { name: 'rig_validate', arguments: { filePath: 'models/qitide/qitide.l2rig.json' } } },
        { jsonrpc: '2.0', id: 10, method: 'tools/call', params: { name: 'rig_set_obs', arguments: { spoutEnabled: true, cleanWindowOpen: true, width: 1920, height: 1080, backdrop: 'transparent' } } },
        { jsonrpc: '2.0', id: 11, method: 'tools/call', params: { name: 'studio_postfx', arguments: { sample: '01_hologram_scan', intensity: 0.9 } } },
      ]
    );

    assert.equal(responses.length, 11);
    const tools = responses[1].result.tools.map((t) => t.name);
    for (const required of [
      'avatar_get_capabilities',
      'avatar_perform',
      'rig_get_manifest',
      'rig_patch',
      'rig_reload',
      'rig_set_params',
      'rig_trigger_action',
      'rig_set_parts',
      'rig_set_physics',
      'rig_set_view',
      'rig_set_obs',
      'studio_postfx',
      'rig_render_pose',
      'rig_validate',
    ]) {
      assert.ok(tools.includes(required), `Missing MCP tool ${required}`);
    }

    const manifestPayload = JSON.parse(responses[2].result.content[0].text);
    assert.equal(manifestPayload.value.backGravityRelax, 0.8);

    const validatePayload = JSON.parse(responses[8].result.content[0].text);
    assert.equal(validatePayload.ok, true);
    assert.equal(validatePayload.parts, 83);

    assert.ok(srv.calls.some((c) => c.url === '/api/rig/patch' && c.body.value === 0.85));
    assert.ok(srv.calls.some((c) => c.url === '/api/rig/expression' && c.body.id === 'surprised'));
    assert.ok(srv.calls.some((c) => c.url === '/api/rig/params' && c.body.params.ParamAngleZ === 18));
    assert.ok(srv.calls.some((c) => c.url === '/api/rig/ear-twitch' && c.body.side === 'L'));
    assert.ok(srv.calls.some((c) => c.url === '/api/studio/view' && c.body.backdrop === 'chroma' && c.body.targetFps === 120));
    assert.ok(srv.calls.some((c) => c.url === '/api/studio/obs' && c.body.spoutEnabled === true && c.body.cleanWindowOpen === true));
    assert.ok(srv.calls.some((c) => c.url === '/api/studio/postfx' && c.body.sample === '01_hologram_scan'));
    assert.ok(srv.calls.some((c) => c.url === '/api/studio/render' && c.body.transparent === true));
  } finally {
    await srv.close();
  }
});

test('l2rig-cli studio subcommands drive running Flutter Studio loopback API', async () => {
  const srv = await startMockStudioServer();
  const cli = path.join(REPO_ROOT, 'scripts', 'l2rig-cli.mjs');
  const runCli = (args) =>
    new Promise((resolve, reject) => {
      const child = spawn(process.execPath, [cli, ...args, `--url=${srv.baseUrl}`], {
        cwd: REPO_ROOT,
        stdio: ['ignore', 'pipe', 'pipe'],
      });
      let stdout = '';
      let stderr = '';
      child.stdout.on('data', (c) => (stdout += c.toString('utf8')));
      child.stderr.on('data', (c) => (stderr += c.toString('utf8')));
      child.on('error', reject);
      child.on('close', (status) => resolve({ status, stdout, stderr }));
    });

  try {
    const r1 = await runCli(['studio', 'status']);
    assert.equal(r1.status, 0, r1.stderr);
    assert.equal(JSON.parse(r1.stdout).ok, true);

    const r2 = await runCli(['studio', 'expr', 'happy']);
    assert.equal(r2.status, 0, r2.stderr);

    const r3 = await runCli(['studio', 'params', '--set', 'ParamAngleZ=15', '--set', 'ParamMouthTongueOut=0.7']);
    assert.equal(r3.status, 0, r3.stderr);

    const r4 = await runCli(['studio', 'ear', 'R', '0.9']);
    assert.equal(r4.status, 0, r4.stderr);

    const r5 = await runCli(['studio', 'tail', '1.0']);
    assert.equal(r5.status, 0, r5.stderr);

    const r6 = await runCli(['studio', 'patch', '--set', 'kinematics.neck.rollFollow=0.06', '--save']);
    assert.equal(r6.status, 0, r6.stderr);

    const r7 = await runCli(['studio', 'view', '--fps', '120', '--zoom', '2.1', '--bg', 'dark', '--theme', 'dark']);
    assert.equal(r7.status, 0, r7.stderr);

    const r8 = await runCli(['studio', 'render', '--transparent']);
    assert.equal(r8.status, 0, r8.stderr);
    assert.equal(JSON.parse(r8.stdout).path, 'mock_out.png');

    const r9 = await runCli(['studio', 'obs', 'spout', 'on', '--width', '1920', '--height', '1080']);
    assert.equal(r9.status, 0, r9.stderr);

    const r10 = await runCli(['studio', 'obs', 'window', 'open', '--bg', 'chromaGreen', '--top', 'true']);
    assert.equal(r10.status, 0, r10.stderr);

    const r11 = await runCli(['studio', 'obs', 'pure', 'on']);
    assert.equal(r11.status, 0, r11.stderr);

    const r12 = await runCli(['studio', 'postfx', '--sample', '03_golden_aura_rim', '--intensity', '0.85']);
    assert.equal(r12.status, 0, r12.stderr);

    assert.ok(srv.calls.some((c) => c.url === '/api/rig/expression' && c.body.id === 'happy'));
    assert.ok(srv.calls.some((c) => c.url === '/api/rig/params' && c.body.params.ParamMouthTongueOut === 0.7));
    assert.ok(srv.calls.some((c) => c.url === '/api/rig/ear-twitch' && c.body.side === 'R'));
    assert.ok(srv.calls.some((c) => c.url === '/api/rig/tail-wag'));
    assert.ok(srv.calls.some((c) => c.url === '/api/rig/patch' && c.body.save === true));
    assert.ok(srv.calls.some((c) => c.url === '/api/studio/view' && c.body.zoom === 2.1 && c.body.targetFps === 120));
    assert.ok(srv.calls.some((c) => c.url === '/api/studio/obs' && c.body.spoutEnabled === true && c.body.width === 1920));
    assert.ok(srv.calls.some((c) => c.url === '/api/studio/obs' && c.body.cleanWindowOpen === true && c.body.backdrop === 'chromaGreen'));
    assert.ok(srv.calls.some((c) => c.url === '/api/studio/obs' && c.body.pureObsMode === true));
    assert.ok(srv.calls.some((c) => c.url === '/api/studio/postfx' && c.body.sample === '03_golden_aura_rim' && c.body.intensity === 0.85));
  } finally {
    await srv.close();
  }
});
