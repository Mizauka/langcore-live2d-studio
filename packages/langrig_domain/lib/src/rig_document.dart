import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:path/path.dart' as p;

import 'zip_codec.dart';

const Set<String> kValidBlendModes = {
  'auto',
  'normal',
  'darken',
  'multiply',
  'color_burn',
  'linear_burn',
  'darker_color',
  'lighten',
  'screen',
  'color_dodge',
  'linear_dodge',
  'lighter_color',
  'glow',
  'overlay',
  'soft_light',
  'hard_light',
  'vivid_light',
  'linear_light',
  'pin_light',
  'hard_mix',
  'difference',
  'exclusion',
  'subtract',
  'divide',
  'hue',
  'saturation',
  'color',
  'luminosity',
};

class SemanticDiffEntry {
  const SemanticDiffEntry({
    required this.path,
    required this.kind,
    this.before,
    this.after,
  });

  final String path;
  final String kind; // added | removed | changed
  final Object? before;
  final Object? after;

  Map<String, dynamic> toJson() => {
        'path': path,
        'kind': kind,
        'before': before,
        'after': after,
      };
}

class RigValidationResult {
  const RigValidationResult({
    required this.ok,
    required this.isArchive,
    this.id,
    this.name,
    this.nodeCount = 0,
    this.paramCount = 0,
    this.entryCount = 0,
    this.errors = const [],
  });

  final bool ok;
  final bool isArchive;
  final String? id;
  final String? name;
  final int nodeCount;
  final int paramCount;
  final int entryCount;
  final List<String> errors;

  Map<String, dynamic> toJson() => {
        'ok': ok,
        'isArchive': isArchive,
        'id': id,
        'name': name,
        'nodeCount': nodeCount,
        'paramCount': paramCount,
        'entryCount': entryCount,
        'errors': errors,
      };
}

/// Represents a single reversible document mutation from either a human user or an AI Agent.
class RigTransaction {
  const RigTransaction({
    required this.id,
    required this.timestamp,
    required this.source,
    required this.label,
    required this.targetFile,
    required this.beforeJson,
    required this.afterJson,
    required this.diffs,
  });

  final String id;
  final DateTime timestamp;
  final String source; // user | agent
  final String label;
  final String targetFile;
  final String beforeJson;
  final String afterJson;
  final List<SemanticDiffEntry> diffs;

  Map<String, dynamic> toJson() => {
        'id': id,
        'timestamp': timestamp.toIso8601String(),
        'source': source,
        'label': label,
        'targetFile': targetFile,
        'diffCount': diffs.length,
        'diffs': diffs.map((d) => d.toJson()).toList(),
      };
}

/// Pending AI Agent proposal shown in Workspace before user approval or auto-apply.
class PendingAgentProposal {
  const PendingAgentProposal({
    required this.id,
    required this.createdAt,
    required this.summary,
    required this.targetFile,
    required this.dotPath,
    required this.newValue,
    required this.diffs,
  });

  final String id;
  final DateTime createdAt;
  final String summary;
  final String targetFile;
  final String dotPath;
  final Object? newValue;
  final List<SemanticDiffEntry> diffs;

  Map<String, dynamic> toJson() => {
        'id': id,
        'createdAt': createdAt.toIso8601String(),
        'summary': summary,
        'targetFile': targetFile,
        'dotPath': dotPath,
        'newValue': newValue,
        'diffs': diffs.map((d) => d.toJson()).toList(),
      };
}

/// Pure-Dart isomorphic LangRig v2 package & Undo/Redo editing session.
/// Works identically on single-file `.l2rig` ZIP archives and unpacked directories.
class RigDocumentSession {
  RigDocumentSession._({
    required this.rootPath,
    required this.isArchive,
    required Map<String, Uint8List> files,
  }) : _files = files;

  final String rootPath;
  final bool isArchive;
  final Map<String, Uint8List> _files;

  final List<RigTransaction> _undoStack = [];
  final List<RigTransaction> _redoStack = [];
  final List<PendingAgentProposal> _pendingProposals = [];
  int _txSeq = 0;
  bool _dirty = false;

  bool get dirty => _dirty;
  bool get canUndo => _undoStack.isNotEmpty;
  bool get canRedo => _redoStack.isNotEmpty;
  List<RigTransaction> get history => List.unmodifiable(_undoStack);
  List<PendingAgentProposal> get pendingProposals => List.unmodifiable(_pendingProposals);
  Iterable<String> get entryNames => _files.keys;

