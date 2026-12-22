import 'dart:async';
import 'dart:collection';
import 'dart:convert';
import 'dart:io';
import 'dart:math' as math;
import 'dart:typed_data';

import '../models/studio_models.dart';

/// Delegate interface implemented by [StudioController] so the embedded
/// loopback HTTP control server (MCP & CLI bridge) can be unit-tested cleanly.
abstract class StudioControlDelegate {
  Map<String, dynamic> getControlStatusSnapshot();
  Future<Map<String, dynamic>> getRigManifest();
  Future<Map<String, dynamic>> patchRigDotPath(
    String path,
    Object? value, {
    bool save = false,
  });
  Future<Map<String, dynamic>> reloadRig();
  Future<Map<String, dynamic>> loadRigPath(String path);
  Future<Map<String, dynamic>> importExternalModel(Map<String, dynamic> body);
  Future<Map<String, dynamic>> exportToInochi(Map<String, dynamic> body);
  Future<List<Map<String, dynamic>>> listExternalExporters();
  Future<Map<String, dynamic>> exportToExternal(Map<String, dynamic> body);
  Future<Map<String, dynamic>> saveRig();
  Future<void> applyParamsPatch(
    Map<String, double> patch, {
    bool resetOthers = false,
  });
  Future<void> setExpressionById(String id);
  Future<void> toggleExpressionById(String id);
  Future<Map<String, dynamic>> controlMotion(Map<String, dynamic> body);
  Future<void> triggerEarTwitch(String side, {double strength = 1.0});
  Future<void> triggerTailWag({double strength = 1.0});
  Future<void> applyPartsPatch(Map<String, Map<String, dynamic>> parts);
  Future<Map<String, dynamic>> getSkeletonStatus();
  Future<Map<String, dynamic>> applySkeletonPatch(Map<String, dynamic> body);
  Future<Map<String, dynamic>> controlSkeletonClip(Map<String, dynamic> body);
  Future<void> applyPhysicsPatch(
    Map<String, dynamic> patch, {
    bool reset = false,
  });
  Future<void> applyViewPatch(Map<String, dynamic> patch);
  Future<Map<String, dynamic>> applyPostFxPatch(Map<String, dynamic> body);
  Map<String, dynamic> getPostFxStatusSnapshot();
  Future<Map<String, dynamic>> applyObsPatch(Map<String, dynamic> body);
  Map<String, dynamic> getObsStatusSnapshot();
  Future<Uint8List?> captureObsFramePng({
    int? width,
    int? height,
    String? backdrop,
  });
  Future<Map<String, dynamic>> handleVtsAction(Map<String, dynamic> body);
  Future<Map<String, dynamic>> renderPosePng(Map<String, dynamic> body);
  Future<Map<String, dynamic>> captureUiScreenshot(Map<String, dynamic> body);
  void setSemanticState(String state);
  void recordControlLog(ControlLogEntry entry);
}

class _Keyframe {
  const _Keyframe(this.t, this.ease, this.params);
  final double t;
  final String ease;
  final Map<String, double> params;
}

class _PerformanceClip {
  _PerformanceClip({
    required this.requestId,
    required this.durationSec,
    this.expression,
    this.props = const {},
    this.keyframes = const [],
    this.speechText = '',
  });

  final String requestId;
  final double durationSec;
  final String? expression;
  final Map<String, bool> props;
  final List<_Keyframe> keyframes;
  final String speechText;
}

/// Strictly loopback (`127.0.0.1`) HTTP control server built directly into the
/// Flutter desktop Studio process.
///
/// Serves both:
/// 1. Standard LangCore Agent Driver routes (`/api/agent/status`,
///    `/api/agent/state`, `/api/agent/perform`, `/api/agent/interrupt`) with a
///    built-in 60Hz keyframe + vowel lip-sync timeline runner.
/// 2. Native LangRig v1 Studio control routes (`/api/rig/*`, `/api/studio/*`)
///    used by MCP tools and `l2rig-cli.mjs studio ...`.
class StudioControlServer {
  StudioControlServer({
    required this.delegate,
    this.preferredPort = 17355,
  });

