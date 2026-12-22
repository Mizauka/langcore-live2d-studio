import 'dart:convert';
import 'dart:io';

import 'package:path/path.dart' as p;

enum ModelSourceFormat {
  langRig,
  inochi,
  cubismMoc3,
  spine,
  psd,
  unknown;

  String get id => switch (this) {
        ModelSourceFormat.langRig => 'langrig',
        ModelSourceFormat.inochi => 'inochi',
        ModelSourceFormat.cubismMoc3 => 'moc3',
        ModelSourceFormat.spine => 'spine',
        ModelSourceFormat.psd => 'psd',
        ModelSourceFormat.unknown => 'unknown',
      };

  String label({required bool zh}) => switch (this) {
        ModelSourceFormat.langRig => zh ? 'LangRig 原生 (.l2rig / .l2rig.json)' : 'LangRig Native (.l2rig / .l2rig.json)',
        ModelSourceFormat.inochi => zh ? 'Inochi2D 开放格式 (.inx / .inp)' : 'Inochi2D Open Puppet (.inx / .inp)',
        ModelSourceFormat.cubismMoc3 => zh ? 'Live2D Cubism (.moc3 / .model3.json)' : 'Live2D Cubism (.moc3 / .model3.json)',
        ModelSourceFormat.spine => zh ? 'Spine 骨骼动画 (.json / .atlas)' : 'Spine Skeleton (.json / .atlas)',
        ModelSourceFormat.psd => zh ? 'Photoshop 多图层 (.psd)' : 'Photoshop Layered (.psd)',
        ModelSourceFormat.unknown => zh ? '未知格式' : 'Unknown Format',
      };
}

class ModelImportRequest {
  const ModelImportRequest({
    required this.inputPath,
    this.outDir,
    this.id,
    this.name,
    this.height = 1328,
    this.nativeCanvas = false,
    this.includeHidden = false,
    this.backend = 'auto',
    this.cubismCorePath,
    this.atlasPath,
    this.imagesDir,
  });

  final String inputPath;
  final String? outDir;
  final String? id;
  final String? name;
  final int height;
  final bool nativeCanvas;
  final bool includeHidden;
  final String backend; // auto | native | cubism-core
  final String? cubismCorePath;
  final String? atlasPath;
  final String? imagesDir;
}

class ModelImportResult {
  const ModelImportResult({
    required this.ok,
    required this.format,
    this.backend,
    this.modelId = '',
    this.modelName = '',
    this.rigPath = '',
    this.psdPath = '',
    this.reportPath = '',
    this.outDir = '',
    this.summary = const {},
    this.warnings = const [],
    this.error = '',
  });

  final bool ok;
  final ModelSourceFormat format;
  final String? backend;
  final String modelId;
  final String modelName;
  final String rigPath;
  final String psdPath;
  final String reportPath;
  final String outDir;
  final Map<String, dynamic> summary;
  final List<String> warnings;
  final String error;

  Map<String, dynamic> toJson() => {
        'ok': ok,
        'format': format.id,
        if (backend != null) 'backend': backend,
        'modelId': modelId,
        'modelName': modelName,
        'rigPath': rigPath,
        if (psdPath.isNotEmpty) 'psdPath': psdPath,
        if (reportPath.isNotEmpty) 'reportPath': reportPath,
        if (outDir.isNotEmpty) 'outDir': outDir,
        if (summary.isNotEmpty) 'summary': summary,
        if (warnings.isNotEmpty) 'warnings': warnings,
        if (error.isNotEmpty) 'error': error,
      };
}

