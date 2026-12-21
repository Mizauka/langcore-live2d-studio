import 'dart:convert';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

typedef StatusEventCallback = void Function(Map<String, dynamic> status);
typedef HotkeyEventCallback = void Function(int hotkey);

/// Dart wrapper over our pure C++20 Direct3D 11 LangRigEngine + VtsUdpTracker
/// registered on MethodChannel("qitide/langrig").
class LangRigBridge {
  LangRigBridge({MethodChannel? channel})
      : _channel = channel ?? const MethodChannel('qitide/langrig');

  final MethodChannel _channel;
  StatusEventCallback? onStatus;
  StatusEventCallback? onHotReload;
  HotkeyEventCallback? onVtsHotkey;
  bool _bound = false;

  void attachListeners({
    StatusEventCallback? onStatus,
    StatusEventCallback? onHotReload,
    HotkeyEventCallback? onVtsHotkey,
  }) {
    this.onStatus = onStatus;
    this.onHotReload = onHotReload;
    this.onVtsHotkey = onVtsHotkey;
    if (_bound) return;
    _bound = true;
    _channel.setMethodCallHandler((call) async {
      if (call.method == 'onStatus' && call.arguments is String) {
        final decoded = _tryDecodeMap(call.arguments as String);
        if (decoded != null) this.onStatus?.call(decoded);
      } else if (call.method == 'onHotReload' && call.arguments is String) {
        final decoded = _tryDecodeMap(call.arguments as String);
        if (decoded != null) this.onHotReload?.call(decoded);
      } else if (call.method == 'onVtsHotkey' && call.arguments is int) {
        this.onVtsHotkey?.call(call.arguments as int);
      }
    });
  }

  Future<int?> initTexture({required int width, required int height}) async {
    try {
      final res = await _channel.invokeMethod<dynamic>('initTexture', {
        'width': width,
        'height': height,
      });
      if (res is int) return res;
      return null;
    } on MissingPluginException {
      return null;
    } catch (err) {
      debugPrint('[LangRigBridge] initTexture failed: $err');
      return null;
    }
  }

  Future<void> resizeTexture({required int width, required int height}) async {
    await _safeInvoke('resizeTexture', {'width': width, 'height': height});
  }

  Future<void> setStageViewport({
    required int x,
    required int y,
    required int width,
    required int height,
    required bool visible,
    required bool darkTheme,
  }) async {
    await _safeInvoke('setStageViewport', {
      'x': x,
      'y': y,
      'width': width,
      'height': height,
      'visible': visible,
      'darkTheme': darkTheme,
    });
  }

  Future<Map<String, dynamic>> getStatus() async {
    final raw = await _safeInvokeString('getStatus');
    return _tryDecodeMap(raw) ?? const {};
  }

  Future<Map<String, dynamic>> getRigJson() async {
    final raw = await _safeInvokeString('getRigJson');
    return _tryDecodeMap(raw) ?? const {};
  }

  Future<Map<String, dynamic>> loadModel(String path) async {
    final raw = await _safeInvokeString('loadModel', {'path': path});
    return _tryDecodeMap(raw) ?? {'ok': false, 'error': 'UNAVAILABLE'};
  }

  Future<Map<String, dynamic>> openModelDialog() async {
    final raw = await _safeInvokeString('openModelDialog');
    return _tryDecodeMap(raw) ?? {'ok': false, 'cancelled': true};
  }

  Future<Map<String, dynamic>> pickModelFile({String? title}) async {
    final raw = await _safeInvokeString('pickModelFile', {
      if (title != null && title.isNotEmpty) 'title': title,
    });
    return _tryDecodeMap(raw) ?? {'ok': false, 'cancelled': true};
  }

  Future<Map<String, dynamic>> pickDirectory({String? title}) async {
    final raw = await _safeInvokeString('pickDirectory', {
      if (title != null && title.isNotEmpty) 'title': title,
    });
    return _tryDecodeMap(raw) ?? {'ok': false, 'cancelled': true};
  }

  Future<bool> openInExplorer(String path) async {
    try {
      final res = await _channel.invokeMethod<dynamic>('openInExplorer', {'path': path});
      return res == true;
    } on MissingPluginException {
      return false;
    } catch (_) {
      return false;
    }
  }

  Future<Map<String, dynamic>> reloadModel() async {
    final raw = await _safeInvokeString('reloadModel');
    return _tryDecodeMap(raw) ?? {'ok': false, 'error': 'UNAVAILABLE'};
  }

  Future<Map<String, dynamic>> rebuildPartsCache() async {
    final raw = await _safeInvokeString('rebuildPartsCache');
    return _tryDecodeMap(raw) ?? {'ok': false, 'error': 'UNAVAILABLE'};
  }

  Future<Map<String, dynamic>> saveRig() async {
    final raw = await _safeInvokeString('saveRig');
    return _tryDecodeMap(raw) ?? {'ok': false, 'error': 'UNAVAILABLE'};
  }