  final StudioControlDelegate delegate;
  final int preferredPort;

  HttpServer? _server;
  int _boundPort = 0;
  String? _lastError;

  final Queue<_PerformanceClip> _clipQueue = Queue<_PerformanceClip>();
  _PerformanceClip? _activeClip;
  DateTime? _clipStartedAt;
  Timer? _timelineTimer;

  bool get isRunning => _server != null;
  int get port => _boundPort;
  String get baseUrl =>
      _boundPort > 0 ? 'http://127.0.0.1:$_boundPort' : 'http://127.0.0.1:$preferredPort';
  String? get lastError => _lastError;
  int get queuedClips => _clipQueue.length + (_activeClip != null ? 1 : 0);

  Future<bool> start({int? portOverride}) async {
    if (_server != null) return true;
    final targetPort = portOverride ?? preferredPort;
    try {
      _server = await HttpServer.bind(
        InternetAddress.loopbackIPv4,
        targetPort,
        shared: false,
      );
      _boundPort = _server!.port;
      _lastError = null;
      _server!.listen(_handleHttpRequest, onError: (Object err) {
        _lastError = err.toString();
      });
      return true;
    } on SocketException catch (err) {
      // If preferred port is busy, fall back to an ephemeral loopback port when
      // caller did not explicitly override it.
      if (portOverride == null && targetPort != 0) {
        try {
          _server = await HttpServer.bind(InternetAddress.loopbackIPv4, 0);
          _boundPort = _server!.port;
          _lastError = null;
          _server!.listen(_handleHttpRequest);
          return true;
        } catch (fallbackErr) {
          _lastError = fallbackErr.toString();
          return false;
        }
      }
      _lastError = err.toString();
      return false;
    }
  }

  Future<void> stop() async {
    _interruptTimeline(resetState: false);
    final srv = _server;
    _server = null;
    _boundPort = 0;
    if (srv != null) {
      await srv.close(force: true);
    }
  }

