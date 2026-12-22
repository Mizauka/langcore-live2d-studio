import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:langrig_domain/langrig_domain.dart';

String? _flag(List<String> args, String name) {
  for (int i = 0; i < args.length; i++) {
    if (args[i] == name && i + 1 < args.length) return args[i + 1];
    if (args[i].startsWith('$name=')) return args[i].substring(name.length + 1);
  }
  return null;
}

Map<String, dynamic> _parseOpts(List<String> args) {
  final out = <String, dynamic>{};
  for (int i = 0; i < args.length; i++) {
    String? expr;
    if (args[i] == '--opt' && i + 1 < args.length) {
      expr = args[++i];
    } else if (args[i].startsWith('--opt=')) {
      expr = args[i].substring(6);
    }
    if (expr == null) continue;
    final eq = expr.indexOf('=');
    if (eq <= 0) continue;
    final k = expr.substring(0, eq).trim();
    final raw = expr.substring(eq + 1).trim();
    if (raw == 'true') {
      out[k] = true;
    } else if (raw == 'false') {
      out[k] = false;
    } else if (num.tryParse(raw) != null) {
      out[k] = num.parse(raw);
    } else {
      out[k] = raw;
    }
  }
  return out;
}

void _printUsage() {
  stdout.writeln('''
LangRig v2 Native CLI & MCP Server (Pure Dart AOT — Zero Node.js Dependency)

Commands:
  langrig validate <model.l2rig|dir>
  langrig pack     <dir> --out <model.l2rig>
  langrig unpack   <model.l2rig> --out <dir>
  langrig diff     <a.l2rig|dir> <b.l2rig|dir>
  langrig plugins  [--extra <dir>]
  langrig export   --plugin <id> --input <model> --out <dir|file> [--id <id>] [--name <name>] [--opt k=v ...]
  langrig mcp      (Zero-dependency stdio MCP 2024-11-05 server)
''');
}

Future<void> _runMcpServer() async {
  const host = ExtensionHost();
  final tools = <Map<String, dynamic>>[
    {
      'name': 'rig_validate_v2',
      'description': 'Validate a LangRig v2 (.l2rig ZIP archive or isomorphic directory) package.',
      'inputSchema': {
        'type': 'object',
        'properties': {
          'path': {'type': 'string'},
        },
        'required': ['path'],
      },
    },
    {
      'name': 'rig_diff_v2',
      'description': 'Compute semantic diff between two LangRig v2 (.l2rig or directory) packages.',
      'inputSchema': {
        'type': 'object',
        'properties': {
          'pathA': {'type': 'string'},
          'pathB': {'type': 'string'},
        },
        'required': ['pathA', 'pathB'],
      },
    },
    {
      'name': 'rig_list_plugins',
      'description': 'Discover installed LangRig v1 plugin.json & legacy exporter plugins across all 5 capability slots.',
      'inputSchema': {'type': 'object', 'properties': {}},
    },
    {
      'name': 'rig_run_plugin',
      'description': 'Execute a discovered CLI plugin capability (e.g. codec.export / codec.import).',
      'inputSchema': {
        'type': 'object',
        'properties': {
          'pluginId': {'type': 'string'},
          'inputPath': {'type': 'string'},
          'outPath': {'type': 'string'},
          'id': {'type': 'string'},
          'name': {'type': 'string'},
          'options': {'type': 'object'},
        },
        'required': ['pluginId', 'inputPath', 'outPath'],
      },
    },
  ];

  await for (final line in stdin.transform(utf8.decoder).transform(const LineSplitter())) {
    if (line.trim().isEmpty) continue;
    dynamic msg;
    try {
      msg = jsonDecode(line);
    } catch (_) {
      continue;
    }
    if (msg is! Map<String, dynamic>) continue;
    final id = msg['id'];
    if (id == null) continue;
    final method = (msg['method'] ?? '').toString();
    final params = msg['params'] is Map<String, dynamic> ? msg['params'] as Map<String, dynamic> : const <String, dynamic>{};

    if (method == 'initialize') {
      stdout.writeln(jsonEncode({
        'jsonrpc': '2.0',
        'id': id,
        'result': {
          'protocolVersion': '2024-11-05',
          'serverInfo': {'name': 'langrig-native-mcp', 'version': '2.0.0'},
          'capabilities': {'tools': {}},
        },
      }));
    } else if (method == 'tools/list') {
      stdout.writeln(jsonEncode({
        'jsonrpc': '2.0',
        'id': id,
        'result': {'tools': tools},
      }));
    } else if (method == 'tools/call') {
      final name = (params['name'] ?? '').toString();
      final args = params['arguments'] is Map<String, dynamic>
          ? params['arguments'] as Map<String, dynamic>
          : const <String, dynamic>{};
      Map<String, dynamic> res;
      try {
        if (name == 'rig_validate_v2') {
          res = RigDocumentSession.open(args['path'].toString()).validate().toJson();
        } else if (name == 'rig_diff_v2') {
          final diffs = RigDocumentSession.diffPackages(args['pathA'].toString(), args['pathB'].toString());
          res = {'ok': true, 'count': diffs.length, 'diffs': diffs.map((d) => d.toJson()).toList()};
        } else if (name == 'rig_list_plugins') {
          final list = host.discoverPlugins();
          res = {'ok': true, 'count': list.length, 'plugins': list.map((e) => e.toJson()).toList()};
        } else if (name == 'rig_run_plugin') {
          res = await host.executeCliCapability(
            pluginOrCapabilityId: args['pluginId'].toString(),
            inputPath: args['inputPath'].toString(),
            outPath: args['outPath'].toString(),
            id: args['id']?.toString(),
            name: args['name']?.toString(),
            options: args['options'] is Map ? Map<String, dynamic>.from(args['options'] as Map) : const {},
          );
        } else {
          res = {'ok': false, 'error': 'UNKNOWN_TOOL:$name'};
        }
      } catch (e) {
        res = {'ok': false, 'error': e.toString()};
      }
      stdout.writeln(jsonEncode({
        'jsonrpc': '2.0',
        'id': id,
        'result': {
          'content': [
            {'type': 'text', 'text': const JsonEncoder.withIndent('  ').convert(res)},
          ],
          'isError': res['ok'] == false,
        },
      }));
    } else {
      stdout.writeln(jsonEncode({
        'jsonrpc': '2.0',
        'id': id,
        'error': {'code': -32601, 'message': 'Method not found: $method'},
      }));
    }
  }
}

