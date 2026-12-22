import 'dart:convert';
import 'dart:io';

import 'package:path/path.dart' as p;

/// Declarative UI option defined in `plugin.json` v1 (rendered natively by Flutter Valance UI).
class ExtensionOptionSpec {
  const ExtensionOptionSpec({
    required this.key,
    required this.type,
    required this.label,
    required this.labelZh,
    this.flag = '',
    this.invertBool = false,
    this.choices = const [],
    this.min,
    this.max,
    this.step,
    this.defaultValue,
  });

  final String key;
  final String type; // bool | select | number | string | path | color
  final String label;
  final String labelZh;
  final String flag;
  final bool invertBool;
  final List<String> choices;
  final double? min;
  final double? max;
  final double? step;
  final Object? defaultValue;

  Map<String, dynamic> toJson() => {
        'key': key,
        'type': type,
        'label': label,
        'labelZh': labelZh,
        if (flag.isNotEmpty) 'flag': flag,
        'invertBool': invertBool,
        if (choices.isNotEmpty) 'choices': choices,
        'min': ?min,
        'max': ?max,
        'step': ?step,
        'default': ?defaultValue,
      };
}

class ExtensionCapabilitySpec {
  const ExtensionCapabilitySpec({
    required this.id,
    required this.type,
    required this.name,
    required this.nameZh,
    required this.description,
    required this.descriptionZh,
    required this.runtimeMode,
    required this.command,
    required this.effectiveCommand,
    required this.commandPrefixArgs,
    required this.available,
    required this.args,
    this.idFlag = '',
    this.nameFlag = '',
    this.outputType = 'directory',
    this.defaultOutFolder = '',
    this.fileExtensions = const [],
    this.options = const [],
  });

  final String id;
  final String type; // codec.import | codec.export | tracker | fx | output | agent.bridge
  final String name;
  final String nameZh;
  final String description;
  final String descriptionZh;
  final String runtimeMode; // cli-oneshot | jsonrpc-stdio | declarative-fx
  final String command;
  final String? effectiveCommand;
  final List<String> commandPrefixArgs;
  final bool available;
  final List<String> args;
  final String idFlag;
  final String nameFlag;
  final String outputType;
  final String defaultOutFolder;
  final List<String> fileExtensions;
  final List<ExtensionOptionSpec> options;

  Map<String, dynamic> toJson() => {
        'id': id,
        'type': type,
        'name': name,
        'nameZh': nameZh,
        'description': description,
        'descriptionZh': descriptionZh,
        'runtimeMode': runtimeMode,
        'command': command,
        'available': available,
        'outputType': outputType,
        if (defaultOutFolder.isNotEmpty) 'defaultOutFolder': defaultOutFolder,
        if (fileExtensions.isNotEmpty) 'fileExtensions': fileExtensions,
        'options': options.map((o) => o.toJson()).toList(),
      };
}

class ExtensionPluginManifest {
  const ExtensionPluginManifest({
    required this.id,
    required this.name,
    required this.nameZh,
    required this.version,
    required this.description,
    required this.descriptionZh,
    required this.manifestPath,
    required this.manifestDir,
    required this.isLegacyFormat,
    required this.permissions,
    required this.capabilities,
  });

  final String id;
  final String name;
  final String nameZh;
  final String version;
  final String description;
  final String descriptionZh;
  final String manifestPath;
  final String manifestDir;
  final bool isLegacyFormat;
  final List<String> permissions;
  final List<ExtensionCapabilitySpec> capabilities;

  bool get anyAvailable => capabilities.any((c) => c.available);

  Map<String, dynamic> toJson() => {
        'id': id,
        'name': name,
        'nameZh': nameZh,
        'version': version,
        'description': description,
        'descriptionZh': descriptionZh,
        'manifestPath': manifestPath,
        'isLegacyFormat': isLegacyFormat,
        'permissions': permissions,
        'available': anyAvailable,
        'capabilities': capabilities.map((c) => c.toJson()).toList(),
      };
}