  Future<void> _handleHttpRequest(HttpRequest req) async {
    final method = req.method.toUpperCase();
    final path = req.uri.path;

    // Loopback-only guard
    final remote = req.connectionInfo?.remoteAddress;
    if (remote != null && !remote.isLoopback) {
      await _sendJson(req, 403, {'ok': false, 'error': 'LOOPBACK_ONLY'});
      return;
    }

    if (method == 'OPTIONS') {
      req.response.statusCode = 204;
      _setCorsHeaders(req.response);
      await req.response.close();
      return;
    }

    // --- OBS Browser Source HTML & Live Transparent PNG Stream (no JSON log spam) ---
    if (method == 'GET' && (path == '/obs' || path == '/obs/')) {
      final fpsParam = int.tryParse(req.uri.queryParameters['fps'] ?? '') ?? 30;
      final fps = fpsParam.clamp(1, 60);
      final wParam = int.tryParse(req.uri.queryParameters['width'] ?? '');
      final hParam = int.tryParse(req.uri.queryParameters['height'] ?? '');
      final bgParam = req.uri.queryParameters['backdrop'] ?? '';
      await _sendHtml(
        req,
        _buildObsBrowserSourceHtml(
          fps: fps,
          width: wParam,
          height: hParam,
          backdrop: bgParam,
        ),
      );
      return;
    }

    if (method == 'GET' && path == '/api/obs/frame.png') {
      final w = int.tryParse(req.uri.queryParameters['width'] ?? '');
      final h = int.tryParse(req.uri.queryParameters['height'] ?? '');
      final bg = req.uri.queryParameters['backdrop'];
      final png = await delegate.captureObsFramePng(
        width: w,
        height: h,
        backdrop: bg,
      );
      if (png == null || png.isEmpty) {
        await _sendJson(req, 503, {'ok': false, 'error': 'FRAME_UNAVAILABLE'});
        return;
      }
      final res = req.response;
      res.statusCode = 200;
      _setCorsHeaders(res);
      res.headers.contentType = ContentType('image', 'png');
      res.headers.set('Cache-Control', 'no-store, no-cache, must-revalidate');
      res.add(png);
      await res.close();
      return;
    }

    Map<String, dynamic> body = const {};
    if (method == 'POST' || method == 'PUT' || method == 'PATCH') {
      try {
        final raw = await utf8.decoder.bind(req).join();
        if (raw.trim().isNotEmpty) {
          final parsed = jsonDecode(raw);
          if (parsed is Map<String, dynamic>) {
            body = parsed;
          }
        }
      } catch (_) {
        await _sendJson(req, 400, {'ok': false, 'error': 'INVALID_JSON'});
        return;
      }
    }

    int statusCode = 200;
    Map<String, dynamic> responseBody = {'ok': true};
    String summary = '';

    try {
      // --- Legacy Agent Driver compatible endpoints ---
      if (method == 'GET' &&
          (path == '/api/agent/status' || path == '/api/studio/status' || path == '/health')) {
        final snap = delegate.getControlStatusSnapshot();
        responseBody = {
          'ok': true,
          'controlUrl': baseUrl,
          'queuedClips': queuedClips,
          ...snap,
        };
        summary = 'status';
      } else if (method == 'POST' && path == '/api/agent/state') {
        if (body['state'] is String) {
          delegate.setSemanticState(body['state'] as String);
        }
        if (body['expression'] is String) {
          await delegate.setExpressionById(body['expression'] as String);
        }
        if (body['props'] is Map) {
          final partPatch = <String, Map<String, dynamic>>{};
          (body['props'] as Map).forEach((k, v) {
            partPatch[k.toString()] = {'visible': v == true, 'opacity': 1.0};
          });
          await delegate.applyPartsPatch(partPatch);
        }
        if (body['params'] is Map) {
          await delegate.applyParamsPatch(_extractNumericMap(body['params'] as Map));
        }
        responseBody = {'ok': true, 'applied': true};
        summary = 'state=${body['state'] ?? '-'} expr=${body['expression'] ?? '-'}';
      } else if (method == 'POST' && path == '/api/agent/perform') {
        final mode = (body['mode'] ?? 'queue').toString();
        final reqId = (body['requestId'] ??
                'clip_${DateTime.now().millisecondsSinceEpoch}')
            .toString();
        final speech = body['speech'] is Map ? body['speech'] as Map : null;
        final speechText = speech?['text']?.toString() ?? '';
        final double rawDur = (body['durationSec'] as num?)?.toDouble() ??
            (speech?['durationSec'] as num?)?.toDouble() ??
            (speechText.isNotEmpty
                ? (speechText.length * 0.12).clamp(1.2, 8.0)
                : 2.0);
        final kfList = <_Keyframe>[];
        if (body['keyframes'] is List) {
          for (final item in body['keyframes'] as List) {
            if (item is Map && item['params'] is Map) {
              kfList.add(_Keyframe(
                (item['t'] as num?)?.toDouble() ?? 0.0,
                (item['ease'] ?? 'easeInOut').toString(),
                _extractNumericMap(item['params'] as Map),
              ));
            }
          }
          kfList.sort((a, b) => a.t.compareTo(b.t));
        }
        final props = <String, bool>{};
        if (body['props'] is Map) {
          (body['props'] as Map).forEach((k, v) {
            props[k.toString()] = v == true;
          });
        }
        final clip = _PerformanceClip(
          requestId: reqId,
          durationSec: rawDur.clamp(0.15, 60.0),
          expression: body['expression']?.toString(),
          props: props,
          keyframes: kfList,
          speechText: speechText,
        );
        if (mode == 'interrupt') {
          _interruptTimeline(resetState: false);
        }
        _enqueueClip(clip);
        responseBody = {
          'ok': true,
          'requestId': reqId,
          'mode': mode,
          'durationSec': clip.durationSec,
          'queuedClips': queuedClips,
        };
        summary = 'perform(${clip.expression ?? 'clip'}, ${clip.durationSec.toStringAsFixed(1)}s)';
      } else if (method == 'POST' && path == '/api/agent/interrupt') {
        _interruptTimeline(resetState: body['resetState'] != false);
        responseBody = {'ok': true, 'interrupted': true};
        summary = 'interrupt';
      }
      // --- Native LangRig v1 & Studio Control endpoints ---
      else if (method == 'GET' && path == '/api/rig') {
        final rig = await delegate.getRigManifest();
        responseBody = {'ok': true, 'rig': rig};
        summary = 'get rig manifest';
      } else if (method == 'POST' && path == '/api/rig/patch') {
        final dotPath = (body['path'] ?? '').toString();
        if (dotPath.isEmpty) {
          statusCode = 400;
          responseBody = {'ok': false, 'error': 'MISSING_PATH'};
        } else {
          responseBody = await delegate.patchRigDotPath(
            dotPath,
            body['value'],
            save: body['save'] == true,
          );
          if (responseBody['ok'] != true) statusCode = 400;
        }
        summary = 'patch $dotPath=${body['value']}';
      } else if (method == 'POST' && path == '/api/rig/reload') {
        responseBody = await delegate.reloadRig();
        if (responseBody['ok'] != true) statusCode = 500;
        summary = 'reload rig';
      } else if (method == 'POST' && path == '/api/rig/load') {
        final p = (body['path'] ?? '').toString();
        responseBody = await delegate.loadRigPath(p);
        if (responseBody['ok'] != true) statusCode = 400;
        summary = 'load $p';
      } else if (method == 'POST' && path == '/api/rig/import') {
        responseBody = await delegate.importExternalModel(body);
        if (responseBody['ok'] != true) statusCode = 400;
        summary = 'import ${body['path'] ?? body['inputPath'] ?? ''}';
      } else if (method == 'POST' && path == '/api/rig/export-inochi') {
        responseBody = await delegate.exportToInochi(body);
        if (responseBody['ok'] != true) statusCode = 400;
        summary = 'export inochi -> ${responseBody['outPath'] ?? body['outPath'] ?? ''}';
      } else if (method == 'GET' && path == '/api/rig/exporters') {
        final exporters = await delegate.listExternalExporters();
        responseBody = {'ok': true, 'count': exporters.length, 'exporters': exporters};
        summary = 'exporters (${exporters.length})';
      } else if (method == 'POST' && path == '/api/rig/export-external') {
        responseBody = await delegate.exportToExternal(body);
        if (responseBody['ok'] != true) statusCode = 400;
        summary = 'export external(${body['pluginId'] ?? ''}) -> ${responseBody['outPath'] ?? ''}';
      } else if (method == 'POST' && path == '/api/rig/save') {
        responseBody = await delegate.saveRig();
        if (responseBody['ok'] != true) statusCode = 500;
        summary = 'save rig';
      } else if (method == 'POST' && path == '/api/rig/params') {
        final params = body['params'] is Map
            ? _extractNumericMap(body['params'] as Map)
            : _extractNumericMap(body);
        await delegate.applyParamsPatch(
          params,
          resetOthers: body['resetOthers'] == true,
        );
        responseBody = {'ok': true, 'count': params.length};
        summary = 'params (${params.length})';
      } else if (method == 'POST' && path == '/api/rig/expression') {
        final id = (body['id'] ?? 'default').toString();
        if (body['toggle'] == true) {
          await delegate.toggleExpressionById(id);
        } else {
          await delegate.setExpressionById(id);
        }
        responseBody = {'ok': true, 'id': id, 'toggle': body['toggle'] == true};
        summary = body['toggle'] == true ? 'toggle-expr=$id' : 'expr=$id';
      } else if (method == 'POST' && path == '/api/rig/motion') {
        responseBody = await delegate.controlMotion(body);
        if (responseBody['ok'] != true) statusCode = 400;
        summary = 'motion ${body['action'] ?? (body['id'] ?? 'control')}';
      } else if (method == 'POST' && path == '/api/rig/ear-twitch') {
        final side = (body['side'] ?? 'both').toString();
        final strength = (body['strength'] as num?)?.toDouble() ?? 1.0;
        await delegate.triggerEarTwitch(side, strength: strength);
        responseBody = {'ok': true, 'side': side, 'strength': strength};
        summary = 'ear-twitch($side)';
      } else if (method == 'POST' && path == '/api/rig/tail-wag') {
        final strength = (body['strength'] as num?)?.toDouble() ?? 1.0;
        await delegate.triggerTailWag(strength: strength);
        responseBody = {'ok': true, 'strength': strength};
        summary = 'tail-wag';
      } else if (method == 'POST' && path == '/api/rig/parts') {
        final parts = <String, Map<String, dynamic>>{};
        final rawParts = body['parts'] is Map ? body['parts'] as Map : body;
        rawParts.forEach((k, v) {
          if (v is Map) {
            parts[k.toString()] = {
              if (v.containsKey('visible')) 'visible': v['visible'] == true,
              if (v['opacity'] is num) 'opacity': (v['opacity'] as num).toDouble(),
              if (v['blendMode'] is String) 'blendMode': v['blendMode'] as String,
            };
          } else if (v is bool) {
            parts[k.toString()] = {'visible': v};
          }
        });
        await delegate.applyPartsPatch(parts);
        responseBody = {'ok': true, 'count': parts.length};
        summary = 'parts (${parts.length})';
      } else if (method == 'GET' && path == '/api/rig/skeleton') {
        final sk = await delegate.getSkeletonStatus();
        responseBody = {'ok': true, 'skeleton': sk};
        summary = 'skeleton status';
      } else if (method == 'POST' && path == '/api/rig/skeleton') {
        responseBody = await delegate.applySkeletonPatch(body);
        if (responseBody['ok'] != true) statusCode = 400;
        summary = 'skeleton patch';
      } else if (method == 'POST' && path == '/api/rig/clip') {
        responseBody = await delegate.controlSkeletonClip(body);
        if (responseBody['ok'] != true) statusCode = 400;
        summary = 'clip ${body['action'] ?? (body['name'] ?? 'control')}';
      } else if (method == 'POST' && path == '/api/rig/physics') {
        await delegate.applyPhysicsPatch(
          body,
          reset: body['reset'] == true,
        );
        responseBody = {'ok': true};
        summary = body['reset'] == true ? 'physics reset' : 'physics update';
      } else if (method == 'POST' && path == '/api/studio/view') {
        await delegate.applyViewPatch(body);
        responseBody = {'ok': true};
        summary = 'view update';
      } else if (method == 'GET' && path == '/api/studio/postfx') {
        responseBody = {
          'ok': true,
          'postFx': delegate.getPostFxStatusSnapshot(),
        };
        summary = 'postfx status';
      } else if (method == 'POST' && path == '/api/studio/postfx') {
        responseBody = await delegate.applyPostFxPatch(body);
        if (responseBody['ok'] != true) statusCode = 400;
        summary = 'postfx ${body['sample'] ?? body['preset'] ?? 'update'}';
      } else if (method == 'GET' && path == '/api/obs/status') {
        responseBody = {
          'ok': true,
          'browserSourceUrl': '$baseUrl/obs',
          'obs': delegate.getObsStatusSnapshot(),
        };
        summary = 'obs status';
      } else if (method == 'POST' && path == '/api/studio/obs') {
        responseBody = await delegate.applyObsPatch(body);
        summary = 'obs update';
      } else if (method == 'POST' && path == '/api/studio/vts') {
        responseBody = await delegate.handleVtsAction(body);
        summary = 'vts ${body['action'] ?? 'config'}';
      } else if (method == 'POST' && path == '/api/studio/render') {
        responseBody = await delegate.renderPosePng(body);
        if (responseBody['ok'] != true) statusCode = 500;
        summary = 'render png -> ${responseBody['path'] ?? 'err'}';
      } else if (method == 'POST' && path == '/api/studio/screenshot') {
        responseBody = await delegate.captureUiScreenshot(body);
        if (responseBody['ok'] != true) statusCode = 500;
        summary = 'ui screenshot -> ${responseBody['path'] ?? 'err'}';
      } else {
        statusCode = 404;
        responseBody = {'ok': false, 'error': 'NOT_FOUND', 'path': path};
        summary = '404';
      }
    } catch (err) {
      statusCode = 500;
      responseBody = {'ok': false, 'error': err.toString()};
      summary = 'error: $err';
    }

    delegate.recordControlLog(ControlLogEntry(
      timestamp: DateTime.now(),
      method: method,
      path: path,
      statusCode: statusCode,
      summary: summary,
    ));
    await _sendJson(req, statusCode, responseBody);
  }

