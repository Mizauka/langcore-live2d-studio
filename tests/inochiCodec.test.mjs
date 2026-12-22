import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import {
  INOCHI_NO_TEXTURE,
  INOCHI_TEX_PNG,
  INOCHI_TEX_TGA,
  decodeTgaRgba,
  encodePngRgba,
  exportInochiModel,
  importInochiModel,
  parseInochiBuffer,
  premultiplyRgba,
  unpremultiplyRgba,
  writeInochiBuffer,
} from '../scripts/inochi-codec.mjs';
import { validateLangRig } from '../scripts/l2rig-core.mjs';
import { discoverExternalExporters, runExternalExporter } from '../scripts/external-exporters.mjs';
import { readPsdLayers } from '../scripts/psd-codec.mjs';
import { decodePngRgba } from '../scripts/spine-importer.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, '..');

function makeUncompressedTga32(width, height, rgba) {
  const hdr = Buffer.alloc(18, 0);
  hdr[2] = 2; // uncompressed true-color
  hdr.writeUInt16LE(width, 12);
  hdr.writeUInt16LE(height, 14);
  hdr[16] = 32; // 32-bit BGRA
  hdr[17] = 0x28; // top-left origin + 8-bit alpha
  const body = Buffer.alloc(width * height * 4);
  for (let i = 0; i < width * height; i++) {
    body[i * 4] = rgba[i * 4 + 2]; // B
    body[i * 4 + 1] = rgba[i * 4 + 1]; // G
    body[i * 4 + 2] = rgba[i * 4]; // R
    body[i * 4 + 3] = rgba[i * 4 + 3]; // A
  }
  return Buffer.concat([hdr, body]);
}

test('encodePngRgba & decodePngRgba round-trip exact RGBA pixels losslessly', () => {
  const w = 16;
  const h = 12;
  const rgba = new Uint8Array(w * h * 4);
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      const i = (y * w + x) * 4;
      rgba[i] = (x * 17) & 0xff;
      rgba[i + 1] = (y * 23) & 0xff;
      rgba[i + 2] = ((x + y) * 11) & 0xff;
      rgba[i + 3] = x === 0 ? 0 : 255;
    }
  }
  const png = encodePngRgba(rgba, w, h);
  assert.equal(png[0], 0x89);
  const decoded = decodePngRgba(png);
  assert.equal(decoded.width, w);
  assert.equal(decoded.height, h);
  assert.deepEqual(decoded.rgba, rgba);
});