/// Detects model format from filename and (for generic `.json`) lightweight header sniffing.
ModelSourceFormat detectModelFormat(String rawPath) {
  final trimmed = rawPath.trim();
  if (trimmed.isEmpty) return ModelSourceFormat.unknown;
  final lower = trimmed.toLowerCase();
  if (lower.endsWith('.l2rig') || lower.endsWith('.l2rig.json')) return ModelSourceFormat.langRig;
  if (lower.endsWith('manifest.json') || FileSystemEntity.isDirectorySync(trimmed)) {
    final manifestFile = FileSystemEntity.isDirectorySync(trimmed)
        ? File(p.join(trimmed, 'manifest.json'))
        : File(trimmed);
    if (manifestFile.existsSync()) {
      try {
        final head = utf8.decode(manifestFile.openSync().readSync(512), allowMalformed: true);
        if (head.contains('"langrig/2.0"')) return ModelSourceFormat.langRig;
      } catch (_) {}
    }
  }
  if (lower.endsWith('.inx') || lower.endsWith('.inp')) {
    return ModelSourceFormat.inochi;
  }
  if (lower.endsWith('.model3.json') || lower.endsWith('.moc3')) {
    return ModelSourceFormat.cubismMoc3;
  }
  if (lower.endsWith('.atlas') || lower.endsWith('.atlas.txt')) {
    return ModelSourceFormat.spine;
  }
  if (lower.endsWith('.psd') || lower.endsWith('.psb')) {
    return ModelSourceFormat.psd;
  }
  if (lower.endsWith('.json')) {
    try {
      final f = File(trimmed);
      if (f.existsSync()) {
        final raf = f.openSync();
        try {
          final bytes = raf.readSync(8192);
          final head = utf8.decode(bytes, allowMalformed: true);
          if (head.contains('"langcore-rig"')) return ModelSourceFormat.langRig;
          if (head.contains('"FileReferences"') && head.contains('"Moc"')) {
            return ModelSourceFormat.cubismMoc3;
          }
          if (head.contains('"skeleton"') &&
              (head.contains('"bones"') || head.contains('"slots"'))) {
            return ModelSourceFormat.spine;
          }
        } finally {
          raf.closeSync();
        }
      }
    } catch (_) {
      // Fallback to unknown if unreadable
    }
  }
  return ModelSourceFormat.unknown;
}

String deriveCleanModelId(String inputPath) {
  var stem = p.basenameWithoutExtension(inputPath);
  for (final suffix in ['.l2rig', '.model3', '.atlas']) {
    if (stem.toLowerCase().endsWith(suffix)) {
      stem = stem.substring(0, stem.length - suffix.length);
    }
  }
  final cleaned = stem
      .toLowerCase()
      .replaceAll(RegExp(r'[^a-z0-9_]+'), '_')
      .replaceAll(RegExp(r'^_+|_+$'), '');
  return cleaned.isEmpty ? 'imported_model' : cleaned;
}

String deriveDisplayName(String inputPath) {
  var stem = p.basenameWithoutExtension(inputPath);
  for (final suffix in ['.l2rig', '.model3', '.atlas']) {
    if (stem.toLowerCase().endsWith(suffix)) {
      stem = stem.substring(0, stem.length - suffix.length);
    }
  }
  return stem.trim().isEmpty ? deriveCleanModelId(inputPath) : stem.trim();
}

/// Unified asynchronous importer invoking the local Zero-DLL CLI toolchain
/// (`moc3-importer.mjs`, `spine-importer.mjs`, `psd-importer.mjs`).
class ModelImporterService {
  ModelImporterService({this.runnerOverride});

  final Future<ModelImportResult> Function(ModelImportRequest request)? runnerOverride;

  static String resolveDefaultImportRoot() {
    final env = Platform.environment;
    if (Platform.isWindows) {
      final base = (env['LOCALAPPDATA']?.trim().isNotEmpty == true)
          ? env['LOCALAPPDATA']!.trim()
          : (env['APPDATA']?.trim().isNotEmpty == true
              ? env['APPDATA']!.trim()
              : Directory.systemTemp.path);
      return p.join(base, 'QiTideLangRigStudio', 'imported_models');
    }
    final home = env['HOME']?.trim().isNotEmpty == true
        ? env['HOME']!.trim()
        : Directory.systemTemp.path;
    return p.join(home, '.local', 'share', 'qitide_langrig_studio', 'imported_models');
  }

  static String? resolveCliScriptPath() {
    final roots = <Directory>[
      Directory.current,
      File(Platform.resolvedExecutable).parent,
    ];
    for (final start in roots) {
      var cur = start.absolute;
      for (int depth = 0; depth < 9; depth++) {
        final cand = File(p.join(cur.path, 'scripts', 'l2rig-cli.mjs'));
        if (cand.existsSync()) return cand.path;
        final parent = cur.parent;
        if (parent.path == cur.path) break;
        cur = parent;
      }
    }
    return null;
  }