  static RigDocumentSession open(String packagePath) {
    final abs = p.normalize(File(packagePath).absolute.path);
    final type = FileSystemEntity.typeSync(abs);
    if (type == FileSystemEntityType.directory) {
      return RigDocumentSession._(
        rootPath: abs,
        isArchive: false,
        files: _readDirectoryRecursive(abs),
      );
    }
    if (type == FileSystemEntityType.file) {
      if (p.basename(abs).toLowerCase() == 'manifest.json') {
        final dir = p.dirname(abs);
        return RigDocumentSession._(
          rootPath: dir,
          isArchive: false,
          files: _readDirectoryRecursive(dir),
        );
      }
      final bytes = File(abs).readAsBytesSync();
      return RigDocumentSession._(
        rootPath: abs,
        isArchive: true,
        files: LangRigZipCodec.decode(bytes),
      );
    }
    throw FileSystemException('LangRig v2 package not found', abs);
  }

  static Map<String, Uint8List> _readDirectoryRecursive(String rootDir) {
    final out = <String, Uint8List>{};
    for (final entity in Directory(rootDir).listSync(recursive: true, followLinks: false)) {
      if (entity is! File) continue;
      final rel = p.relative(entity.path, from: rootDir).replaceAll('\\', '/');
      if (rel.startsWith('cache/') || rel.startsWith('.cache/') || rel.endsWith('.DS_Store')) {
        continue;
      }
      final safe = LangRigZipCodec.normalizeSafeRelPath(rel);
      if (safe != null) {
        out[safe] = entity.readAsBytesSync();
      }
    }
    return out;
  }

  static Map<String, dynamic> packDirectory(String dirPath, String outZipPath) {
    final absDir = p.normalize(Directory(dirPath).absolute.path);
    final absOut = p.normalize(File(outZipPath).absolute.path);
    if (!File(p.join(absDir, 'manifest.json')).existsSync()) {
      throw FormatException('Missing manifest.json in $absDir');
    }
    final files = _readDirectoryRecursive(absDir);
    final zipBytes = LangRigZipCodec.encode(files);
    Directory(p.dirname(absOut)).createSync(recursive: true);
    final tmp = File('$absOut.tmp');
    tmp.writeAsBytesSync(zipBytes, flush: true);
    tmp.renameSync(absOut);
    return {
      'ok': true,
      'outPath': absOut,
      'entryCount': files.length,
      'bytes': zipBytes.length,
    };
  }

  static Map<String, dynamic> unpackArchive(String zipPath, String outDir) {
    final absZip = p.normalize(File(zipPath).absolute.path);
    final absOut = p.normalize(Directory(outDir).absolute.path);
    final files = LangRigZipCodec.decode(File(absZip).readAsBytesSync());
    Directory(absOut).createSync(recursive: true);
    for (final entry in files.entries) {
      final dst = File(p.joinAll([absOut, ...entry.key.split('/')]));
      dst.parent.createSync(recursive: true);
      dst.writeAsBytesSync(entry.value, flush: true);
    }
    return {
      'ok': true,
      'outDir': absOut,
      'entryCount': files.length,
    };
  }

  bool hasEntry(String relPath) {
    final safe = LangRigZipCodec.normalizeSafeRelPath(relPath);
    return safe != null && _files.containsKey(safe);
  }

  Uint8List? readBytes(String relPath) {
    final safe = LangRigZipCodec.normalizeSafeRelPath(relPath);
    return safe != null ? _files[safe] : null;
  }

  Map<String, dynamic>? readJsonMap(String relPath) {
    final bytes = readBytes(relPath);
    if (bytes == null) return null;
    final decoded = jsonDecode(utf8.decode(bytes));
    return decoded is Map<String, dynamic> ? decoded : null;
  }

