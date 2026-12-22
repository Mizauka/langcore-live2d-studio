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
        ModelSourceFormat.langRig => zh ? 'LangRig 原生 (.l2rig.json)' : 'LangRig Native (.l2rig.json)',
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
  if (lower.endsWith('.l2rig.json')) return ModelSourceFormat.langRig;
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
}