  Future<Map<String, dynamic>> patchRig({
    required String path,
    required Object? value,
    bool save = false,
  }) async {
    final raw = await _safeInvokeString('patchRig', {
      'path': path,
      'valueJson': jsonEncode(value),
      'save': save,
    });
    return _tryDecodeMap(raw) ?? {'ok': false, 'error': 'UNAVAILABLE'};
  }

  Future<void> setGazeParams({
    required double angleX,
    required double angleY,
    required double eyeBallX,
    required double eyeBallY,
  }) async {
    await _safeInvoke('setGazeParams', {
      'angleX': angleX,
      'angleY': angleY,
      'eyeBallX': eyeBallX,
      'eyeBallY': eyeBallY,
    });
  }

  Future<void> setParams(
    Map<String, double> params, {
    bool resetOthers = false,
  }) async {
    await _safeInvoke('setParams', {
      'paramsJson': jsonEncode(params),
      'resetOthers': resetOthers,
    });
  }

  Future<void> setExpression(String id) async {
    await _safeInvoke('setExpression', {'id': id});
  }

  Future<Map<String, dynamic>> toggleExpression(String id) async {
    final raw = await _safeInvokeString('toggleExpression', {'id': id});
    return _tryDecodeMap(raw) ?? const {};
  }

  Future<Map<String, dynamic>> controlMotion(Map<String, dynamic> cmd) async {
    final raw = await _safeInvokeString('controlMotion', {
      'motionJson': jsonEncode(cmd),
    });
    return _tryDecodeMap(raw) ?? {'ok': false, 'error': 'UNAVAILABLE'};
  }

  Future<void> triggerEarTwitch(String side, {double strength = 1.0}) async {
    await _safeInvoke('triggerEarTwitch', {
      'side': side,
      'strength': strength,
    });
  }

  Future<void> triggerTailWag({double strength = 1.0}) async {
    await _safeInvoke('triggerTailWag', {'strength': strength});
  }

  Future<void> setParts(Map<String, Map<String, dynamic>> parts) async {
    await _safeInvoke('setParts', {'partsJson': jsonEncode(parts)});
  }

  Future<void> setPhysicsConfig(Map<String, dynamic> config) async {
    await _safeInvoke('setPhysicsConfig', {'configJson': jsonEncode(config)});
  }

  Future<void> resetPhysics() async {
    await _safeInvoke('resetPhysics');
  }

  Future<void> setViewConfig(Map<String, dynamic> view) async {
    await _safeInvoke('setViewConfig', {'viewJson': jsonEncode(view)});
  }

  Future<int?> setTargetFps(int fps) async {
    try {
      final res = await _channel.invokeMethod<dynamic>('setTargetFps', {'fps': fps});
      if (res is int) return res;
      return fps;
    } on MissingPluginException {
      return fps;
    } catch (err) {
      debugPrint('[LangRigBridge] setTargetFps error: $err');
      return null;
    }
  }

  Future<Map<String, dynamic>> setObsConfig(Map<String, dynamic> config) async {
    final raw = await _safeInvokeString('setObsConfig', {
      'configJson': jsonEncode(config),
    });
    return _tryDecodeMap(raw) ?? {'ok': true, 'obs': config};
  }

  Future<Map<String, dynamic>> getPostFxStatus() async {
    final raw = await _safeInvokeString('getPostFxStatus');
    return _tryDecodeMap(raw) ?? const {};
  }

  Future<Map<String, dynamic>> getSkeleton() async {
    final raw = await _safeInvokeString('getSkeleton');
    return _tryDecodeMap(raw) ?? const {'hasSkeleton': false};
  }

  Future<Map<String, dynamic>> patchSkeleton(Map<String, dynamic> patch) async {
    final raw = await _safeInvokeString('patchSkeleton', {
      'patchJson': jsonEncode(patch),
    });
    return _tryDecodeMap(raw) ?? {'ok': false, 'error': 'UNAVAILABLE'};
  }

  Future<Map<String, dynamic>> controlClip(Map<String, dynamic> clip) async {
    final raw = await _safeInvokeString('controlClip', {
      'clipJson': jsonEncode(clip),
    });
    return _tryDecodeMap(raw) ?? {'ok': false, 'error': 'UNAVAILABLE'};
  }

  Future<Map<String, dynamic>> setPostFxConfig(Map<String, dynamic> config) async {
    final raw = await _safeInvokeString('setPostFxConfig', {
      'configJson': jsonEncode(config),
    });
    return _tryDecodeMap(raw) ?? {'ok': true, 'postFx': config};
  }

  Future<Map<String, dynamic>> openShaderDialog() async {
    final raw = await _safeInvokeString('openShaderDialog');
    return _tryDecodeMap(raw) ?? {'ok': false, 'cancelled': true};
  }

  Future<Map<String, dynamic>> setSpoutEnabled(
    bool enabled, {
    String? senderName,
  }) async {
    final raw = await _safeInvokeString('setSpoutEnabled', {
      'enabled': enabled,
      if (senderName != null && senderName.isNotEmpty) 'senderName': senderName,
    });
    return _tryDecodeMap(raw) ?? {'ok': true};
  }

