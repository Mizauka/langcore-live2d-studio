import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:langrig_domain/langrig_domain.dart';
import 'package:path/path.dart' as p;

void _expect(bool cond, String msg) {
  if (!cond) {
    throw StateError('ASSERTION FAILED: $msg');
  }
}

Future<void> main() async {
  // 1. Pure-Dart PKZIP STORE/DEFLATE + CRC32 + path traversal safety
  final zipBytes = LangRigZipCodec.encode({
    'manifest.json': Uint8List.fromList(utf8.encode('{"schema":"langrig/2.0","name":"亓月"}')),
    'artwork/main.psd': Uint8List.fromList(utf8.encode('8BPS_DUMMY_PAYLOAD' * 32)),
  });
  _expect(LangRigZipCodec.isZipBytes(zipBytes), 'Encoded ZIP magic');
  final decoded = LangRigZipCodec.decode(zipBytes);
  _expect(decoded.length == 2, 'ZIP entry count');
  _expect(jsonDecode(utf8.decode(decoded['manifest.json']!))['name'] == '亓月', 'UTF-8 ZIP decode');

  bool rejectedTraversal = false;
  try {
    LangRigZipCodec.encode({'../evil.json': Uint8List.fromList([1, 2, 3])});
  } on FormatException {
    rejectedTraversal = true;
  }
  _expect(rejectedTraversal, 'Reject path traversal');

  // 2. RigDocumentSession: Validation, Undo/Redo, Agent Proposals, Semantic Diff & Atomic Save
  final tmpDir = Directory.systemTemp.createTempSync('langrig_domain_test_');
  try {
    final pkgDir = p.join(tmpDir.path, 'sample_v2');
    Directory(p.join(pkgDir, 'rig')).createSync(recursive: true);
    Directory(p.join(pkgDir, 'artwork')).createSync(recursive: true);
    File(p.join(pkgDir, 'artwork', 'main.psd')).writeAsBytesSync(utf8.encode('8BPS_FAKE'));
    File(p.join(pkgDir, 'manifest.json')).writeAsStringSync(jsonEncode({
      'schema': 'langrig/2.0',
      'id': 'sample_v2',
      'name': 'Sample V2',
      'version': '2.0.0',
      'canvas': {'width': 512, 'height': 512, 'origin': 'top-left'},
      'artwork': {'primary': 'artwork/main.psd'},
      'entrypoints': {'graph': 'rig/graph.json', 'params': 'rig/params.json'},
    }));
    File(p.join(pkgDir, 'rig', 'graph.json')).writeAsStringSync(jsonEncode({
      'schema': 'langrig.graph/2.0',
      'nodes': [
        {'id': 'Root', 'type': 'group', 'parentId': null, 'opacity': 1.0},
        {'id': 'Face', 'type': 'mesh_part', 'parentId': 'Root', 'opacity': 1.0, 'blendMode': 'multiply'},
      ],
    }));
    File(p.join(pkgDir, 'rig', 'params.json')).writeAsStringSync(jsonEncode({
      'schema': 'langrig.params/2.0',
      'parameters': [
        {'id': 'ParamAngleX', 'min': -30, 'default': 0, 'max': 30},
      ],
      'bindings': [
        {
          'id': 'b1',
          'targetNodeId': 'Face',
          'property': 'translateX',
          'inputs': ['ParamAngleX'],
          'keyforms': [{'coords': [0], 'value': 0}],
        },
      ],
    }));

    final zipOut = p.join(tmpDir.path, 'sample.l2rig');
    final packed = RigDocumentSession.packDirectory(pkgDir, zipOut);
    _expect(packed['ok'] == true, 'packDirectory succeeded');

    final session = RigDocumentSession.open(zipOut);
    final val = session.validate();
    _expect(val.ok, 'Validation passed: ${val.errors}');
    _expect(val.nodeCount == 2 && val.paramCount == 1, 'Node & param counts');

    // User edit + Undo + Redo
    final tx1 = session.applyDotPathEdit(
      targetFile: 'rig/graph.json',
      dotPath: 'nodes.Face.opacity',
      value: 0.5,
      source: 'user',
      label: 'Set Face opacity 0.5',
    );
    _expect(tx1.diffs.length == 1, 'Recorded 1 semantic diff');
    _expect(session.canUndo, 'canUndo is true');
    _expect((session.readJsonMap('rig/graph.json')!['nodes'] as List)[1]['opacity'] == 0.5, 'Applied value');

    session.undo();
    _expect((session.readJsonMap('rig/graph.json')!['nodes'] as List)[1]['opacity'] == 1.0, 'Undo restored 1.0');
    _expect(session.canRedo, 'canRedo is true');
    session.redo();
    _expect((session.readJsonMap('rig/graph.json')!['nodes'] as List)[1]['opacity'] == 0.5, 'Redo restored 0.5');

    // Agent proposal -> Workspace review -> Approve -> Atomic save -> Package diff
    final prop = session.proposeAgentEdit(
      targetFile: 'rig/graph.json',
      dotPath: 'nodes.Face.blendMode',
      newValue: 'glow',
      summary: 'Agent suggests glow blendMode on Face',
    );
    _expect(prop.diffs.length == 1 && prop.diffs.first.after == 'glow', 'Proposal diff preview');
    final approved = session.approveProposal(prop.id);
    _expect(approved != null && approved.source == 'agent', 'Proposal approved as agent transaction');

    final savedZip = p.join(tmpDir.path, 'sample_edited.l2rig');
    session.saveAtomic(targetPath: savedZip);
    final pkgDiffs = RigDocumentSession.diffPackages(zipOut, savedZip);
    _expect(pkgDiffs.length == 2, 'Package diff detects opacity & blendMode changes (got ${pkgDiffs.length})');

    // 3. Unified ExtensionHost (plugin.json v1 + legacy exporter.plugin.json)
    final extDir = p.join(tmpDir.path, 'exts', 'demo_v1');
    Directory(extDir).createSync(recursive: true);
    File(p.join(extDir, 'plugin.json')).writeAsStringSync(jsonEncode({
      'schema': 'langrig-plugin/1.0',
      'id': 'demo-v1-ext',
      'name': 'Demo V1 Extension',
      'nameZh': '演示 V1 扩展',
      'version': '1.0.0',
      'permissions': ['read_model', 'write_output'],
      'capabilities': [
        {
          'id': 'demo-export',
          'type': 'codec.export',
          'runtime': {'mode': 'cli-oneshot', 'command': 'cmd'},
          'options': [
            {'key': 'quality', 'type': 'select', 'choices': ['low', 'high'], 'default': 'high'},
          ],
        },
      ],
    }));
    const host = ExtensionHost();
    final discovered = host.discoverPlugins(extraPaths: [p.join(tmpDir.path, 'exts')]);
    _expect(discovered.any((e) => e.id == 'demo-v1-ext' && !e.isLegacyFormat), 'Discovered plugin.json v1');

    // 4. AgentOrchestrator triggers & semantic state
    final orch = AgentOrchestrator();
    orch.setSemanticState('thinking');
    _expect(orch.semanticState == 'thinking', 'Semantic state updated');
    _expect(orch.matchEvent('chat_mention').isNotEmpty, 'Default trigger matched');

    stdout.writeln('[OK] All pure-Dart langrig_domain tests passed!');
  } finally {
    tmpDir.deleteSync(recursive: true);
  }
}