  void _enqueueClip(_PerformanceClip clip) {
    _clipQueue.addLast(clip);
    if (_activeClip == null) {
      _startNextClip();
    }
  }

  void _startNextClip() {
    if (_clipQueue.isEmpty) {
      _activeClip = null;
      _clipStartedAt = null;
      _timelineTimer?.cancel();
      _timelineTimer = null;
      delegate.setSemanticState('idle');
      unawaited(delegate.applyParamsPatch({'ParamMouthOpenY': 0.0}));
      return;
    }
    final next = _clipQueue.removeFirst();
    _activeClip = next;
    _clipStartedAt = DateTime.now();
    delegate.setSemanticState(
      next.speechText.isNotEmpty ? 'speaking' : 'working',
    );
    if (next.expression != null && next.expression!.isNotEmpty) {
      unawaited(delegate.setExpressionById(next.expression!));
    }
    if (next.props.isNotEmpty) {
      final partPatch = <String, Map<String, dynamic>>{};
      next.props.forEach((k, v) {
        partPatch[k] = {'visible': v, 'opacity': 1.0};
      });
      unawaited(delegate.applyPartsPatch(partPatch));
    }
    _timelineTimer?.cancel();
    _timelineTimer = Timer.periodic(
      const Duration(milliseconds: 16),
      (_) => _stepTimeline(),
    );
  }