/// Unified pure-Dart Extension Host implementing `docs/spec/plugin-spec-v1.md` (`langrig-plugin/1.0`)
/// with automatic backward compatibility for legacy `exporter.plugin.json`.
class ExtensionHost {
  const ExtensionHost({this.repoRoot});

  final String? repoRoot;

  static String resolveUserExtensionsRoot() {
    final env = Platform.environment;
    if (Platform.isWindows) {
      final base = (env['LOCALAPPDATA']?.trim().isNotEmpty == true)
          ? env['LOCALAPPDATA']!.trim()
          : Directory.systemTemp.path;
      return p.join(base, 'QiTideLangRigStudio', 'extensions');
    }
    final home = env['HOME']?.trim().isNotEmpty == true ? env['HOME']!.trim() : Directory.systemTemp.path;
    return p.join(home, '.local', 'share', 'qitide_langrig_studio', 'extensions');
  }

  static void _collectManifests(String rawPath, Set<String> out) {
    final trimmed = rawPath.trim();
    if (trimmed.isEmpty) return;
    final t = FileSystemEntity.typeSync(trimmed);
    if (t == FileSystemEntityType.notFound) return;
    if (t == FileSystemEntityType.file && trimmed.toLowerCase().endsWith('.json')) {
      out.add(p.normalize(File(trimmed).absolute.path));
      return;
    }
    if (t != FileSystemEntityType.directory) return;

    for (final fileName in const ['plugin.json', 'exporter.plugin.json']) {
      final direct = File(p.join(trimmed, fileName));
      if (direct.existsSync()) {
        out.add(p.normalize(direct.absolute.path));
      }
    }
    try {
      for (final entity in Directory(trimmed).listSync(followLinks: false)) {
        if (entity is! Directory) continue;
        final bn = p.basename(entity.path);
        if (bn.startsWith('.') || bn == 'node_modules' || bn == 'build') continue;
        // Prefer plugin.json over legacy exporter.plugin.json inside the same folder
        final v1 = File(p.join(entity.path, 'plugin.json'));
        if (v1.existsSync()) {
          out.add(p.normalize(v1.absolute.path));
          continue;
        }
        final legacy = File(p.join(entity.path, 'exporter.plugin.json'));
        if (legacy.existsSync()) {
          out.add(p.normalize(legacy.absolute.path));
        }
      }
    } catch (_) {}
  }

  static String? _resolveExe(String manifestDir, String rawCmd) {
    final trimmed = rawCmd.trim();
    if (trimmed.isEmpty) return null;
    if (p.isAbsolute(trimmed)) return File(trimmed).existsSync() ? trimmed : null;
    if (trimmed.contains('/') || trimmed.contains('\\') || trimmed.startsWith('.')) {
      final abs = p.normalize(p.join(manifestDir, trimmed));
      return File(abs).existsSync() ? abs : null;
    }
    return trimmed;
  }

  static List<ExtensionOptionSpec> _parseOptions(Object? rawList) {
    if (rawList is! List) return const [];
    final out = <ExtensionOptionSpec>[];
    for (final item in rawList) {
      if (item is! Map) continue;
      final key = (item['key'] ?? '').toString().trim();
      if (key.isEmpty) continue;
      final type = (item['type'] ?? 'bool').toString();
      final label = (item['label'] ?? key).toString();
      final labelZh = (item['labelZh'] ?? label).toString();
      out.add(ExtensionOptionSpec(
        key: key,
        type: type,
        label: label,
        labelZh: labelZh,
        flag: (item['flag'] ?? '').toString().trim(),
        invertBool: item['invertBool'] == true,
        choices: item['choices'] is List ? (item['choices'] as List).map((e) => e.toString()).toList() : const [],
        min: (item['min'] as num?)?.toDouble(),
        max: (item['max'] as num?)?.toDouble(),
        step: (item['step'] as num?)?.toDouble(),
        defaultValue: item['default'],
      ));
    }
    return out;
  }