  static String? resolveMoc3ExtractorPath() {
    final exeDir = File(Platform.resolvedExecutable).parent.path;
    final candidates = <String>[
      p.join(exeDir, 'moc3_extractor.exe'),
    ];
    final cliPath = resolveCliScriptPath();
    if (cliPath != null) {
      final repoRoot = File(cliPath).parent.parent.path;
      candidates.addAll([
        p.join(repoRoot, 'flutter_studio', 'build', 'windows', 'x64', 'runner', 'Release', 'moc3_extractor.exe'),
        p.join(repoRoot, 'flutter_studio', 'build', 'windows', 'x64', 'runner', 'Debug', 'moc3_extractor.exe'),
        p.join(repoRoot, 'tools', 'moc3_extractor.exe'),
      ]);
    }
    for (final c in candidates) {
      if (File(c).existsSync()) return c;
    }
    return null;
  }

  Future<ModelImportResult> importModel(ModelImportRequest request) async {
    if (runnerOverride != null) {
      return runnerOverride!(request);
    }

    final inputFile = File(request.inputPath);
    if (!await inputFile.exists()) {
      return ModelImportResult(
        ok: false,
        format: ModelSourceFormat.unknown,
        error: 'File not found: ${request.inputPath}',
      );
    }

    final format = detectModelFormat(request.inputPath);
    if (format == ModelSourceFormat.unknown) {
      return ModelImportResult(
        ok: false,
        format: format,
        error: 'Unsupported model file format: ${p.basename(request.inputPath)}. '
            'Supported: .l2rig.json, .inx, .inp, .model3.json, .moc3, Spine .json/.atlas, .psd',
      );
    }

    if (format == ModelSourceFormat.langRig) {
      return ModelImportResult(
        ok: true,
        format: format,
        modelId: deriveCleanModelId(request.inputPath),
        modelName: deriveDisplayName(request.inputPath),
        rigPath: inputFile.absolute.path,
        outDir: inputFile.parent.absolute.path,
      );
    }

    final cliScript = resolveCliScriptPath();
    if (cliScript == null) {
      return ModelImportResult(
        ok: false,
        format: format,
        error: 'Could not locate scripts/l2rig-cli.mjs relative to Studio executable or working directory.',
      );
    }

    // Resolve `.atlas` -> sibling Spine `.json` skeleton automatically
    var effectiveInput = inputFile.absolute.path;
    var effectiveAtlas = request.atlasPath;
    if (format == ModelSourceFormat.spine &&
        (effectiveInput.toLowerCase().endsWith('.atlas') ||
            effectiveInput.toLowerCase().endsWith('.atlas.txt'))) {
      effectiveAtlas ??= effectiveInput;
      final dir = inputFile.parent;
      final stem = deriveDisplayName(effectiveInput);
      final exactSibling = File(p.join(dir.path, '$stem.json'));
      if (await exactSibling.exists()) {
        effectiveInput = exactSibling.path;
      } else {
        // Scan directory for any Spine skeleton JSON
        String? foundJson;
        await for (final entity in dir.list()) {
          if (entity is File && entity.path.toLowerCase().endsWith('.json')) {
            if (detectModelFormat(entity.path) == ModelSourceFormat.spine) {
              foundJson = entity.path;
              break;
            }
          }
        }
        if (foundJson == null) {
          return ModelImportResult(
            ok: false,
            format: format,
            error: 'Selected a Spine .atlas file, but no matching Spine .json skeleton was found in ${dir.path}.',
          );
        }
        effectiveInput = foundJson;
      }
    }

    final modelId = (request.id != null && request.id!.trim().isNotEmpty)
        ? request.id!.trim()
        : deriveCleanModelId(effectiveInput);
    final modelName = (request.name != null && request.name!.trim().isNotEmpty)
        ? request.name!.trim()
        : deriveDisplayName(effectiveInput);
    final outDir = (request.outDir != null && request.outDir!.trim().isNotEmpty)
        ? request.outDir!.trim()
        : p.join(resolveDefaultImportRoot(), modelId);

    await Directory(outDir).create(recursive: true);

    final args = <String>[cliScript];
    if (format == ModelSourceFormat.cubismMoc3) {
      args.addAll([
        'import-moc3',
        effectiveInput,
        '--out',
        outDir,
        '--id',
        modelId,
        '--name',
        modelName,
        '--height',
        '${request.height.clamp(256, 4096)}',
        '--backend',
        request.backend.isNotEmpty ? request.backend : 'auto',
      ]);
      final extractorExe = resolveMoc3ExtractorPath();
      if (extractorExe != null) {
        args.addAll(['--extractor', extractorExe]);
      }
      if (request.cubismCorePath != null && request.cubismCorePath!.trim().isNotEmpty) {
        args.addAll(['--cubism-core', request.cubismCorePath!.trim()]);
      }
      if (request.nativeCanvas) args.add('--native-canvas');
      if (request.includeHidden) args.add('--include-hidden');
    } else if (format == ModelSourceFormat.spine) {
      args.addAll([
        'import-spine',
        effectiveInput,
        '--out',
        outDir,
        '--id',
        modelId,
        '--name',
        modelName,
        '--height',
        '${request.height.clamp(256, 4096)}',
      ]);
      if (effectiveAtlas != null && effectiveAtlas.trim().isNotEmpty) {
        args.addAll(['--atlas', effectiveAtlas.trim()]);
      }
      if (request.imagesDir != null && request.imagesDir!.trim().isNotEmpty) {
        args.addAll(['--images', request.imagesDir!.trim()]);
      }
      if (request.nativeCanvas) args.add('--native-canvas');
    } else if (format == ModelSourceFormat.inochi) {
      args.addAll([
        'import-inx',
        effectiveInput,
        '--out',
        outDir,
        '--id',
        modelId,
        '--name',
        modelName,
        '--height',
        '${request.height.clamp(256, 4096)}',
      ]);
      if (request.nativeCanvas) args.add('--native-canvas');
    } else if (format == ModelSourceFormat.psd) {
      args.addAll([
        'import-psd',
        effectiveInput,
        '--out',
        outDir,
        '--id',
        modelId,
        '--name',
        modelName,
      ]);
    }

    try {
      final proc = await Process.run(
        'node',
        args,
        workingDirectory: File(cliScript).parent.parent.path,
        stdoutEncoding: utf8,
        stderrEncoding: utf8,
      );
      if (proc.exitCode != 0) {
        final errText = '${proc.stderr}\n${proc.stdout}'.trim();
        return ModelImportResult(
          ok: false,
          format: format,
          error: errText.isNotEmpty
              ? errText
              : 'Importer exited with code ${proc.exitCode}',
        );
      }

      final stdoutStr = proc.stdout.toString().trim();
      Map<String, dynamic>? parsed;
      final jsonStart = stdoutStr.indexOf('{');
      if (jsonStart >= 0) {
        try {
          final decoded = jsonDecode(stdoutStr.substring(jsonStart));
          if (decoded is Map<String, dynamic>) parsed = decoded;
        } catch (_) {}
      }

      final rigPath = parsed?['rigPath']?.toString() ?? p.join(outDir, '$modelId.l2rig.json');
      final psdPath = parsed?['psdPath']?.toString() ?? p.join(outDir, '$modelId.psd');
      final reportPath = parsed?['reportPath']?.toString() ?? p.join(outDir, '$modelId.migration-report.json');
      final summary = parsed?['summary'] is Map
          ? Map<String, dynamic>.from(parsed!['summary'] as Map)
          : const <String, dynamic>{};
      final warnings = parsed?['warnings'] is List
          ? (parsed!['warnings'] as List).map((e) => e.toString()).toList()
          : const <String>[];

      if (!await File(rigPath).exists()) {
        return ModelImportResult(
          ok: false,
          format: format,
          error: 'Import finished but output manifest was not created: $rigPath',
        );
      }

      return ModelImportResult(
        ok: true,
        format: format,
        backend: parsed?['backend']?.toString(),
        modelId: parsed?['modelId']?.toString() ?? modelId,
        modelName: modelName,
        rigPath: rigPath,
        psdPath: psdPath,
        reportPath: reportPath,
        outDir: outDir,
        summary: summary,
        warnings: warnings,
      );
    } on ProcessException catch (e) {
      return ModelImportResult(
        ok: false,
        format: format,
        error: 'Failed to launch Node.js importer (ensure `node` is on PATH): ${e.message}',
      );
    } catch (e) {
      return ModelImportResult(
        ok: false,
        format: format,
        error: e.toString(),
      );
    }
  }