  Future<Map<String, dynamic>> openObsWindow() async {
    final raw = await _safeInvokeString('openObsWindow');
    return _tryDecodeMap(raw) ?? {'ok': false, 'error': 'UNAVAILABLE'};
  }

  Future<Map<String, dynamic>> closeObsWindow() async {
    final raw = await _safeInvokeString('closeObsWindow');
    return _tryDecodeMap(raw) ?? {'ok': true};
  }

  Future<Uint8List?> captureObsFramePng({
    int? width,
    int? height,
    String? backdrop,
  }) async {
    try {
      final res = await _channel.invokeMethod<dynamic>('captureObsFramePng', {
        'width': ?width,
        'height': ?height,
        if (backdrop != null && backdrop.isNotEmpty) 'backdrop': backdrop,
      });
      if (res is Uint8List && res.isNotEmpty) return res;
      return null;
    } on MissingPluginException {
      return null;
    } catch (err) {
      debugPrint('[LangRigBridge] captureObsFramePng error: $err');
      return null;
    }
  }

  Future<Map<String, dynamic>> vtsConnect(String ip, int port) async {
    final raw = await _safeInvokeString('vtsConnect', {'ip': ip, 'port': port});
    return _tryDecodeMap(raw) ?? {'ok': false, 'error': 'UNAVAILABLE'};
  }

  Future<Map<String, dynamic>> vtsDisconnect() async {
    final raw = await _safeInvokeString('vtsDisconnect');
    return _tryDecodeMap(raw) ?? {'ok': true};
  }

  Future<void> vtsCalibrate() async {
    await _safeInvoke('vtsCalibrate');
  }

  Future<void> vtsSetConfig(Map<String, dynamic> config) async {
    await _safeInvoke('vtsSetConfig', {'configJson': jsonEncode(config)});
  }

  Future<Map<String, dynamic>> renderPoseToPng({
    Map<String, dynamic> params = const {},
    int width = 960,
    int height = 1200,
    double? zoom,
    double? panX,
    double? panY,
    String? bgHex,
    bool transparent = false,
    bool? showSkeletonOverlay,
    bool? showMeshWireframe,
    String? outPath,
  }) async {
    final args = <String, dynamic>{
      'paramsJson': jsonEncode(params),
      'width': width,
      'height': height,
      'transparent': transparent,
      'zoom': ?zoom,
      'panX': ?panX,
      'panY': ?panY,
      'bgHex': ?bgHex,
      'showSkeletonOverlay': ?showSkeletonOverlay,
      'showMeshWireframe': ?showMeshWireframe,
      if (outPath != null && outPath.isNotEmpty) 'outPath': outPath,
    };
    final raw = await _safeInvokeString('renderPoseToPng', args);
    return _tryDecodeMap(raw) ?? {'ok': false, 'error': 'UNAVAILABLE'};
  }

  Future<Map<String, dynamic>> renderSheetToPng({
    required String specPath,
    required String outPath,
  }) async {
    final raw = await _safeInvokeString('renderSheetToPng', {
      'specPath': specPath,
      'outPath': outPath,
    });
    return _tryDecodeMap(raw) ?? {'ok': false, 'error': 'UNAVAILABLE'};
  }

  Future<Map<String, dynamic>> exportToMoc3({
    required String outDir,
    String? id,
    String? name,
    int atlasSize = 2048,
    bool includePhysics = true,
    bool includeExpressions = true,
    bool includeCdi = true,
    bool includeVtubeJson = true,
    bool includeIdleMotion = true,
  }) async {
    final raw = await _safeInvokeString('exportToMoc3', {
      'outDir': outDir,
      if (id != null && id.isNotEmpty) 'id': id,
      if (name != null && name.isNotEmpty) 'name': name,
      'atlasSize': atlasSize,
      'includePhysics': includePhysics,
      'includeExpressions': includeExpressions,
      'includeCdi': includeCdi,
      'includeVtubeJson': includeVtubeJson,
      'includeIdleMotion': includeIdleMotion,
    });
    return _tryDecodeMap(raw) ?? {'ok': false, 'error': 'UNAVAILABLE'};
  }

  Future<void> _safeInvoke(String method, [Map<String, dynamic>? args]) async {
    try {
      await _channel.invokeMethod<dynamic>(method, args);
    } on MissingPluginException {
      // Widget test / non-Windows host.
    } catch (err) {
      debugPrint('[LangRigBridge] $method error: $err');
    }
  }

  Future<String?> _safeInvokeString(
    String method, [
    Map<String, dynamic>? args,
  ]) async {
    try {
      return await _channel.invokeMethod<String>(method, args);
    } on MissingPluginException {
      return null;
    } catch (err) {
      debugPrint('[LangRigBridge] $method error: $err');
      return null;
    }
  }

  Map<String, dynamic>? _tryDecodeMap(String? raw) {
    if (raw == null || raw.isEmpty) return null;
    try {
      final decoded = jsonDecode(raw);
      return decoded is Map<String, dynamic> ? decoded : null;
    } catch (_) {
      return null;
    }
  }
}