  static (String?, List<String>, bool) _resolveCommand(
    String manifestDir,
    String rawCommand,
    Object? rawFallbacks,
  ) {
    String? effective = _resolveExe(manifestDir, rawCommand);
    final prefix = <String>[];
    bool avail = effective != null;
    if (!avail && rawFallbacks is List && rawFallbacks.isNotEmpty) {
      final fb = rawFallbacks.map((e) => e.toString()).toList();
      final fbCmd = _resolveExe(manifestDir, fb.first);
      if (fbCmd != null) {
        effective = fbCmd;
        for (final arg in fb.skip(1)) {
          if (arg.contains('/') || arg.contains('\\') || arg.endsWith('.mjs') || arg.endsWith('.py')) {
            final cand = p.normalize(p.join(manifestDir, arg));
            prefix.add(File(cand).existsSync() ? cand : arg);
          } else {
            prefix.add(arg);
          }
        }
        avail = true;
      }
    }
    return (effective, prefix, avail);
  }

  static ExtensionPluginManifest? parseManifestFile(String manifestPath) {
    try {
      final raw = jsonDecode(File(manifestPath).readAsStringSync());
      if (raw is! Map<String, dynamic>) return null;
      final manifestDir = p.dirname(manifestPath);
      final schema = (raw['schema'] ?? '').toString();

      // Unified v1 `plugin.json`
      if (schema == 'langrig-plugin/1.0') {
        final id = (raw['id'] ?? '').toString().trim();
        if (id.isEmpty || raw['capabilities'] is! List) return null;
        final caps = <ExtensionCapabilitySpec>[];
        for (final item in raw['capabilities'] as List) {
          if (item is! Map) continue;
          final cid = (item['id'] ?? '').toString().trim();
          final ctype = (item['type'] ?? '').toString().trim();
          final rt = item['runtime'];
          if (cid.isEmpty || ctype.isEmpty || rt is! Map) continue;
          final mode = (rt['mode'] ?? 'cli-oneshot').toString();
          final rawCmd = (rt['command'] ?? '').toString().trim();

          String? effCmd;
          List<String> prefixArgs = const [];
          bool avail = false;
          if (mode == 'declarative-fx') {
            final sh = rt['shader'];
            final src = sh is Map ? (sh['source'] ?? '').toString().trim() : '';
            avail = src.isNotEmpty && File(p.normalize(p.join(manifestDir, src))).existsSync();
          } else {
            (effCmd, prefixArgs, avail) = _resolveCommand(manifestDir, rawCmd, rt['fallbackCommands']);
          }

          final cname = (item['name'] ?? raw['name'] ?? cid).toString();
          final cnameZh = (item['nameZh'] ?? raw['nameZh'] ?? cname).toString();
          caps.add(ExtensionCapabilitySpec(
            id: cid,
            type: ctype,
            name: cname,
            nameZh: cnameZh,
            description: (item['description'] ?? raw['description'] ?? '').toString(),
            descriptionZh: (item['descriptionZh'] ?? raw['descriptionZh'] ?? '').toString(),
            runtimeMode: mode,
            command: rawCmd,
            effectiveCommand: effCmd,
            commandPrefixArgs: prefixArgs,
            available: avail,
            args: rt['args'] is List
                ? (rt['args'] as List).map((e) => e.toString()).toList()
                : const ['--input', '{input}', '--out', '{outPath}'],
            idFlag: (rt['idFlag'] ?? '').toString().trim(),
            nameFlag: (rt['nameFlag'] ?? '').toString().trim(),
            outputType: item['outputType'] == 'file' ? 'file' : 'directory',
            defaultOutFolder: (item['defaultOutFolder'] ?? 'exported_$cid').toString(),
            fileExtensions: item['fileExtensions'] is List
                ? (item['fileExtensions'] as List).map((e) => e.toString()).toList()
                : const [],
            options: _parseOptions(item['options']),
          ));
        }
        if (caps.isEmpty) return null;
        final name = (raw['name'] ?? id).toString();
        return ExtensionPluginManifest(
          id: id,
          name: name,
          nameZh: (raw['nameZh'] ?? name).toString(),
          version: (raw['version'] ?? '1.0.0').toString(),
          description: (raw['description'] ?? '').toString(),
          descriptionZh: (raw['descriptionZh'] ?? raw['description'] ?? '').toString(),
          manifestPath: manifestPath,
          manifestDir: manifestDir,
          isLegacyFormat: false,
          permissions: raw['permissions'] is List
              ? (raw['permissions'] as List).map((e) => e.toString()).toList()
              : const [],
          capabilities: caps,
        );
      }

      // Backward-compatible legacy `exporter.plugin.json`
      if (schema == 'langrig-exporter-plugin/v1' || raw['command'] is String) {
        final id = (raw['id'] ?? '').toString().trim();
        final cmd = (raw['command'] ?? '').toString().trim();
        if (id.isEmpty || cmd.isEmpty) return null;
        final (effCmd, prefixArgs, avail) = _resolveCommand(manifestDir, cmd, raw['fallbackCommands']);
        final name = (raw['name'] ?? id).toString();
        final nameZh = (raw['nameZh'] ?? name).toString();
        final desc = (raw['description'] ?? '').toString();
        final descZh = (raw['descriptionZh'] ?? desc).toString();
        return ExtensionPluginManifest(
          id: id,
          name: name,
          nameZh: nameZh,
          version: '1.0.0',
          description: desc,
          descriptionZh: descZh,
          manifestPath: manifestPath,
          manifestDir: manifestDir,
          isLegacyFormat: true,
          permissions: const ['read_model', 'write_output'],
          capabilities: [
            ExtensionCapabilitySpec(
              id: id,
              type: 'codec.export',
              name: name,
              nameZh: nameZh,
              description: desc,
              descriptionZh: descZh,
              runtimeMode: 'cli-oneshot',
              command: cmd,
              effectiveCommand: effCmd,
              commandPrefixArgs: prefixArgs,
              available: avail,
              args: raw['args'] is List
                  ? (raw['args'] as List).map((e) => e.toString()).toList()
                  : const ['--input', '{input}', '--out', '{outPath}'],
              idFlag: (raw['idFlag'] ?? '').toString().trim(),
              nameFlag: (raw['nameFlag'] ?? '').toString().trim(),
              outputType: raw['outputType'] == 'file' ? 'file' : 'directory',
              defaultOutFolder: (raw['defaultOutFolder'] ?? 'exported_$id').toString(),
              options: _parseOptions(raw['options']),
            ),
          ],
        );
      }
      return null;
    } catch (_) {
      return null;
    }
  }