  /// Exports a LangRig v1 manifest (.l2rig.json + .psd) into an open-source
  /// Inochi2D `.inx` (Inochi Creator project) or `.inp` (Inochi Session puppet).
  Future<Map<String, dynamic>> exportInochiModel({
    required String inputPath,
    required String outPath,
    String format = 'inx',
    String? id,
    String? name,
    String? author,
    bool includePhysics = true,
    bool includeParams = true,
    bool includeExtMeta = true,
  }) async {
    final cliScript = resolveCliScriptPath();
    if (cliScript == null) {
      return {
        'ok': false,
        'error': 'Could not locate scripts/l2rig-cli.mjs relative to Studio executable or working directory.',
      };
    }
    final args = <String>[
      cliScript,
      'export-inx',
      inputPath,
      '--out',
      outPath,
      '--format',
      format.toLowerCase() == 'inp' ? 'inp' : 'inx',
    ];
    if (id != null && id.trim().isNotEmpty) args.addAll(['--id', id.trim()]);
    if (name != null && name.trim().isNotEmpty) args.addAll(['--name', name.trim()]);
    if (author != null && author.trim().isNotEmpty) args.addAll(['--author', author.trim()]);
    if (!includePhysics) args.add('--no-physics');
    if (!includeParams) args.add('--no-params');
    if (!includeExtMeta) args.add('--no-ext');

    try {
      final proc = await Process.run(
        'node',
        args,
        workingDirectory: File(cliScript).parent.parent.path,
        stdoutEncoding: utf8,
        stderrEncoding: utf8,
      );
      if (proc.exitCode != 0) {
        final errText = '${proc.stderr}\n${proc.stdout}'.trim();
        return {
          'ok': false,
          'error': errText.isNotEmpty ? errText : 'Inochi2D exporter exited with code ${proc.exitCode}',
        };
      }
      final stdoutStr = proc.stdout.toString().trim();
      final jsonStart = stdoutStr.indexOf('{');
      if (jsonStart >= 0) {
        final decoded = jsonDecode(stdoutStr.substring(jsonStart));
        if (decoded is Map<String, dynamic>) return decoded;
      }
      return {'ok': true, 'outPath': outPath, 'format': format};
    } catch (e) {
      return {'ok': false, 'error': e.toString()};
    }
  }