  void _stepTimeline() {
    final clip = _activeClip;
    final started = _clipStartedAt;
    if (clip == null || started == null) return;
    final elapsed =
        DateTime.now().difference(started).inMilliseconds / 1000.0;
    if (elapsed >= clip.durationSec) {
      _startNextClip();
      return;
    }

    final frameParams = <String, double>{};
    if (clip.keyframes.isNotEmpty) {
      _Keyframe prev = clip.keyframes.first;
      _Keyframe next = clip.keyframes.last;
      for (int i = 0; i < clip.keyframes.length; i++) {
        if (clip.keyframes[i].t <= elapsed) prev = clip.keyframes[i];
        if (clip.keyframes[i].t >= elapsed) {
          next = clip.keyframes[i];
          break;
        }
      }
      final span = (next.t - prev.t).abs();
      double alpha = span < 1e-4 ? 1.0 : ((elapsed - prev.t) / span).clamp(0.0, 1.0);
      alpha = _applyEase(next.ease, alpha);
      final keys = <String>{...prev.params.keys, ...next.params.keys};
      for (final k in keys) {
        final a = prev.params[k] ?? next.params[k] ?? 0.0;
        final b = next.params[k] ?? prev.params[k] ?? 0.0;
        frameParams[k] = a + (b - a) * alpha;
      }
    }

    // Synthesize smooth syllabic vowel lip-sync when speech text is provided.
    if (clip.speechText.isNotEmpty) {
      final progress = (elapsed / clip.durationSec).clamp(0.0, 1.0);
      final idx = (progress * clip.speechText.length)
          .floor()
          .clamp(0, clip.speechText.length - 1);
      final code = clip.speechText.codeUnitAt(idx);
      final syllableWave = 0.5 - 0.5 * math.cos(elapsed * 22.0);
      final openAmp = (0.28 + 0.55 * syllableWave) *
          (1.0 - (progress > 0.92 ? (progress - 0.92) / 0.08 : 0.0));
      frameParams['ParamMouthOpenY'] = openAmp.clamp(0.0, 0.92);
      frameParams['ParamMouthForm'] = ((code % 5) - 2) * 0.18 + 0.25;
      frameParams['ParamMouthFunnel'] = (code % 3 == 0) ? 0.45 * syllableWave : 0.08;
    }

    if (frameParams.isNotEmpty) {
      unawaited(delegate.applyParamsPatch(frameParams));
    }
  }