  List<ExtensionPluginManifest> discoverPlugins({List<String> extraPaths = const []}) {
    final paths = <String>{};
    for (final ep in extraPaths) {
      _collectManifests(ep, paths);
    }
    final sep = Platform.isWindows ? ';' : ':';
    for (final envKey in const ['LANGRIG_EXTENSIONS', 'LANGRIG_EXTERNAL_EXPORTERS']) {
      final raw = Platform.environment[envKey] ?? '';
      if (raw.trim().isNotEmpty) {
        for (final seg in raw.split(sep)) {
          _collectManifests(seg, paths);
        }
      }
    }
    final roots = <String>{
      if (repoRoot != null) repoRoot!,
      Directory.current.path,
      File(Platform.resolvedExecutable).parent.path,
    };
    for (final r in roots) {
      _collectManifests(p.join(r, 'extensions'), paths);
      final parent = Directory(r).parent.path;
      if (parent != r) _collectManifests(parent, paths);
    }
    _collectManifests(resolveUserExtensionsRoot(), paths);

    final byId = <String, ExtensionPluginManifest>{};
    for (final mp in paths) {
      final parsed = parseManifestFile(mp);
      if (parsed != null && !byId.containsKey(parsed.id)) {
        byId[parsed.id] = parsed;
      }
    }
    return byId.values.toList()..sort((a, b) => a.id.compareTo(b.id));
  }

