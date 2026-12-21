import 'dart:convert';
import 'dart:io';

import 'package:flutter/foundation.dart';

class RecentModelEntry {
  const RecentModelEntry({
    required this.name,
    required this.rigPath,
    this.sourceFormat = 'langrig',
    this.sourcePath = '',
    this.psdPath = '',
  });

  final String name;
  final String rigPath;
  final String sourceFormat;
  final String sourcePath;
  final String psdPath;

  factory RecentModelEntry.fromJson(Map<String, dynamic> j) => RecentModelEntry(
        name: (j['name'] ?? '').toString().trim(),
        rigPath: (j['rigPath'] ?? '').toString().trim(),
        sourceFormat: (j['sourceFormat'] ?? 'langrig').toString().trim(),
        sourcePath: (j['sourcePath'] ?? '').toString().trim(),
        psdPath: (j['psdPath'] ?? '').toString().trim(),
      );

  Map<String, dynamic> toJson() => {
        'name': name,
        'rigPath': rigPath,
        'sourceFormat': sourceFormat,
        if (sourcePath.isNotEmpty) 'sourcePath': sourcePath,
        if (psdPath.isNotEmpty) 'psdPath': psdPath,
      };
}

/// Persistent local preferences store for QiTide LangRig Studio.
///
/// Saved to `%LOCALAPPDATA%\QiTideLangRigStudio\studio_prefs.json` on Windows
/// so VTS iOS IP address, UDP port, recent IPs, tracking tuning, target FPS,
/// and recently opened / imported models are remembered across restarts.
class StudioPrefs {
  const StudioPrefs({
    this.vtsIp = '',
    this.vtsPort = 21412,
    this.vtsRecentIps = const [],
    this.recentModels = const [],
    this.vtsMirror = true,
    this.vtsSmoothing = 0.35,
    this.vtsHeadSensitivity = 1.15,
    this.vtsEyeSensitivity = 1.15,
    this.vtsMouthSensitivity = 1.15,
    this.targetFps = 60,
    this.maxTextureSize = 0,
    this.resourceProfile = 'balanced',
    this.cpuPriority = 1,
    this.gpuPriority = 1,
    this.deformThreads = 0,
    this.trackingOptTier = 1,
    this.partialDeformTier = 1,
    this.zeroSubmitSkip = true,
    this.bakeCoMovingStacks = true,
    this.staticCacheTier = 1,
    this.renderScale = 1.0,
  });

  final String vtsIp;
  final int vtsPort;
  final List<String> vtsRecentIps;
  final List<RecentModelEntry> recentModels;
  final bool vtsMirror;
  final double vtsSmoothing;
  final double vtsHeadSensitivity;
  final double vtsEyeSensitivity;
  final double vtsMouthSensitivity;
  final int targetFps;
  final int maxTextureSize;
  final String resourceProfile;
  final int cpuPriority;
  final int gpuPriority;
  final int deformThreads;
  final int trackingOptTier;
  final int partialDeformTier;
  final bool zeroSubmitSkip;
  final bool bakeCoMovingStacks;
  final int staticCacheTier;
  final double renderScale;

  factory StudioPrefs.fromJson(Map<String, dynamic> j) {
    final rawRecent = j['vtsRecentIps'];
    final recent = <String>[];
    if (rawRecent is List) {
      for (final item in rawRecent) {
        final s = item.toString().trim();
        if (s.isNotEmpty && !recent.contains(s)) {
          recent.add(s);
          if (recent.length >= 5) break;
        }
      }
    }
    final ip = (j['vtsIp'] ?? '').toString().trim();
    if (ip.isNotEmpty && !recent.contains(ip)) {
      recent.insert(0, ip);
      if (recent.length > 5) recent.removeRange(5, recent.length);
    }
    final rawRecentModels = j['recentModels'];
    final recentModels = <RecentModelEntry>[];
    if (rawRecentModels is List) {
      for (final item in rawRecentModels) {
        if (item is Map) {
          final entry = RecentModelEntry.fromJson(Map<String, dynamic>.from(item));
          if (entry.rigPath.isNotEmpty &&
              !recentModels.any((e) => e.rigPath.toLowerCase() == entry.rigPath.toLowerCase())) {
            recentModels.add(entry);
            if (recentModels.length >= 12) break;
          }
        }
      }
    }
    final rawPort = (j['vtsPort'] as num?)?.toInt() ?? 21412;
    final rawFps = (j['targetFps'] as num?)?.toInt() ?? 60;
    final rawMaxTex = (j['maxTextureSize'] as num?)?.toInt() ?? 0;
    final prof = (j['resourceProfile'] ?? 'balanced').toString();
    final cleanProf =
        const {'low', 'balanced', 'high', 'custom'}.contains(prof) ? prof : 'balanced';
    return StudioPrefs(
      vtsIp: ip,
      vtsPort: rawPort.clamp(1, 65535),
      vtsRecentIps: List.unmodifiable(recent),
      recentModels: List.unmodifiable(recentModels),
      vtsMirror: j['vtsMirror'] != false,
      vtsSmoothing: ((j['vtsSmoothing'] as num?)?.toDouble() ?? 0.35).clamp(0.0, 0.95),
      vtsHeadSensitivity: ((j['vtsHeadSensitivity'] as num?)?.toDouble() ?? 1.15).clamp(0.25, 2.5),
      vtsEyeSensitivity: ((j['vtsEyeSensitivity'] as num?)?.toDouble() ?? 1.15).clamp(0.25, 2.5),
      vtsMouthSensitivity: ((j['vtsMouthSensitivity'] as num?)?.toDouble() ?? 1.15).clamp(0.25, 2.5),
      targetFps: rawFps <= 0 ? 0 : rawFps.clamp(15, 360),
      maxTextureSize: rawMaxTex <= 0 ? 0 : rawMaxTex.clamp(256, 16384),
      resourceProfile: cleanProf,
      cpuPriority: ((j['cpuPriority'] as num?)?.toInt() ?? 1).clamp(0, 2),
      gpuPriority: ((j['gpuPriority'] as num?)?.toInt() ?? 1).clamp(0, 2),
      deformThreads: ((j['deformThreads'] as num?)?.toInt() ?? 0).clamp(0, 8),
      trackingOptTier: ((j['trackingOptTier'] as num?)?.toInt() ?? 1).clamp(0, 2),
      partialDeformTier: ((j['partialDeformTier'] as num?)?.toInt() ?? 1).clamp(0, 2),
      zeroSubmitSkip: j['zeroSubmitSkip'] != false,
      bakeCoMovingStacks: j['bakeCoMovingStacks'] != false,
      staticCacheTier: ((j['staticCacheTier'] as num?)?.toInt() ?? 1).clamp(0, 2),
      renderScale: ((j['renderScale'] as num?)?.toDouble() ?? 1.0).clamp(0.5, 1.0),
    );
  }