Future<void> main(List<String> args) async {
  if (args.isEmpty) {
    _printUsage();
    exit(1);
  }
  final cmd = args.first;
  final rest = args.sublist(1);
  const encoder = JsonEncoder.withIndent('  ');

  try {
    switch (cmd) {
      case 'validate': {
        final target = rest.firstWhere((a) => !a.startsWith('--'), orElse: () => '');
        if (target.isEmpty) {
          _printUsage();
          exit(1);
        }
        final res = RigDocumentSession.open(target).validate();
        stdout.writeln(encoder.convert(res.toJson()));
        if (!res.ok) exit(1);
        break;
      }
      case 'pack': {
        final dir = rest.firstWhere((a) => !a.startsWith('--'), orElse: () => '');
        final out = _flag(rest, '--out') ?? _flag(rest, '-o') ?? '';
        if (dir.isEmpty || out.isEmpty) {
          _printUsage();
          exit(1);
        }
        stdout.writeln(encoder.convert(RigDocumentSession.packDirectory(dir, out)));
        break;
      }
      case 'unpack': {
        final zip = rest.firstWhere((a) => !a.startsWith('--'), orElse: () => '');
        final out = _flag(rest, '--out') ?? _flag(rest, '-o') ?? '';
        if (zip.isEmpty || out.isEmpty) {
          _printUsage();
          exit(1);
        }
        stdout.writeln(encoder.convert(RigDocumentSession.unpackArchive(zip, out)));
        break;
      }
      case 'diff': {
        final pos = rest.where((a) => !a.startsWith('--')).toList();
        if (pos.length < 2) {
          _printUsage();
          exit(1);
        }
        final diffs = RigDocumentSession.diffPackages(pos[0], pos[1]);
        stdout.writeln(encoder.convert({
          'ok': true,
          'count': diffs.length,
          'diffs': diffs.map((d) => d.toJson()).toList(),
        }));
        break;
      }
      case 'plugins': {
        final extra = _flag(rest, '--extra');
        const host = ExtensionHost();
        final list = host.discoverPlugins(extraPaths: extra != null ? [extra] : const []);
        stdout.writeln(encoder.convert({
          'ok': true,
          'count': list.length,
          'plugins': list.map((e) => e.toJson()).toList(),
        }));
        break;
      }
      case 'export': {
        final plugin = _flag(rest, '--plugin') ?? _flag(rest, '-p') ?? '';
        final input = _flag(rest, '--input') ?? _flag(rest, '-i') ?? '';
        final out = _flag(rest, '--out') ?? _flag(rest, '-o') ?? '';
        if (plugin.isEmpty || input.isEmpty || out.isEmpty) {
          _printUsage();
          exit(1);
        }
        const host = ExtensionHost();
        final res = await host.executeCliCapability(
          pluginOrCapabilityId: plugin,
          inputPath: input,
          outPath: out,
          id: _flag(rest, '--id'),
          name: _flag(rest, '--name'),
          options: _parseOpts(rest),
        );
        stdout.writeln(encoder.convert(res));
        if (res['ok'] != true) exit(1);
        break;
      }
      case 'mcp':
        await _runMcpServer();
        break;
      default:
        _printUsage();
        exit(1);
    }
  } catch (e) {
    stderr.writeln(encoder.convert({'ok': false, 'error': e.toString()}));
    exit(1);
  }
}