  /// Resolves the user-level external exporter plugin directory.
  static String resolveUserExportersRoot() {
    final env = Platform.environment;
    if (Platform.isWindows) {
      final base = (env['LOCALAPPDATA']?.trim().isNotEmpty == true)
          ? env['LOCALAPPDATA']!.trim()
          : (env['APPDATA']?.trim().isNotEmpty == true
              ? env['APPDATA']!.trim()
              : Directory.systemTemp.path);
      return p.join(base, 'QiTideLangRigStudio', 'exporters');
    }
    final home = env['HOME']?.trim().isNotEmpty == true
        ? env['HOME']!.trim()
        : Directory.systemTemp.path;
    return p.join(home, '.local', 'share', 'qitide_langrig_studio', 'exporters');
  }

  static void _collectPluginManifestsFromPath(String rawPath, Set<String> outSet) {
    final trimmed = rawPath.trim();
    if (trimmed.isEmpty) return;
    final type = FileSystemEntity.typeSync(trimmed);
    if (type == FileSystemEntityType.notFound) return;
    if (type == FileSystemEntityType.file) {
      if (trimmed.toLowerCase().endsWith('.json')) {
        outSet.add(p.normalize(File(trimmed).absolute.path));
      }
      return;
    }
    if (type != FileSystemEntityType.directory) return;

    final direct = File(p.join(trimmed, 'exporter.plugin.json'));
    if (direct.existsSync()) {
      outSet.add(p.normalize(direct.absolute.path));
    }

    try {
      for (final entity in Directory(trimmed).listSync(followLinks: false)) {
        if (entity is! Directory) continue;
        final name = p.basename(entity.path);
        if (name.startsWith('.') || name == 'node_modules' || name == 'build') {
          continue;
        }
        final cand = File(p.join(entity.path, 'exporter.plugin.json'));
        if (cand.existsSync()) {
          outSet.add(p.normalize(cand.absolute.path));
        }
      }
    } catch (_) {
      // Ignore unreadable directories
    }
  }

