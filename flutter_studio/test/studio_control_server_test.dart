import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:qitide_studio/models/studio_models.dart';
import 'package:qitide_studio/services/studio_control_server.dart';

class _MockDelegate implements StudioControlDelegate {
  String expression = 'default';
  String state = 'idle';
  final Map<String, double> params = {};
  final List<String> actions = [];
  final List<ControlLogEntry> logs = [];
  Map<String, dynamic> rig = {
    'format': 'langcore-rig',
    'version': '1.0.0',
    'kinematics': {
      'hair': {'backGravityRelax': 0.8},
    },
  };

  @override
  Map<String, dynamic> getControlStatusSnapshot() => {
        'semanticState': state,
        'activeExpression': expression,
        'engineReady': true,
      };

  @override
  Future<Map<String, dynamic>> getRigManifest() async => rig;

  @override
  Future<Map<String, dynamic>> patchRigDotPath(
    String path,
    Object? value, {
    bool save = false,
  }) async {
    actions.add('patch:$path=$value:save=$save');
    return {'ok': true, 'path': path, 'value': value, 'saved': save};
  }

  @override
  Future<Map<String, dynamic>> reloadRig() async {
    actions.add('reload');
    return {'ok': true};
  }

  @override
  Future<Map<String, dynamic>> loadRigPath(String path) async {
    actions.add('load:$path');
    return {'ok': true, 'path': path};
  }

  @override
  Future<Map<String, dynamic>> importExternalModel(Map<String, dynamic> body) async {
    final p = (body['path'] ?? body['inputPath'] ?? '').toString();
    actions.add('import:$p');
    return {
      'ok': p.isNotEmpty,
      'format': p.toLowerCase().endsWith('.psd') ? 'psd' : 'moc3',
      'backend': 'native',
      'rigPath': '/tmp/imported.l2rig.json',
      'loaded': body['load'] != false,
    };
  }

  @override
  Future<Map<String, dynamic>> exportToL2Rig(Map<String, dynamic> body) async {
    final outPath = (body['outPath'] ?? body['outDir'] ?? '').toString();
    final mode = body['asDirectory'] == true ? 'dir' : 'zip';
    actions.add('export-l2rig:$mode:$outPath');
    return {
      'ok': true,
      'mode': mode,
      'outPath': mode == 'dir' ? outPath : '$outPath/qitide.l2rig',
      'partCount': 83,
      'expressionCount': 8,
      'entryCount': 16,
    };
  }

  @override
  Future<List<Map<String, dynamic>>> listExternalExporters() async {
    actions.add('list-exporters');
    return [
      {
        'id': 'demo-plugin',
        'name': 'Demo Local Exporter',
        'available': true,
      },
    ];
  }

  @override
  Future<Map<String, dynamic>> exportToExternal(Map<String, dynamic> body) async {
    final pluginId = (body['pluginId'] ?? '').toString();
    final outPath = (body['outPath'] ?? '').toString();
    actions.add('export-external:$pluginId:$outPath');
    return {
      'ok': pluginId.isNotEmpty,
      'pluginId': pluginId,
      'outPath': outPath,
    };
  }

  @override
  Future<Map<String, dynamic>> saveRig() async {
    actions.add('save');
    return {'ok': true};
  }

  @override
  Future<void> applyParamsPatch(
    Map<String, double> patch, {
    bool resetOthers = false,
  }) async {
    if (resetOthers) params.clear();
    params.addAll(patch);
  }

  @override
  Future<void> setExpressionById(String id) async {
    expression = id;
  }

  @override
  Future<void> toggleExpressionById(String id) async {
    expression = expression == id ? 'default' : id;
    actions.add('toggle-expr:$id');
  }

  @override
  Future<Map<String, dynamic>> controlMotion(Map<String, dynamic> body) async {
    final action = (body['action'] ?? 'play').toString();
    final id = (body['id'] ?? '').toString();
    actions.add('motion:$action:$id');
    return {
      'ok': true,
      'motion': {
        'hasMotions': true,
        'motionCount': 1,
        'activeMotion': action == 'stop' ? '' : id,
        'playing': action == 'play' || action == 'resume',
        'paused': action == 'pause',
        'loop': body['loop'] == true,
      },
    };
  }

  @override
  Future<void> triggerEarTwitch(String side, {double strength = 1.0}) async {
    actions.add('ear:$side:$strength');
  }

  @override
  Future<void> triggerTailWag({double strength = 1.0}) async {
    actions.add('tail:$strength');
  }

  final Map<String, Map<String, dynamic>> partsState = {};

  @override
  Future<void> applyPartsPatch(Map<String, Map<String, dynamic>> parts) async {
    parts.forEach((k, v) {
      partsState[k] = {...?partsState[k], ...v};
    });
    actions.add('parts:${parts.keys.join(',')}');
  }