test('decodeTgaRgba decodes 32-bit BGRA TGA cleanly and parseInochiBuffer parses third-party .inx with TGA + masks', () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'langrig-inx-tga-'));
  try {
    const faceRgba = new Uint8Array(64 * 64 * 4);
    const blushRgba = new Uint8Array(32 * 16 * 4);
    for (let i = 0; i < 64 * 64; i++) {
      faceRgba[i * 4] = 250;
      faceRgba[i * 4 + 1] = 220;
      faceRgba[i * 4 + 2] = 200;
      faceRgba[i * 4 + 3] = 255;
    }
    for (let i = 0; i < 32 * 16; i++) {
      blushRgba[i * 4] = 240;
      blushRgba[i * 4 + 1] = 100;
      blushRgba[i * 4 + 2] = 120;
      blushRgba[i * 4 + 3] = 200;
    }

    const tgaBuf = makeUncompressedTga32(64, 64, faceRgba);
    const decTga = decodeTgaRgba(tgaBuf);
    assert.equal(decTga.width, 64);
    assert.equal(decTga.height, 64);
    assert.deepEqual(decTga.rgba, faceRgba);

    const pngBuf = encodePngRgba(blushRgba, 32, 16);
    const inxBuf = writeInochiBuffer({
      puppet: {
        meta: { name: 'ThirdPartyPuppet', version: '1.0.0', artist: 'OpenArtist' },
        physics: { pixelsPerMeter: 1000, gravity: 9.8 },
        nodes: {
          uuid: 1,
          name: 'Root',
          type: 'Node',
          enabled: true,
          zsort: 0,
          transform: { trans: [0, 0, 0], rot: [0, 0, 0], scale: [1, 1] },
          children: [
            {
              uuid: 100,
              name: 'FaceBase',
              type: 'Part',
              enabled: true,
              zsort: 5,
              transform: { trans: [0, 0, 0], rot: [0, 0, 0], scale: [1, 1] },
              textures: [0, -1, -1],
              blend_mode: 'Normal',
              opacity: 1.0,
              masks: [],
            },
            {
              uuid: 101,
              name: 'CheekBlush',
              type: 'Part',
              enabled: true,
              zsort: 1,
              transform: { trans: [0, 8, 0], rot: [0, 0, 0], scale: [1, 1] },
              textures: [1, -1, -1],
              blend_mode: 'Multiply',
              opacity: 0.75,
              masks: [{ source: 100, mode: 'Mask' }],
            },
            {
              uuid: 102,
              name: 'HairPhys',
              type: 'SimplePhysics',
              enabled: true,
              gravity: 1.0,
              length: 120,
              frequency: 1.5,
              angle_damping: 0.4,
              length_damping: 0.5,
            },
          ],
        },
        param: [],
      },
      textures: [
        { encoding: INOCHI_TEX_TGA, data: tgaBuf },
        { encoding: INOCHI_TEX_PNG, data: pngBuf },
      ],
    });

    assert.equal(inxBuf.subarray(0, 8).toString('ascii'), 'TRNSRTS\0');
    const parsed = parseInochiBuffer(inxBuf);
    assert.equal(parsed.textures.length, 2);
    assert.equal(parsed.textures[0].encoding, INOCHI_TEX_TGA);
    assert.equal(parsed.textures[1].encoding, INOCHI_TEX_PNG);

    const inxPath = path.join(tmpDir, 'third_party.inx');
    fs.writeFileSync(inxPath, inxBuf);
    const outDir = path.join(tmpDir, 'imported');
    const res = importInochiModel({ inputPath: inxPath, outDir, height: 512 });

    assert.equal(res.ok, true);
    assert.equal(res.summary.importedParts, 2);
    assert.equal(res.summary.inochiPhysicsNodes, 1);

    const rig = JSON.parse(fs.readFileSync(res.rigPath, 'utf8'));
    assert.equal(validateLangRig(rig).ok, true);
    const blush = rig.parts.find((p) => p.id === 'CheekBlush');
    assert.ok(blush, 'Expected CheekBlush part with preserved case');
    assert.equal(blush.blendMode, 'multiply');
    assert.equal(blush.clipBy, 'FaceBase');
    assert.equal(blush.role, 'FACE_BASE');
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('QiTide bundled LangRig exports to spec-compliant .inx & .inp and round-trips cleanly back to validated LangRig', () => {
  const qitideRig = path.join(REPO_ROOT, 'models', 'qitide', 'qitide.l2rig.json');
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'langrig-qitide-inx-'));
  try {
    const inxPath = path.join(tmpDir, 'qitide.inx');
    const expRes = exportInochiModel({ inputPath: qitideRig, outPath: inxPath, format: 'inx' });
    assert.equal(expRes.ok, true);
    assert.equal(expRes.format, 'inx');
    assert.ok(expRes.partCount >= 75, `Expected >=75 exported parts, got ${expRes.partCount}`);
    assert.ok(expRes.paramCount >= 8, `Expected >=8 Inochi2D params, got ${expRes.paramCount}`);
    assert.ok(fs.existsSync(inxPath));

    // Verify binary container magic, Head hierarchy parenting (cat ears under Head!), & structure
    const parsed = parseInochiBuffer(fs.readFileSync(inxPath));
    assert.equal(parsed.puppet.meta.name, expRes.modelName);
    assert.equal(parsed.textures.length, expRes.textureCount);
    assert.ok(parsed.extensions['com.langcore.langrig'], 'Expected com.langcore.langrig extension');
    assert.ok(parsed.extensions['com.langcore.langrig'].head9Axis, 'Expected head9Axis embedded in EXT_SECT');
    const bodyNode = parsed.puppet.nodes.children.find((n) => n.name === 'Body');
    const headNode = bodyNode.children.find((n) => n.name === 'Head');
    assert.ok(
      headNode.children.some((n) => n.name === 'head_fin_L_back'),
      'Cat ears (head_fin_L_back) must be parented under Head, not Body!'
    );

    // Strict Inochi2D v0.8.x (fghj / mir.parse!uint) schema invariants:
    // 1. All uint fields (uuid, textures, mask sources, simplephysics param, mesh indices) must be non-negative uint32/uint16
    const assertUint32 = (v, label) => {
      assert.equal(typeof v, 'number', `${label} must be number`);
      assert.ok(Number.isInteger(v) && v >= 0 && v <= 0xffffffff, `${label}=${v} must be uint32`);
    };
    (function checkNode(n) {
      assertUint32(n.uuid, `node(${n.name}).uuid`);
      if (n.type === 'Part') {
        assert.ok(Array.isArray(n.textures) && n.textures.length === 3, `Part(${n.name}).textures must have 3 slots`);
        for (let s = 0; s < 3; s++) {
          assertUint32(n.textures[s], `Part(${n.name}).textures[${s}]`);
        }
        assert.equal(n.textures[1], INOCHI_NO_TEXTURE, 'Unused emissive slot must be uint.max (4294967295)');
        assert.equal(n.textures[2], INOCHI_NO_TEXTURE, 'Unused bumpmap slot must be uint.max (4294967295)');
        assert.equal('emissionStrength' in n, false, 'Omit default emissionStrength to avoid inochi2d 0.8.6/0.8.7 tint typo');
        for (const m of n.masks || []) {
          assertUint32(m.source, `Part(${n.name}).mask.source`);
        }
        for (const idx of n.mesh?.indices || []) {
          assert.ok(Number.isInteger(idx) && idx >= 0 && idx <= 0xffff, `Part(${n.name}).mesh index ${idx} must be ushort`);
        }
      } else if (n.type === 'SimplePhysics') {
        assertUint32(n.param, `SimplePhysics(${n.name}).param`);
      }
      for (const c of n.children || []) checkNode(c);
    })(parsed.puppet.nodes);

    // 2. Parameter binding values/isSet matrices must match [xCount][yCount] == [axis_points[0].length][axis_points[1].length]
    for (const p of parsed.puppet.param || []) {
      assertUint32(p.uuid, `param(${p.name}).uuid`);
      assert.ok(p.max[0] > p.min[0] && p.max[1] > p.min[1], `param(${p.name}) must have non-zero axis ranges`);
      const xCount = p.axis_points[0].length;
      const yCount = p.axis_points[1].length;
      for (const b of p.bindings || []) {
        assertUint32(b.node, `param(${p.name}).binding.node`);
        assert.equal(b.values.length, xCount, `param(${p.name}).${b.param_name} values X length mismatch`);
        assert.equal(b.isSet.length, xCount, `param(${p.name}).${b.param_name} isSet X length mismatch`);
        for (let xi = 0; xi < xCount; xi++) {
          assert.equal(b.values[xi].length, yCount, `param(${p.name}).${b.param_name} values[${xi}] Y length mismatch`);
          assert.equal(b.isSet[xi].length, yCount, `param(${p.name}).${b.param_name} isSet[${xi}] Y length mismatch`);
        }
      }
    }

    // 3. PuppetUsageRights uses canonical camelCase keys
    assert.equal(parsed.puppet.meta.rights.allowedUsers, 'OnlyAuthor');
    assert.equal(parsed.puppet.meta.rights.allowRedistribution, 'Prohibited');
    assert.equal(parsed.puppet.meta.rights.allowModification, 'AllowPersonal');

    // 4. All exported .inx textures MUST be premultiplied RGBA (rgb <= alpha; alpha=0 => rgb=0)
    //    because Inochi2D renders textures directly with glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA).
    const pmSample = premultiplyRgba(new Uint8Array([160, 155, 143, 0, 200, 100, 50, 128, 255, 128, 64, 255]));
    assert.deepEqual([...pmSample.subarray(0, 4)], [0, 0, 0, 0]);
    assert.ok(pmSample[4] <= pmSample[7] && pmSample[5] <= pmSample[7] && pmSample[6] <= pmSample[7]);
    const upmSample = unpremultiplyRgba(pmSample);
    assert.deepEqual([...upmSample.subarray(0, 4)], [0, 0, 0, 0]);
    assert.deepEqual([...upmSample.subarray(8, 12)], [255, 128, 64, 255]);

    for (const tex of parsed.textures) {
      const dec = decodePngRgba(tex.data);
      for (let i = 0; i < dec.rgba.length; i += 4) {
        const a = dec.rgba[i + 3];
        assert.ok(
          dec.rgba[i] <= a && dec.rgba[i + 1] <= a && dec.rgba[i + 2] <= a,
          `Texture #${tex.index} pixel ${i / 4} not premultiplied: rgba=[${dec.rgba[i]},${dec.rgba[i + 1]},${dec.rgba[i + 2]},${a}]`
        );
      }
    }

    // 5. Evaluate effective neutral opacity at parameter defaults: closed eyes, starry eyes,
    //    open/pout/tongue-out mouths, and far-side turn hair must evaluate to 0 at neutral pose!
    const partByName = new Map();
    (function collectParts(n) {
      if (n.type === 'Part') partByName.set(n.name, n);
      for (const c of n.children || []) collectParts(c);
    })(parsed.puppet.nodes);

    function evalDefaultOpacity(partName) {
      const node = partByName.get(partName);
      assert.ok(node, `Expected exported part ${partName}`);
      let op = node.opacity;
      for (const p of parsed.puppet.param || []) {
        const nx = (p.defaults[0] - p.min[0]) / (p.max[0] - p.min[0]);
        const ny = p.is_vec2 ? (p.defaults[1] - p.min[1]) / (p.max[1] - p.min[1]) : 0;
        const ix = p.axis_points[0].findIndex((v) => Math.abs(v - nx) < 1e-4);
        const iy = p.is_vec2 ? p.axis_points[1].findIndex((v) => Math.abs(v - ny) < 1e-4) : 0;
        assert.ok(ix >= 0 && iy >= 0, `Param ${p.name} default (${nx},${ny}) must align with an axis keypoint`);
        for (const b of p.bindings || []) {
          if (b.node === node.uuid && b.param_name === 'opacity') {
            op *= b.values[ix][iy];
          }
        }
      }
      return op;
    }

    for (const hiddenName of [
      'eye_L_closed',
      'eye_R_closed',
      'eye_L_starry',
      'eye_R_starry',
      'mouth_cavity',
      'mouth_tongue',
      'mouth_lip_open',
      'mouth_pout',
      'mouth_tongue_out',
      'blush_auto',
      'hair_side_R_outer_far608',
      'hair_side_L_outer_far994',
    ]) {
      assert.equal(evalDefaultOpacity(hiddenName), 0, `${hiddenName} must be hidden at neutral pose`);
    }
    for (const visibleName of [
      'mouth_closed',
      'eye_L_sclera',
      'eye_L_iris',
      'eye_R_sclera',
      'eye_R_iris',
      'hair_side_R_outer',
      'hair_side_L_outer',
    ]) {
      assert.equal(evalDefaultOpacity(visibleName), 1, `${visibleName} must be visible at neutral pose`);
    }

    // 6. SimplePhysics nodes should live on parent (Head / Body), not inside driven Hair / Tail groups
    assert.ok(headNode.children.some((n) => n.type === 'SimplePhysics' && n.name === 'Hair Physics'));
    assert.ok(bodyNode.children.some((n) => n.type === 'SimplePhysics' && n.name === 'Tail Physics'));

    // 7. Native Inochi2D animations (Idle, Auto Blink, Ear Twitch, Tail Wag + all Expr:*) &
    //    Inochi Session EXT_SECT pre-wired tracking bindings and animation controls
    const paramUuidSet = new Set((parsed.puppet.param || []).map((p) => p.uuid));
    assert.ok(expRes.animationCount >= 10, `Expected >=10 exported Inochi2D animations, got ${expRes.animationCount}`);
    assert.ok(expRes.trackingBindingCount >= 12, `Expected >=12 pre-wired tracking bindings, got ${expRes.trackingBindingCount}`);
    for (const reqAnim of ['Idle', 'Auto Blink', 'Ear Twitch', 'Tail Wag', 'Expr: Happy', 'Expr: Pout / Shy', 'Expr: Starry / Wow', 'Expr: Tongue Out']) {
      const anim = parsed.puppet.animations?.[reqAnim];
      assert.ok(anim, `Expected native Inochi2D animation "${reqAnim}"`);
      assert.ok(anim.length > 0 && Array.isArray(anim.lanes) && anim.lanes.length > 0, `Animation "${reqAnim}" must have lanes`);
      for (const lane of anim.lanes) {
        assertUint32(lane.uuid, `anim(${reqAnim}).lane.uuid`);
        assert.ok(paramUuidSet.has(lane.uuid), `anim(${reqAnim}).lane.uuid=${lane.uuid} must match a puppet parameter`);
        assert.equal(lane.merge_mode, 'Forced', `anim(${reqAnim}) must use Forced merge_mode (avoids inochi2d v0.8 vec2 bug)`);
        assert.ok(Array.isArray(lane.keyframes) && lane.keyframes.length >= 2, `anim(${reqAnim}) lane must have >=2 keyframes`);
        for (const kf of lane.keyframes) {
          assert.ok(Number.isInteger(kf.frame) && kf.frame >= 0 && kf.frame <= anim.length, `Invalid keyframe frame ${kf.frame}`);
          assert.ok(Number.isFinite(kf.value), `Invalid keyframe value ${kf.value}`);
        }
      }
    }
    const sessionBindings = parsed.extensions['com.inochi2d.inochi-session.bindings'];
    assert.ok(Array.isArray(sessionBindings) && sessionBindings.length >= 12, 'Expected pre-wired Inochi Session tracking bindings');
    for (const tb of sessionBindings) {
      assertUint32(tb.param, `sessionBinding(${tb.name}).param`);
      assert.ok(paramUuidSet.has(tb.param), `sessionBinding(${tb.name}).param must match a puppet parameter`);
      assert.equal(tb.bindingType, 'RatioBinding');
      assert.ok(Array.isArray(tb.inRange) && tb.inRange.length === 2);
      assert.ok(Array.isArray(tb.outRange) && tb.outRange.length === 2);
    }
    const sessionAnimCtrls = parsed.extensions['com.inochi2d.inochi-session.animations'];
    assert.ok(Array.isArray(sessionAnimCtrls) && sessionAnimCtrls.length >= 10, 'Expected Inochi Session animation controls');
    const idleCtrl = sessionAnimCtrls.find((a) => a.name === 'Idle');
    assert.ok(idleCtrl && idleCtrl.loop === true && idleCtrl.triggerType === 'Event' && idleCtrl.playEvent === 3, 'Idle animation must auto-play on Load|Idle');

    // Also test .inp runtime container export
    const inpPath = path.join(tmpDir, 'qitide.inp');
    const inpRes = exportInochiModel({ inputPath: qitideRig, outPath: inpPath, format: 'inp' });
    assert.equal(inpRes.ok, true);
    assert.equal(inpRes.format, 'inp');
    assert.ok(fs.existsSync(inpPath));

    // Round-trip import .inx -> new LangRig v1 (.l2rig.json + .psd + head9axis.json) with height=1328 (as Studio does)
    const rtDir = path.join(tmpDir, 'roundtrip');
    const impRes = importInochiModel({ inputPath: inxPath, outDir: rtDir, height: 1328 });
    assert.equal(impRes.ok, true);
    assert.equal(impRes.summary.restoredLangRigExtension, true);
    assert.equal(impRes.summary.importedParts, expRes.partCount);

    const rtRig = JSON.parse(fs.readFileSync(impRes.rigPath, 'utf8'));
    const val = validateLangRig(rtRig);
    assert.equal(val.ok, true, `Round-trip validation errors: ${(val.errors || []).join('; ')}`);
    assert.equal(rtRig.canvas.width, 996);
    assert.equal(rtRig.canvas.height, 1328);
    assert.equal(rtRig.head9AxisRef, 'head9axis.json');
    assert.ok(fs.existsSync(path.join(rtDir, 'head9axis.json')), 'Expected restored head9axis.json');
    const earPart = rtRig.parts.find((p) => p.id === 'head_fin_L_back');
    assert.ok(earPart, 'Expected preserved case ID head_fin_L_back');
    assert.equal(earPart.role, 'HEAD_FIN');
    assert.equal(earPart.layer, 'head_fin_L_back');
    const eyeIris = rtRig.parts.find((p) => p.id === 'eye_L_iris');
    assert.ok(eyeIris, 'Expected preserved case ID eye_L_iris');
    assert.equal(eyeIris.role, 'EYE_IRIS');
    assert.equal(eyeIris.clipBy, 'eye_L_sclera');
    const psd = readPsdLayers(fs.readFileSync(impRes.psdPath));
    assert.ok(psd.layers.length >= expRes.partCount);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('External exporter plugin discovery & execution works cleanly via exporter.plugin.json', () => {
  const qitideRig = path.join(REPO_ROOT, 'models', 'qitide', 'qitide.l2rig.json');
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'langrig-ext-plugin-'));
  try {
    const pluginDir = path.join(tmpDir, 'mock-exporter');
    fs.mkdirSync(pluginDir, { recursive: true });
    const runnerPath = path.join(pluginDir, 'run.mjs');
    fs.writeFileSync(
      runnerPath,
      `import fs from 'node:fs';
import path from 'node:path';
const args = process.argv.slice(2);
const outIdx = args.indexOf('--out');
const outDir = outIdx >= 0 ? args[outIdx + 1] : '.';
fs.mkdirSync(outDir, { recursive: true });
const outFile = path.join(outDir, 'echo.json');
fs.writeFileSync(outFile, JSON.stringify({ argv: args }), 'utf8');
console.log(JSON.stringify({ ok: true, outPath: outDir, echoFile: outFile, argCount: args.length }));
`,
      'utf8'
    );
    fs.writeFileSync(
      path.join(pluginDir, 'exporter.plugin.json'),
      JSON.stringify(
        {
          schema: 'langrig-exporter-plugin/v1',
          id: 'mock-echo',
          name: 'Mock Echo Exporter',
          nameZh: '测试回显导出插件',
          outputType: 'directory',
          command: process.execPath,
          args: [runnerPath, '--input', '{input}', '--out', '{outPath}'],
          idFlag: '--id',
          options: [
            { key: 'quality', type: 'select', flag: '--quality', choices: ['low', 'high'], default: 'high' },
            { key: 'includePhysics', type: 'bool', flag: '--no-physics', invertBool: true, default: true },
          ],
        },
        null,
        2
      ),
      'utf8'
    );

    const discovered = discoverExternalExporters({ repoRoot: tmpDir, extraPaths: [tmpDir] });
    const mock = discovered.find((p) => p.id === 'mock-echo');
    assert.ok(mock, 'Expected mock-echo plugin to be discovered');
    assert.equal(mock.available, true);

    const outDir = path.join(tmpDir, 'export_out');
    const res = runExternalExporter({
      pluginId: 'mock-echo',
      inputPath: qitideRig,
      outPath: outDir,
      id: 'qitide_test',
      options: { quality: 'low', includePhysics: false },
      repoRoot: tmpDir,
      extraPaths: [tmpDir],
    });
    assert.equal(res.ok, true);
    assert.equal(res.pluginId, 'mock-echo');
    const echo = JSON.parse(fs.readFileSync(path.join(outDir, 'echo.json'), 'utf8'));
    assert.ok(echo.argv.includes('--id'));
    assert.ok(echo.argv.includes('qitide_test'));
    assert.ok(echo.argv.includes('--quality'));
    assert.ok(echo.argv.includes('low'));
    assert.ok(echo.argv.includes('--no-physics'));
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