  static String? _resolvePluginExecutable(String manifestDir, String rawCommand) {
    final trimmed = rawCommand.trim();
    if (trimmed.isEmpty) return null;
    if (p.isAbsolute(trimmed)) {
      return File(trimmed).existsSync() ? trimmed : null;
    }
    if (trimmed.contains('/') || trimmed.contains('\\') || trimmed.startsWith('.')) {
      final abs = p.normalize(p.join(manifestDir, trimmed));
      return File(abs).existsSync() ? abs : null;
    }
    // Bare executable name on PATH (e.g. "node", "python")
    return trimmed;
  }

  static ExternalExporterPlugin? _parsePluginManifest(String manifestPath) {
    try {
      final raw = jsonDecode(File(manifestPath).readAsStringSync());
      if (raw is! Map<String, dynamic>) return null;
      final id = (raw['id'] ?? '').toString().trim();
      final command = (raw['command'] ?? '').toString().trim();
      if (id.isEmpty || command.isEmpty) return null;

      final manifestDir = p.dirname(manifestPath);
      String? effectiveCmd = _resolvePluginExecutable(manifestDir, command);
      final prefixArgs = <String>[];
      bool available = effectiveCmd != null;

      if (!available && raw['fallbackCommands'] is List) {
        final fbList = (raw['fallbackCommands'] as List).map((e) => e.toString()).toList();
        if (fbList.isNotEmpty) {
          final fbCmd = _resolvePluginExecutable(manifestDir, fbList.first);
          if (fbCmd != null) {
            effectiveCmd = fbCmd;
            for (final arg in fbList.skip(1)) {
              if (arg.contains('/') ||
                  arg.contains('\\') ||
                  arg.endsWith('.mjs') ||
                  arg.endsWith('.js') ||
                  arg.endsWith('.py')) {
                final cand = p.normalize(p.join(manifestDir, arg));
                prefixArgs.add(File(cand).existsSync() ? cand : arg);
              } else {
                prefixArgs.add(arg);
              }
            }
            available = true;
          }
        }
      }

      final options = <ExternalExporterOption>[];
      if (raw['options'] is List) {
        for (final item in raw['options'] as List) {
          if (item is! Map) continue;
          final key = (item['key'] ?? '').toString().trim();
          final flag = (item['flag'] ?? '').toString().trim();
          if (key.isEmpty || flag.isEmpty) continue;
          final rawType = (item['type'] ?? 'bool').toString();
          final type = (rawType == 'select' || rawType == 'string') ? rawType : 'bool';
          final label = (item['label'] ?? key).toString();
          final labelZh = (item['labelZh'] ?? label).toString();
          final choices = item['choices'] is List
              ? (item['choices'] as List).map((e) => e.toString()).toList()
              : const <String>[];
          options.add(ExternalExporterOption(
            key: key,
            type: type,
            label: label,
            labelZh: labelZh,
            flag: flag,
            invertBool: item['invertBool'] == true,
            choices: choices,
            defaultValue: item['default'],
          ));
        }
      }

      final name = (raw['name'] ?? id).toString().trim();
      final nameZh = (raw['nameZh'] ?? name).toString().trim();
      final description = (raw['description'] ?? '').toString();
      final descriptionZh = (raw['descriptionZh'] ?? description).toString();
      final outputType = raw['outputType'] == 'file' ? 'file' : 'directory';
      final defaultOutFolder = (raw['defaultOutFolder'] ?? '').toString().trim().isNotEmpty
          ? raw['defaultOutFolder'].toString().trim()
          : 'exported_${id.replaceAll(RegExp(r'[^a-zA-Z0-9_-]+'), '_')}';
      final args = raw['args'] is List
          ? (raw['args'] as List).map((e) => e.toString()).toList()
          : const <String>['--input', '{input}', '--out', '{outPath}'];

      return ExternalExporterPlugin(
        id: id,
        name: name.isNotEmpty ? name : id,
        nameZh: nameZh.isNotEmpty ? nameZh : name,
        description: description,
        descriptionZh: descriptionZh,
        outputType: outputType,
        defaultOutFolder: defaultOutFolder,
        manifestPath: manifestPath,
        manifestDir: manifestDir,
        command: command,
        effectiveCommand: effectiveCmd,
        commandPrefixArgs: prefixArgs,
        available: available,
        args: args,
        idFlag: (raw['idFlag'] ?? '').toString().trim(),
        nameFlag: (raw['nameFlag'] ?? '').toString().trim(),
        options: options,
      );
    } catch (_) {
      return null;
    }
  }