  RigValidationResult validate() {
    final errors = <String>[];
    Map<String, dynamic>? reqJson(String rel) {
      final b = readBytes(rel);
      if (b == null) {
        errors.add('Missing required entry: $rel');
        return null;
      }
      try {
        final d = jsonDecode(utf8.decode(b));
        if (d is Map<String, dynamic>) return d;
        errors.add('Expected JSON object in $rel');
        return null;
      } catch (e) {
        errors.add('Invalid JSON in $rel: $e');
        return null;
      }
    }

    final manifest = reqJson('manifest.json');
    if (manifest == null) {
      return RigValidationResult(ok: false, isArchive: isArchive, entryCount: _files.length, errors: errors);
    }
    if (manifest['schema'] != 'langrig/2.0') {
      errors.add('manifest.schema must be "langrig/2.0", got ${manifest['schema']}');
    }
    final id = manifest['id']?.toString();
    final name = manifest['name']?.toString();
    if (id == null || id.isEmpty) errors.add('manifest.id must be non-empty');

    final canvas = manifest['canvas'];
    if (canvas is! Map ||
        (canvas['width'] as num? ?? 0) < 16 ||
        (canvas['height'] as num? ?? 0) < 16) {
      errors.add('manifest.canvas width/height must be >= 16');
    }

    final artwork = manifest['artwork'];
    if (artwork is Map && artwork['primary'] is String) {
      final psdRel = artwork['primary'] as String;
      if (!hasEntry(psdRel)) errors.add('Missing artwork.primary: $psdRel');
    }

    final ep = manifest['entrypoints'];
    if (ep is! Map || ep['graph'] is! String || ep['params'] is! String) {
      errors.add('manifest.entrypoints.graph and params are required');
      return RigValidationResult(
        ok: false,
        isArchive: isArchive,
        id: id,
        name: name,
        entryCount: _files.length,
        errors: errors,
      );
    }

    final graph = reqJson(ep['graph'] as String);
    final paramsDoc = reqJson(ep['params'] as String);

    final nodeIds = <String>{};
    if (graph != null) {
      if (graph['schema'] != 'langrig.graph/2.0') {
        errors.add('graph.schema must be "langrig.graph/2.0"');
      }
      final nodes = graph['nodes'];
      if (nodes is! List || nodes.isEmpty) {
        errors.add('graph.nodes must be a non-empty array');
      } else {
        for (final n in nodes) {
          if (n is! Map) continue;
          final nid = n['id']?.toString() ?? '';
          if (nid.isEmpty) {
            errors.add('graph node missing id');
          } else if (!nodeIds.add(nid)) {
            errors.add('Duplicate node id: $nid');
          }
          final bm = n['blendMode']?.toString();
          if (bm != null && bm.isNotEmpty && !kValidBlendModes.contains(bm)) {
            errors.add('Node "$nid" has invalid blendMode "$bm"');
          }
        }
        for (final n in nodes) {
          if (n is! Map) continue;
          final nid = n['id']?.toString() ?? '';
          final pid = n['parentId']?.toString();
          if (pid != null && pid.isNotEmpty && !nodeIds.contains(pid)) {
            errors.add('Node "$nid" references unknown parentId "$pid"');
          }
          final cb = n['clipBy'];
          final clips = cb is List ? cb.map((e) => e.toString()) : (cb is String && cb.isNotEmpty ? [cb] : const <String>[]);
          for (final c in clips) {
            if (!nodeIds.contains(c)) errors.add('Node "$nid" clipBy references unknown node "$c"');
          }
        }
      }
    }

    final paramIds = <String>{};
    if (paramsDoc != null) {
      if (paramsDoc['schema'] != 'langrig.params/2.0') {
        errors.add('params.schema must be "langrig.params/2.0"');
      }
      final pList = paramsDoc['parameters'];
      if (pList is List) {
        for (final item in pList) {
          if (item is! Map) continue;
          final pid = item['id']?.toString() ?? '';
          if (pid.isEmpty) {
            errors.add('parameter missing id');
          } else {
            paramIds.add(pid);
          }
          final mn = (item['min'] as num?)?.toDouble();
          final df = (item['default'] as num?)?.toDouble();
          final mx = (item['max'] as num?)?.toDouble();
          if (mn == null || df == null || mx == null || !(mn <= df && df <= mx)) {
            errors.add('Parameter "$pid" violates min <= default <= max');
          }
        }
      }
      final bList = paramsDoc['bindings'];
      if (bList is List) {
        for (final b in bList) {
          if (b is! Map) continue;
          final bid = b['id']?.toString() ?? '';
          final target = b['targetNodeId']?.toString() ?? '';
          if (!nodeIds.contains(target)) {
            errors.add('Binding "$bid" targets unknown node "$target"');
          }
          final inputs = b['inputs'];
          if (inputs is List) {
            for (final inp in inputs) {
              if (!paramIds.contains(inp.toString())) {
                errors.add('Binding "$bid" references unknown param "$inp"');
              }
            }
          }
        }
      }
    }

    return RigValidationResult(
      ok: errors.isEmpty,
      isArchive: isArchive,
      id: id,
      name: name,
      nodeCount: nodeIds.length,
      paramCount: paramIds.length,
      entryCount: _files.length,
      errors: errors,
    );
  }