  void _interruptTimeline({required bool resetState}) {
    _clipQueue.clear();
    _activeClip = null;
    _clipStartedAt = null;
    _timelineTimer?.cancel();
    _timelineTimer = null;
    if (resetState) {
      delegate.setSemanticState('idle');
      unawaited(delegate.applyParamsPatch({'ParamMouthOpenY': 0.0}));
    }
  }

  double _applyEase(String ease, double t) {
    switch (ease) {
      case 'linear':
        return t;
      case 'easeIn':
        return t * t;
      case 'easeOut':
        return 1.0 - (1.0 - t) * (1.0 - t);
      case 'easeInOut':
      default:
        return t * t * (3.0 - 2.0 * t);
    }
  }

  Map<String, double> _extractNumericMap(Map raw) {
    final out = <String, double>{};
    raw.forEach((k, v) {
      if (v is num && v.isFinite) {
        out[k.toString()] = v.toDouble();
      }
    });
    return out;
  }

  void _setCorsHeaders(HttpResponse res) {
    res.headers.set('Access-Control-Allow-Origin', 'http://127.0.0.1');
    res.headers.set('Access-Control-Allow-Methods', 'GET, POST, OPTIONS');
    res.headers.set('Access-Control-Allow-Headers', 'Content-Type');
  }