  final Map<String, dynamic> skeletonState = {
    'hasSkeleton': true,
    'boneCount': 4,
    'ikCount': 1,
    'slotCount': 2,
    'activeSkin': 'default',
    'activeClip': '',
    'clipPlaying': false,
    'skins': ['default', 'alt'],
    'clips': [
      {'name': 'wave', 'duration': 1.2, 'loop': true},
    ],
  };

  @override
  Future<Map<String, dynamic>> getSkeletonStatus() async =>
      Map<String, dynamic>.from(skeletonState);

  @override
  Future<Map<String, dynamic>> applySkeletonPatch(Map<String, dynamic> body) async {
    if (body['skin'] is String) skeletonState['activeSkin'] = body['skin'];
    actions.add('skeleton:${body.keys.join(',')}');
    return {'ok': true, 'skeleton': Map<String, dynamic>.from(skeletonState)};
  }

  @override
  Future<Map<String, dynamic>> controlSkeletonClip(Map<String, dynamic> body) async {
    final action = (body['action'] ?? 'play').toString();
    if (action == 'stop') {
      skeletonState['clipPlaying'] = false;
      skeletonState['activeClip'] = '';
    } else {
      skeletonState['clipPlaying'] = true;
      skeletonState['activeClip'] = (body['name'] ?? 'wave').toString();
    }
    actions.add('clip:$action:${skeletonState['activeClip']}');
    return {'ok': true, 'skeleton': Map<String, dynamic>.from(skeletonState)};
  }

  @override
  Future<void> applyPhysicsPatch(
    Map<String, dynamic> patch, {
    bool reset = false,
  }) async {
    actions.add(reset ? 'physics:reset' : 'physics:patch');
  }

  @override
  Future<void> applyViewPatch(Map<String, dynamic> patch) async {
    actions.add('view:${patch.keys.join(',')}');
  }

  final Map<String, dynamic> postFxState = {
    'enabled': false,
    'active': false,
    'applyToObs': true,
    'preset': 'none',
    'intensity': 1.0,
    'customShaderPath': '',
    'customShaderLoaded': false,
    'samples': const [],
  };

  @override
  Map<String, dynamic> getPostFxStatusSnapshot() => Map<String, dynamic>.from(postFxState);

  @override
  Future<Map<String, dynamic>> applyPostFxPatch(Map<String, dynamic> body) async {
    postFxState.addAll(body);
    if (body['preset'] == 'none') {
      postFxState['enabled'] = false;
      postFxState['active'] = false;
      postFxState['customShaderPath'] = '';
      postFxState['customShaderLoaded'] = false;
    } else if (body['preset'] is String || body['sample'] is String || body['enabled'] == true) {
      postFxState['enabled'] = true;
      postFxState['active'] = true;
      if (body['sample'] is String) {
        postFxState['customShaderPath'] = 'shaders/samples/${body['sample']}.hlsl';
        postFxState['customShaderLoaded'] = true;
      }
    }
    actions.add('postfx:${body.keys.join(',')}');
    return {'ok': true, 'postFx': getPostFxStatusSnapshot()};
  }

  final Map<String, dynamic> obsState = {
    'spoutEnabled': false,
    'spoutActive': false,
    'spoutSenderName': 'QiTide LangRig Studio',
    'cleanWindowOpen': false,
    'width': 1080,
    'height': 1080,
    'backdrop': 'transparent',
    'pureObsMode': false,
  };

  @override
  Map<String, dynamic> getObsStatusSnapshot() => Map<String, dynamic>.from(obsState);

  @override
  Future<Map<String, dynamic>> applyObsPatch(Map<String, dynamic> body) async {
    obsState.addAll(body);
    if (body['spoutEnabled'] is bool) obsState['spoutActive'] = body['spoutEnabled'];
    actions.add('obs:${body.keys.join(',')}');
    return {'ok': true, 'obs': getObsStatusSnapshot()};
  }

  @override
  Future<Uint8List?> captureObsFramePng({
    int? width,
    int? height,
    String? backdrop,
  }) async {
    // Minimal PNG magic header for test verification
    return Uint8List.fromList([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]);
  }

  @override
  Future<Map<String, dynamic>> handleVtsAction(Map<String, dynamic> body) async {
    actions.add('vts:${body['action']}');
    return {'ok': true};
  }

  @override
  Future<Map<String, dynamic>> renderPosePng(Map<String, dynamic> body) async {
    actions.add('render');
    return {'ok': true, 'path': 'mock_pose.png', 'width': 640, 'height': 800};
  }

  @override
  Future<Map<String, dynamic>> captureUiScreenshot(Map<String, dynamic> body) async {
    actions.add('screenshot');
    return {'ok': true, 'path': 'mock_ui.png', 'width': 1440, 'height': 900};
  }