  /// Applies a dot-path edit to an internal JSON entry, recording a full Undo/Redo transaction!
  RigTransaction applyDotPathEdit({
    required String targetFile,
    required String dotPath,
    required Object? value,
    String source = 'user',
    String? label,
  }) {
    final safe = LangRigZipCodec.normalizeSafeRelPath(targetFile);
    if (safe == null || !_files.containsKey(safe)) {
      throw ArgumentError('Target JSON entry not found: $targetFile');
    }
    final beforeStr = utf8.decode(_files[safe]!);
    final beforeObj = jsonDecode(beforeStr);
    final afterObj = jsonDecode(beforeStr);
    if (afterObj is! Map<String, dynamic>) {
      throw FormatException('Target entry is not a JSON object: $safe');
    }

    _setByDotPath(afterObj, dotPath, value);
    final afterStr = '${const JsonEncoder.withIndent('  ').convert(afterObj)}\n';
    final diffs = computeSemanticDiff(beforeObj, afterObj, prefix: '$safe:');

    _files[safe] = Uint8List.fromList(utf8.encode(afterStr));
    _dirty = true;
    _redoStack.clear();

    final tx = RigTransaction(
      id: 'tx_${++_txSeq}',
      timestamp: DateTime.now(),
      source: source,
      label: label ?? '$dotPath = $value',
      targetFile: safe,
      beforeJson: beforeStr,
      afterJson: afterStr,
      diffs: diffs,
    );
    _undoStack.add(tx);
    return tx;
  }

  /// Enqueues an AI Agent proposed edit with previewable semantic Diff for Workspace review.
  PendingAgentProposal proposeAgentEdit({
    required String targetFile,
    required String dotPath,
    required Object? newValue,
    required String summary,
  }) {
    final safe = LangRigZipCodec.normalizeSafeRelPath(targetFile);
    if (safe == null || !_files.containsKey(safe)) {
      throw ArgumentError('Target JSON entry not found: $targetFile');
    }
    final beforeObj = jsonDecode(utf8.decode(_files[safe]!));
    final previewObj = jsonDecode(utf8.decode(_files[safe]!));
    if (previewObj is Map<String, dynamic>) {
      _setByDotPath(previewObj, dotPath, newValue);
    }
    final proposal = PendingAgentProposal(
      id: 'prop_${++_txSeq}',
      createdAt: DateTime.now(),
      summary: summary,
      targetFile: safe,
      dotPath: dotPath,
      newValue: newValue,
      diffs: computeSemanticDiff(beforeObj, previewObj, prefix: '$safe:'),
    );
    _pendingProposals.add(proposal);
    return proposal;
  }

  RigTransaction? approveProposal(String proposalId) {
    final idx = _pendingProposals.indexWhere((e) => e.id == proposalId);
    if (idx < 0) return null;
    final prop = _pendingProposals.removeAt(idx);
    return applyDotPathEdit(
      targetFile: prop.targetFile,
      dotPath: prop.dotPath,
      value: prop.newValue,
      source: 'agent',
      label: prop.summary,
    );
  }

  bool rejectProposal(String proposalId) {
    final before = _pendingProposals.length;
    _pendingProposals.removeWhere((e) => e.id == proposalId);
    return _pendingProposals.length != before;
  }

  RigTransaction? undo() {
    if (_undoStack.isEmpty) return null;
    final tx = _undoStack.removeLast();
    _files[tx.targetFile] = Uint8List.fromList(utf8.encode(tx.beforeJson));
    _redoStack.add(tx);
    _dirty = true;
    return tx;
  }

  RigTransaction? redo() {
    if (_redoStack.isEmpty) return null;
    final tx = _redoStack.removeLast();
    _files[tx.targetFile] = Uint8List.fromList(utf8.encode(tx.afterJson));
    _undoStack.add(tx);
    _dirty = true;
    return tx;
  }

  /// Atomically writes the edited package back to disk (repacking `.l2rig` ZIP or updating folder).
  void saveAtomic({String? targetPath}) {
    final dest = targetPath != null ? p.normalize(File(targetPath).absolute.path) : rootPath;
    if (isArchive || dest.toLowerCase().endsWith('.l2rig')) {
      final zipBytes = LangRigZipCodec.encode(_files);
      Directory(p.dirname(dest)).createSync(recursive: true);
      final tmp = File('$dest.tmp');
      tmp.writeAsBytesSync(zipBytes, flush: true);
      tmp.renameSync(dest);
    } else {
      Directory(dest).createSync(recursive: true);
      for (final entry in _files.entries) {
        final f = File(p.joinAll([dest, ...entry.key.split('/')]));
        f.parent.createSync(recursive: true);
        final tmp = File('${f.path}.tmp');
        tmp.writeAsBytesSync(entry.value, flush: true);
        tmp.renameSync(f.path);
      }
    }
    _dirty = false;
  }

