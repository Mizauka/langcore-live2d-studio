import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

class WindowBridge {
  WindowBridge._();

  static const MethodChannel _channel = MethodChannel('valence/window');
  static const MethodChannel _systemThemeChannel =
      MethodChannel('valence/system_theme');
  static final ValueNotifier<bool> _maximized = ValueNotifier<bool>(false);
  static void Function(List<String> paths)? onFilesDropped;
  static bool _initialized = false;
  static bool? _lastDark;
  static int? _lastBgArgb;

  static bool get isSupported =>
      !kIsWeb && defaultTargetPlatform == TargetPlatform.windows;

  static ValueListenable<bool> get maximizedListenable {
    ensureInitialized();
    return _maximized;
  }

  static void ensureInitialized() {
    if (_initialized || !isSupported) return;
    _initialized = true;
    _channel.setMethodCallHandler((call) async {
      if (call.method == 'onMaximizedChanged' && call.arguments is bool) {
        _maximized.value = call.arguments as bool;
      } else if (call.method == 'onFilesDropped' && call.arguments is List) {
        final paths = <String>[];
        for (final item in call.arguments as List) {
          final s = item?.toString().trim() ?? '';
          if (s.isNotEmpty) paths.add(s);
        }
        if (paths.isNotEmpty) {
          onFilesDropped?.call(paths);
        }
      }
    });
    unawaited(
      isMaximized().then((value) {
        _maximized.value = value;
      }),
    );
  }

  static Future<void> syncTheme({
    required bool isDark,
    required Color backgroundColor,
  }) async {
    if (!isSupported) return;
    final argb = backgroundColor.toARGB32();
    if (_lastDark == isDark && _lastBgArgb == argb) return;
    _lastDark = isDark;
    _lastBgArgb = argb;
    try {
      await _channel.invokeMethod<void>('syncTheme', <String, Object>{
        'dark': isDark,
        'bgColor': argb,
      });
    } on MissingPluginException {
      // Running in widget tests or non-Windows host.
    } on PlatformException {
      // Window closing.
    }
  }

  static Future<String?> getSystemAccentColor() async {
    if (!isSupported) return null;
    try {
      return await _systemThemeChannel
          .invokeMethod<String>('getSystemAccentColor');
    } on MissingPluginException {
      return null;
    } on PlatformException {
      return null;
    }
  }

  static Future<void> startDragging() async {
    if (!isSupported) return;
    await _invoke('startDragging');
  }

  static Future<void> minimize() async {
    if (!isSupported) return;
    await _invoke('minimize');
  }

  static Future<void> toggleMaximize() async {
    if (!isSupported) return;
    ensureInitialized();
    try {
      final next = await _channel.invokeMethod<bool>('toggleMaximize');
      if (next != null) _maximized.value = next;
    } on MissingPluginException {
      // Non-Windows host.
    } on PlatformException {
      // Ignore.
    }
  }

  static Future<void> close() async {
    if (!isSupported) return;
    await _invoke('close');
  }

  static Future<bool> isMaximized() async {
    if (!isSupported) return false;
    try {
      return await _channel.invokeMethod<bool>('isMaximized') ?? false;
    } on MissingPluginException {
      return false;
    } on PlatformException {
      return false;
    }
  }

  static Future<void> _invoke(String method) async {
    try {
      await _channel.invokeMethod<void>(method);
    } on MissingPluginException {
      // Ignore.
    } on PlatformException {
      // Ignore.
    }
  }
}