  @override
  void setSemanticState(String nextState) {
    state = nextState;
  }

  @override
  void recordControlLog(ControlLogEntry entry) {
    logs.add(entry);
  }
}

Future<(int, Map<String, dynamic>)> _httpJson(
  String method,
  String url, [
  Map<String, dynamic>? body,
]) async {
  final client = HttpClient();
  try {
    final uri = Uri.parse(url);
    final req = await client.openUrl(method, uri);
    if (body != null) {
      req.headers.contentType = ContentType.json;
      req.write(jsonEncode(body));
    }
    final res = await req.close();
    final raw = await utf8.decoder.bind(res).join();
    return (res.statusCode, jsonDecode(raw) as Map<String, dynamic>);
  } finally {
    client.close(force: true);
  }
}

void main() {
  test('StudioControlServer serves Agent Driver and LangRig Studio endpoints', () async {
    final delegate = _MockDelegate();
    final server = StudioControlServer(delegate: delegate, preferredPort: 0);
    expect(await server.start(portOverride: 0), isTrue);
    addTearDown(() async => server.stop());

    final base = server.baseUrl;

    final (s1, status) = await _httpJson('GET', '$base/api/agent/status');
    expect(s1, 200);
    expect(status['ok'], isTrue);
    expect(status['activeExpression'], 'default');

    final (s2, _) = await _httpJson('POST', '$base/api/rig/expression', {'id': 'surprised'});
    expect(s2, 200);
    expect(delegate.expression, 'surprised');

    final (s3, _) = await _httpJson('POST', '$base/api/rig/params', {
      'params': {'ParamAngleZ': 18.5, 'ParamMouthTongueOut': 0.75},
    });
    expect(s3, 200);
    expect(delegate.params['ParamAngleZ'], 18.5);
    expect(delegate.params['ParamMouthTongueOut'], 0.75);

    final (s4, patchRes) = await _httpJson('POST', '$base/api/rig/patch', {
      'path': 'kinematics.hair.backGravityRelax',
      'value': 0.85,
      'save': true,
    });
    expect(s4, 200);
    expect(patchRes['ok'], isTrue);
    expect(delegate.actions, contains('patch:kinematics.hair.backGravityRelax=0.85:save=true'));

    final (s5, _) = await _httpJson('POST', '$base/api/rig/ear-twitch', {'side': 'L', 'strength': 1.0});
    final (s6, _) = await _httpJson('POST', '$base/api/rig/tail-wag', {'strength': 0.9});
    expect(s5, 200);
    expect(s6, 200);
    expect(delegate.actions, contains('ear:L:1.0'));
    expect(delegate.actions, contains('tail:0.9'));

    final (s7, renderRes) = await _httpJson('POST', '$base/api/studio/render', {'transparent': true});
    expect(s7, 200);
    expect(renderRes['path'], 'mock_pose.png');

    final (s8, performRes) = await _httpJson('POST', '$base/api/agent/perform', {
      'expression': 'happy',
      'speech': {'text': '你好呀', 'durationSec': 0.4},
      'mode': 'interrupt',
    });
    expect(s8, 200);
    expect(performRes['ok'], isTrue);
    expect(delegate.expression, 'happy');

    final (s9, _) = await _httpJson('POST', '$base/api/agent/interrupt', {'resetState': true});
    expect(s9, 200);
    expect(delegate.state, 'idle');

    // OBS status, config patch, Browser Source HTML, and live PNG frame
    final (s10, obsPatchRes) = await _httpJson('POST', '$base/api/studio/obs', {
      'spoutEnabled': true,
      'backdrop': 'chromaGreen',
      'width': 1920,
      'height': 1080,
    });
    expect(s10, 200);
    expect(obsPatchRes['obs']['spoutActive'], isTrue);
    expect(obsPatchRes['obs']['backdrop'], 'chromaGreen');

    final (s11, obsStatusRes) = await _httpJson('GET', '$base/api/obs/status');
    expect(s11, 200);
    expect(obsStatusRes['browserSourceUrl'], '$base/obs');

    // Post-FX & Custom Shader endpoints
    final (s12, pfxStatus) = await _httpJson('GET', '$base/api/studio/postfx');
    expect(s12, 200);
    expect(pfxStatus['ok'], isTrue);

    // Spine Skeleton & Clip endpoints
    final (s13, skStatus) = await _httpJson('GET', '$base/api/rig/skeleton');
    expect(s13, 200);
    expect(skStatus['skeleton']['hasSkeleton'], isTrue);

    final (s14, skPatch) = await _httpJson('POST', '$base/api/rig/skeleton', {'skin': 'alt'});
    expect(s14, 200);
    expect(skPatch['skeleton']['activeSkin'], 'alt');

    final (s15, clipRes) = await _httpJson('POST', '$base/api/rig/clip', {
      'action': 'play',
      'name': 'wave',
      'loop': true,
    });
    expect(s15, 200);
    expect(clipRes['skeleton']['clipPlaying'], isTrue);
    expect(clipRes['skeleton']['activeClip'], 'wave');
    expect(pfxStatus['postFx']['enabled'], isFalse);

    final (s16, pfxPatch) = await _httpJson('POST', '$base/api/studio/postfx', {
      'sample': '01_hologram_scan',
      'intensity': 0.85,
    });
    expect(s16, 200);
    expect(pfxPatch['ok'], isTrue);
    expect(pfxPatch['postFx']['active'], isTrue);
    expect(pfxPatch['postFx']['customShaderLoaded'], isTrue);

    // Layer blendMode patch via /api/rig/parts
    final (s17, partBlendRes) = await _httpJson('POST', '$base/api/rig/parts', {
      'parts': {
        'neck_shadow': {'visible': true, 'opacity': 0.85, 'blendMode': 'linear_burn'},
        'eye_L_highlight_main': {'blendMode': 'glow'},
      },
    });
    expect(s17, 200);
    expect(partBlendRes['ok'], isTrue);
    expect(delegate.partsState['neck_shadow']?['blendMode'], 'linear_burn');
    expect(delegate.partsState['eye_L_highlight_main']?['blendMode'], 'glow');

    // Multi-format external model import endpoint (.moc3 / .model3.json / Spine / .psd)
    final (s18, importRes) = await _httpJson('POST', '$base/api/rig/import', {
      'path': 'Hiyori.model3.json',
      'backend': 'auto',
      'height': 1328,
    });
    expect(s18, 200);
    expect(importRes['ok'], isTrue);
    expect(importRes['format'], 'moc3');
    expect(importRes['backend'], 'native');
    expect(importRes['loaded'], isTrue);

    // Package current rig to open LangRig v2 (.l2rig ZIP or directory)
    final (s19, exportRes) = await _httpJson('POST', '$base/api/rig/export-l2rig', {
      'outPath': '/tmp/qitide_v2',
      'asDirectory': false,
    });
    expect(s19, 200);
    expect(exportRes['ok'], isTrue);
    expect(exportRes['mode'], 'zip');
    expect(exportRes['partCount'], 83);

    // Local external exporter plugin discovery & execution endpoints
    final (s19b, exportersRes) = await _httpJson('GET', '$base/api/rig/exporters');
    expect(s19b, 200);
    expect(exportersRes['ok'], isTrue);
    expect(exportersRes['count'], 1);
    expect((exportersRes['exporters'] as List).first['id'], 'demo-plugin');

    final (s19c, extExportRes) = await _httpJson('POST', '$base/api/rig/export-external', {
      'pluginId': 'demo-plugin',
      'outPath': '/tmp/demo_export',
      'options': {'quality': 'high'},
    });
    expect(s19c, 200);
    expect(extExportRes['ok'], isTrue);
    expect(extExportRes['pluginId'], 'demo-plugin');
    expect(extExportRes['outPath'], '/tmp/demo_export');

    // Motion playback & stackable expression toggle endpoints
    final (s20, motionRes) = await _httpJson('POST', '$base/api/rig/motion', {
      'action': 'play',
      'id': 'idle_2',
      'loop': true,
    });
    expect(s20, 200);
    expect(motionRes['ok'], isTrue);
    expect(motionRes['motion']['activeMotion'], 'idle_2');
    expect(motionRes['motion']['playing'], isTrue);

    final (s21, toggleExprRes) = await _httpJson('POST', '$base/api/rig/expression', {
      'id': 'eyeslove',
      'toggle': true,
    });
    expect(s21, 200);
    expect(toggleExprRes['ok'], isTrue);
    expect(toggleExprRes['toggle'], isTrue);
    expect(delegate.actions, contains('toggle-expr:eyeslove'));

    final client = HttpClient();
    try {
      final htmlReq = await client.getUrl(Uri.parse('$base/obs?fps=30'));
      final htmlRes = await htmlReq.close();
      final htmlBody = await utf8.decoder.bind(htmlRes).join();
      expect(htmlRes.statusCode, 200);
      expect(htmlBody, contains('QiTide OBS Browser Source'));

      final pngReq = await client.getUrl(Uri.parse('$base/api/obs/frame.png'));
      final pngRes = await pngReq.close();
      final pngBytes = await pngRes.fold<List<int>>([], (a, b) => a..addAll(b));
      expect(pngRes.statusCode, 200);
      expect(pngBytes.take(4).toList(), [0x89, 0x50, 0x4E, 0x47]);
    } finally {
      client.close(force: true);
    }

    expect(delegate.logs.length, greaterThanOrEqualTo(11));
  });
}