  static List<SemanticDiffEntry> computeSemanticDiff(
    Object? a,
    Object? b, {
    String prefix = '',
  }) {
    final out = <SemanticDiffEntry>[];
    _diffWalk(a, b, prefix, out);
    return out;
  }

  static List<SemanticDiffEntry> diffPackages(String pathA, String pathB) {
    final a = RigDocumentSession.open(pathA);
    final b = RigDocumentSession.open(pathB);
    final out = <SemanticDiffEntry>[];
    final allKeys = <String>{...a.entryNames, ...b.entryNames}.toList()..sort();
    for (final k in allKeys) {
      final ba = a.readBytes(k);
      final bb = b.readBytes(k);
      if (ba == null && bb != null) {
        out.add(SemanticDiffEntry(path: k, kind: 'added', after: '${bb.length} bytes'));
      } else if (ba != null && bb == null) {
        out.add(SemanticDiffEntry(path: k, kind: 'removed', before: '${ba.length} bytes'));
      } else if (ba != null && bb != null) {
        if (k.endsWith('.json')) {
          final ja = jsonDecode(utf8.decode(ba));
          final jb = jsonDecode(utf8.decode(bb));
          _diffWalk(ja, jb, '$k:', out);
        } else if (LangRigZipCodec.crc32(ba) != LangRigZipCodec.crc32(bb) || ba.length != bb.length) {
          out.add(SemanticDiffEntry(
            path: k,
            kind: 'changed',
            before: '${ba.length} bytes',
            after: '${bb.length} bytes',
          ));
        }
      }
    }
    return out;
  }

  static void _diffWalk(Object? a, Object? b, String path, List<SemanticDiffEntry> out) {
    if (a is Map && b is Map) {
      final keys = <String>{...a.keys.map((e) => e.toString()), ...b.keys.map((e) => e.toString())}.toList()..sort();
      for (final k in keys) {
        final nextPath = path.isEmpty || path.endsWith(':') ? '$path$k' : '$path.$k';
        if (!a.containsKey(k)) {
          out.add(SemanticDiffEntry(path: nextPath, kind: 'added', after: b[k]));
        } else if (!b.containsKey(k)) {
          out.add(SemanticDiffEntry(path: nextPath, kind: 'removed', before: a[k]));
        } else {
          _diffWalk(a[k], b[k], nextPath, out);
        }
      }
      return;
    }
    if (a is List && b is List) {
      final maxLen = a.length > b.length ? a.length : b.length;
      for (int i = 0; i < maxLen; i++) {
        final nextPath = '$path[$i]';
        if (i >= a.length) {
          out.add(SemanticDiffEntry(path: nextPath, kind: 'added', after: b[i]));
        } else if (i >= b.length) {
          out.add(SemanticDiffEntry(path: nextPath, kind: 'removed', before: a[i]));
        } else {
          _diffWalk(a[i], b[i], nextPath, out);
        }
      }
      return;
    }
    if (a != b) {
      out.add(SemanticDiffEntry(path: path, kind: 'changed', before: a, after: b));
    }
  }

  static void _setByDotPath(Map<String, dynamic> root, String dotPath, Object? value) {
    final segs = dotPath.split('.').where((s) => s.isNotEmpty).toList();
    if (segs.isEmpty) throw ArgumentError('Empty dotPath');
    dynamic cur = root;
    for (int i = 0; i + 1 < segs.length; i++) {
      final seg = segs[i];
      if (cur is List) {
        dynamic found;
        for (final item in cur) {
          if (item is Map && item['id']?.toString() == seg) {
            found = item;
            break;
          }
        }
        if (found == null) {
          final idx = int.tryParse(seg);
          if (idx != null && idx >= 0 && idx < cur.length) found = cur[idx];
        }
        if (found == null) throw ArgumentError('Array segment not found: $seg');
        cur = found;
      } else if (cur is Map<String, dynamic>) {
        if (cur[seg] is! Map && cur[seg] is! List) {
          cur[seg] = <String, dynamic>{};
        }
        cur = cur[seg];
      } else {
        throw ArgumentError('Non-container segment: $seg');
      }
    }
    final last = segs.last;
    if (cur is List) {
      final idx = int.tryParse(last);
      if (idx == null || idx < 0 || idx >= cur.length) {
        throw ArgumentError('Invalid array index: $last');
      }
      cur[idx] = value;
    } else if (cur is Map<String, dynamic>) {
      cur[last] = value;
    } else {
      throw ArgumentError('Cannot set property "$last" on non-object');
    }
  }
}