  /// Discovers locally installed external exporter plugins (`exporter.plugin.json`).
  List<ExternalExporterPlugin> discoverExternalExporters({List<String> extraPaths = const []}) {
    final manifestPaths = <String>{};

    for (final ep in extraPaths) {
      _collectPluginManifestsFromPath(ep, manifestPaths);
    }

    final envRaw = Platform.environment['LANGRIG_EXTERNAL_EXPORTERS'] ?? '';
    if (envRaw.trim().isNotEmpty) {
      final sep = Platform.isWindows ? ';' : ':';
      for (final seg in envRaw.split(sep)) {
        _collectPluginManifestsFromPath(seg, manifestPaths);
      }
    }

    final cliScript = resolveCliScriptPath();
    if (cliScript != null) {
      final repoRoot = File(cliScript).parent.parent.path;
      _collectPluginManifestsFromPath(p.join(repoRoot, 'exporters'), manifestPaths);
      final repoParent = Directory(repoRoot).parent.path;
      if (repoParent != repoRoot) {
        _collectPluginManifestsFromPath(repoParent, manifestPaths);
      }
    }

    final exeDir = File(Platform.resolvedExecutable).parent.path;
    _collectPluginManifestsFromPath(p.join(exeDir, 'exporters'), manifestPaths);
    _collectPluginManifestsFromPath(resolveUserExportersRoot(), manifestPaths);

    final byId = <String, ExternalExporterPlugin>{};
    for (final mp in manifestPaths) {
      final parsed = _parsePluginManifest(mp);
      if (parsed != null && !byId.containsKey(parsed.id)) {
        byId[parsed.id] = parsed;
      }
    }
    final list = byId.values.toList()..sort((a, b) => a.id.compareTo(b.id));
    return list;
  }