  Future<Map<String, dynamic>> executeCliCapability({
    required String pluginOrCapabilityId,
    required String inputPath,
    required String outPath,
    String? id,
    String? name,
    Map<String, dynamic> options = const {},
    List<String> extraPaths = const [],
  }) async {
    final plugins = discoverPlugins(extraPaths: extraPaths);
    ExtensionPluginManifest? matchedPlugin;
    ExtensionCapabilitySpec? matchedCap;
    for (final pl in plugins) {
      for (final cap in pl.capabilities) {
        if (cap.id == pluginOrCapabilityId || pl.id == pluginOrCapabilityId) {
          matchedPlugin = pl;
          matchedCap = cap;
          break;
        }
      }
      if (matchedCap != null) break;
    }
    if (matchedPlugin == null || matchedCap == null) {
      return {
        'ok': false,
        'error': 'Extension capability not found: "$pluginOrCapabilityId"',
      };
    }
    if (!matchedCap.available || matchedCap.effectiveCommand == null) {
      return {
        'ok': false,
        'pluginId': matchedPlugin.id,
        'error': 'Extension executable not available: ${matchedCap.command}',
      };
    }

    final absInput = File(inputPath).absolute.path;
    final absOut = p.normalize(File(outPath).absolute.path);
    final outDir = matchedCap.outputType == 'directory' ? absOut : p.dirname(absOut);
    await Directory(outDir).create(recursive: true);

    final cleanId = (id ?? '').trim();
    final cleanName = (name ?? '').trim();
    String subst(String tok) => tok
        .replaceAll('{input}', absInput)
        .replaceAll('{outPath}', absOut)
        .replaceAll('{outDir}', outDir)
        .replaceAll('{id}', cleanId)
        .replaceAll('{name}', cleanName)
        .replaceAll('{manifestDir}', matchedPlugin!.manifestDir);

    final cliArgs = <String>[
      ...matchedCap.commandPrefixArgs,
      ...matchedCap.args.map(subst),
    ];
    if (matchedCap.idFlag.isNotEmpty && cleanId.isNotEmpty) {
      cliArgs.addAll([matchedCap.idFlag, cleanId]);
    }
    if (matchedCap.nameFlag.isNotEmpty && cleanName.isNotEmpty) {
      cliArgs.addAll([matchedCap.nameFlag, cleanName]);
    }
    for (final opt in matchedCap.options) {
      if (opt.flag.isEmpty) continue;
      final val = options.containsKey(opt.key) ? options[opt.key] : opt.defaultValue;
      if (opt.type == 'bool') {
        final truthy = val == true;
        if (opt.invertBool ? !truthy : truthy) cliArgs.add(opt.flag);
      } else if (val != null && val.toString().trim().isNotEmpty) {
        cliArgs.addAll([opt.flag, val.toString().trim()]);
      }
    }

    final proc = await Process.run(
      matchedCap.effectiveCommand!,
      cliArgs,
      workingDirectory: matchedPlugin.manifestDir,
      stdoutEncoding: utf8,
      stderrEncoding: utf8,
    );
    final stdoutStr = proc.stdout.toString().trim();
    final stderrStr = proc.stderr.toString().trim();
    if (proc.exitCode != 0) {
      return {
        'ok': false,
        'pluginId': matchedPlugin.id,
        'exitCode': proc.exitCode,
        'error': [stderrStr, stdoutStr].where((s) => s.isNotEmpty).join('\n'),
      };
    }
    Map<String, dynamic>? parsed;
    final jStart = stdoutStr.indexOf('{');
    if (jStart >= 0) {
      try {
        final dec = jsonDecode(stdoutStr.substring(jStart));
        if (dec is Map<String, dynamic>) parsed = dec;
      } catch (_) {}
    }
    return {
      'ok': parsed?['ok'] != false,
      'pluginId': matchedPlugin.id,
      'capabilityId': matchedCap.id,
      'outPath': parsed?['outPath'] ?? parsed?['outDir'] ?? absOut,
      ...?parsed,
    };
  }
}