  Future<void> _sendHtml(HttpRequest req, String html) async {
    final res = req.response;
    res.statusCode = 200;
    _setCorsHeaders(res);
    res.headers.contentType = ContentType.html;
    res.headers.set('Cache-Control', 'no-store');
    res.write(html);
    await res.close();
  }

  String _buildObsBrowserSourceHtml({
    required int fps,
    int? width,
    int? height,
    String backdrop = '',
  }) {
    final q = <String>[];
    if (width != null && width >= 64) q.add('width=${width.clamp(64, 2560)}');
    if (height != null && height >= 64) q.add('height=${height.clamp(64, 2560)}');
    if (backdrop.isNotEmpty) q.add('backdrop=${Uri.encodeQueryComponent(backdrop)}');
    final querySuffix = q.isEmpty ? '' : '&${q.join('&')}';
    final intervalMs = (1000 / fps).round().clamp(16, 1000);
    return '''<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8" />
<title>QiTide OBS Browser Source</title>
<style>
  html, body {
    margin: 0; padding: 0; width: 100%; height: 100%;
    overflow: hidden; background: transparent !important;
  }
  canvas {
    display: block; width: 100vw; height: 100vh;
    object-fit: contain; background: transparent;
  }
</style>
</head>
<body>
<canvas id="stage"></canvas>
<script>
(() => {
  const canvas = document.getElementById('stage');
  const ctx = canvas.getContext('2d', { alpha: true });
  let busy = false;
  let seq = 0;
  async function pull() {
    if (busy) return;
    busy = true;
    try {
      const resp = await fetch('/api/obs/frame.png?t=' + (++seq) + '$querySuffix', { cache: 'no-store' });
      if (resp.ok) {
        const blob = await resp.blob();
        const bmp = await createImageBitmap(blob);
        if (canvas.width !== bmp.width || canvas.height !== bmp.height) {
          canvas.width = bmp.width;
          canvas.height = bmp.height;
        }
        ctx.clearRect(0, 0, canvas.width, canvas.height);
        ctx.drawImage(bmp, 0, 0);
        bmp.close();
      }
    } catch (_) {}
    busy = false;
  }
  pull();
  setInterval(pull, $intervalMs);
})();
</script>
</body>
</html>''';
  }

  Future<void> _sendJson(
    HttpRequest req,
    int statusCode,
    Map<String, dynamic> data,
  ) async {
    final res = req.response;
    res.statusCode = statusCode;
    _setCorsHeaders(res);
    res.headers.contentType = ContentType.json;
    res.write(jsonEncode(data));
    await res.close();
  }
}