  /// Invokes a locally installed external exporter plugin discovered via `exporter.plugin.json`.
  Future<Map<String, dynamic>> runExternalExporter({
    required String pluginId,
    required String inputPath,
    required String outPath,
    String? id,
    String? name,
    Map<String, dynamic> options = const {},
    List<String> extraPaths = const [],
  }) async {
    final plugins = discoverExternalExporters(extraPaths: extraPaths);
    ExternalExporterPlugin? plugin;
    for (final pItem in plugins) {
      if (pItem.id == pluginId.trim()) {
        plugin = pItem;
        break;
      }
    }
    if (plugin == null) {
      return {
        'ok': false,
        'error': 'External exporter plugin not found: "$pluginId". '
            'Available: ${plugins.map((e) => e.id).join(', ')}',
      };
    }
    if (!plugin.available || plugin.effectiveCommand == null) {
      return {
        'ok': false,
        'pluginId': plugin.id,
        'error': 'External exporter "${plugin.id}" executable not found: ${plugin.command} '
            '(manifest: ${plugin.manifestPath})',
      };
    }

    final absInput = File(inputPath).absolute.path;
    final absOut = p.normalize(File(outPath).absolute.path);
    final outDir = plugin.outputType == 'directory' ? absOut : p.dirname(absOut);
    await Directory(outDir).create(recursive: true);

    final cleanId = (id ?? '').trim();
    final cleanName = (name ?? '').trim();

    String subst(String token) => token
        .replaceAll('{input}', absInput)
        .replaceAll('{outPath}', absOut)
        .replaceAll('{outDir}', outDir)
        .replaceAll('{id}', cleanId)
        .replaceAll('{name}', cleanName);

    final cliArgs = <String>[
      ...plugin.commandPrefixArgs,
      ...plugin.args.map(subst),
    ];

    if (plugin.idFlag.isNotEmpty && cleanId.isNotEmpty) {
      cliArgs.addAll([plugin.idFlag, cleanId]);
    }
    if (plugin.nameFlag.isNotEmpty && cleanName.isNotEmpty) {
      cliArgs.addAll([plugin.nameFlag, cleanName]);
    }

    for (final opt in plugin.options) {
      final val = options.containsKey(opt.key) ? options[opt.key] : opt.defaultValue;
      if (opt.type == 'bool') {
        final truthy = val == true;
        final shouldAdd = opt.invertBool ? !truthy : truthy;
        if (shouldAdd) cliArgs.add(opt.flag);
      } else if (val != null && val.toString().trim().isNotEmpty) {
        cliArgs.addAll([opt.flag, val.toString().trim()]);
      }
    }

    try {
      final proc = await Process.run(
        plugin.effectiveCommand!,
        cliArgs,
        workingDirectory: plugin.manifestDir,
        stdoutEncoding: utf8,
        stderrEncoding: utf8,
      );
      final stdoutStr = proc.stdout.toString().trim();
      final stderrStr = proc.stderr.toString().trim();
      if (proc.exitCode != 0) {
        final err = [stderrStr, stdoutStr].where((s) => s.isNotEmpty).join('\n');
        return {
          'ok': false,
          'pluginId': plugin.id,
          'exitCode': proc.exitCode,
          'error': err.isNotEmpty ? err : 'Plugin exited with code ${proc.exitCode}',
        };
      }
      Map<String, dynamic>? parsed;
      final jsonStart = stdoutStr.indexOf('{');
      if (jsonStart >= 0) {
        try {
          final decoded = jsonDecode(stdoutStr.substring(jsonStart));
          if (decoded is Map<String, dynamic>) parsed = decoded;
        } catch (_) {}
      }
      return {
        'ok': parsed?['ok'] != false,
        'pluginId': plugin.id,
        'pluginName': plugin.name,
        'outPath': parsed?['outPath'] ?? parsed?['outDir'] ?? absOut,
        ...?parsed,
        if (parsed == null && stdoutStr.isNotEmpty) 'stdout': stdoutStr,
      };
    } catch (e) {
      return {
        'ok': false,
        'pluginId': plugin.id,
        'error': e.toString(),
      };
    }
  }
}

class ExternalExporterOption {
  const ExternalExporterOption({
    required this.key,
    required this.type,
    required this.label,
    required this.labelZh,
    required this.flag,
    this.invertBool = false,
    this.choices = const [],
    this.defaultValue,
  });

  final String key;
  final String type; // bool | select | string
  final String label;
  final String labelZh;
  final String flag;
  final bool invertBool;
  final List<String> choices;
  final Object? defaultValue;

  Map<String, dynamic> toJson() => {
        'key': key,
        'type': type,
        'label': label,
        'labelZh': labelZh,
        'flag': flag,
        'invertBool': invertBool,
        if (choices.isNotEmpty) 'choices': choices,
        'default': ?defaultValue,
      };
}

class ExternalExporterPlugin {
  const ExternalExporterPlugin({
    required this.id,
    required this.name,
    required this.nameZh,
    required this.description,
    required this.descriptionZh,
    required this.outputType,
    required this.defaultOutFolder,
    required this.manifestPath,
    required this.manifestDir,
    required this.command,
    required this.effectiveCommand,
    required this.commandPrefixArgs,
    required this.available,
    required this.args,
    required this.idFlag,
    required this.nameFlag,
    required this.options,
  });

  final String id;
  final String name;
  final String nameZh;
  final String description;
  final String descriptionZh;
  final String outputType; // directory | file
  final String defaultOutFolder;
  final String manifestPath;
  final String manifestDir;
  final String command;
  final String? effectiveCommand;
  final List<String> commandPrefixArgs;
  final bool available;
  final List<String> args;
  final String idFlag;
  final String nameFlag;
  final List<ExternalExporterOption> options;

  Map<String, dynamic> toJson() => {
        'id': id,
        'name': name,
        'nameZh': nameZh,
        'description': description,
        'descriptionZh': descriptionZh,
        'outputType': outputType,
        'defaultOutFolder': defaultOutFolder,
        'manifestPath': manifestPath,
        'command': command,
        'available': available,
        'options': options.map((o) => o.toJson()).toList(),
      };
}