  Map<String, dynamic> toJson() => {
    'vtsIp': vtsIp,
    'vtsPort': vtsPort,
    'vtsRecentIps': vtsRecentIps,
    'recentModels': recentModels.map((e) => e.toJson()).toList(),
    'vtsMirror': vtsMirror,
    'vtsSmoothing': vtsSmoothing,
    'vtsHeadSensitivity': vtsHeadSensitivity,
    'vtsEyeSensitivity': vtsEyeSensitivity,
    'vtsMouthSensitivity': vtsMouthSensitivity,
    'targetFps': targetFps,
    'maxTextureSize': maxTextureSize,
    'resourceProfile': resourceProfile,
    'cpuPriority': cpuPriority,
    'gpuPriority': gpuPriority,
    'deformThreads': deformThreads,
    'trackingOptTier': trackingOptTier,
    'partialDeformTier': partialDeformTier,
    'zeroSubmitSkip': zeroSubmitSkip,
    'bakeCoMovingStacks': bakeCoMovingStacks,
    'staticCacheTier': staticCacheTier,
    'renderScale': renderScale,
  };
}

class StudioPrefsStore {
  StudioPrefsStore({this.fileOverride, this.memoryOnly = false});

  factory StudioPrefsStore.memoryOnly() => StudioPrefsStore(memoryOnly: true);

  final File? fileOverride;
  final bool memoryOnly;
  StudioPrefs? _memPrefs;

  static File resolveDefaultFile() {
    final env = Platform.environment;
    if (Platform.isWindows) {
      final base = (env['LOCALAPPDATA']?.trim().isNotEmpty == true)
          ? env['LOCALAPPDATA']!.trim()
          : (env['APPDATA']?.trim().isNotEmpty == true
              ? env['APPDATA']!.trim()
              : Directory.systemTemp.path);
      return File(
        '$base${Platform.pathSeparator}QiTideLangRigStudio${Platform.pathSeparator}studio_prefs.json',
      );
    }
    final home = env['HOME']?.trim().isNotEmpty == true
        ? env['HOME']!.trim()
        : Directory.systemTemp.path;
    return File(
      '$home${Platform.pathSeparator}.config${Platform.pathSeparator}qitide_langrig_studio${Platform.pathSeparator}studio_prefs.json',
    );
  }

  File get _file => fileOverride ?? resolveDefaultFile();

  String get filePath => memoryOnly ? '<memory>' : _file.path;

  Future<StudioPrefs> load() async {
    if (memoryOnly) {
      return _memPrefs ?? const StudioPrefs();
    }
    try {
      final f = _file;
      if (!await f.exists()) return const StudioPrefs();
      final raw = await f.readAsString();
      if (raw.trim().isEmpty) return const StudioPrefs();
      final decoded = jsonDecode(raw);
      if (decoded is Map<String, dynamic>) {
        return StudioPrefs.fromJson(decoded);
      }
    } catch (err) {
      debugPrint('[StudioPrefsStore] load failed: $err');
    }
    return const StudioPrefs();
  }

  Future<void> save(StudioPrefs prefs) async {
    if (memoryOnly) {
      _memPrefs = prefs;
      return;
    }
    try {
      final f = _file;
      await f.parent.create(recursive: true);
      final encoded = const JsonEncoder.withIndent('  ').convert(prefs.toJson());
      await f.writeAsString('$encoded\n', flush: true);
    } catch (err) {
      debugPrint('[StudioPrefsStore] save failed: $err');
    }
  }
}
