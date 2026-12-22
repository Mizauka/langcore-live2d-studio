import 'dart:async';
import 'dart:io';

import 'package:material_ui/material_ui.dart';
import 'package:path/path.dart' as p;
import 'package:valance_ui/valance_ui.dart';

import '../services/model_importer_service.dart';
import '../state/studio_controller.dart';

Future<void> showExportInochiDialog(BuildContext context) {
  return showDialog<void>(
    context: context,
    barrierDismissible: true,
    builder: (ctx) => const _ExportModelDialog(),
  );
}

class _ExportModelDialog extends StatefulWidget {
  const _ExportModelDialog();

  @override
  State<_ExportModelDialog> createState() => _ExportModelDialogState();
}

class _ExportModelDialogState extends State<_ExportModelDialog> {
  static const String _builtinInochiTarget = '__builtin_inochi__';

  final TextEditingController _outDirCtrl = TextEditingController();
  final TextEditingController _idCtrl = TextEditingController();
  final TextEditingController _nameCtrl = TextEditingController();
  final TextEditingController _authorCtrl = TextEditingController();
  final Map<String, TextEditingController> _pluginStringCtrls = {};

  bool _initialized = false;
  List<ExternalExporterPlugin> _plugins = const [];
  String _selectedTarget = _builtinInochiTarget;

  // Inochi2D built-in options
  String _format = 'inx'; // inx (Inochi Creator) | inp (Inochi Session)
  bool _includePhysics = true;
  bool _includeParams = true;
  bool _includeExtMeta = true;

  // Dynamic external plugin option values keyed by option.key
  final Map<String, Object?> _pluginOptions = {};

  bool _submitting = false;
  String? _error;
  Map<String, dynamic>? _result;

  @override
  void dispose() {
    _outDirCtrl.dispose();
    _idCtrl.dispose();
    _nameCtrl.dispose();
    _authorCtrl.dispose();
    for (final c in _pluginStringCtrls.values) {
      c.dispose();
    }
    super.dispose();
  }

  ExternalExporterPlugin? get _activePlugin {
    if (_selectedTarget == _builtinInochiTarget) return null;
    for (final pl in _plugins) {
      if (pl.id == _selectedTarget) return pl;
    }
    return null;
  }

  String _defaultOutPathForTarget(String targetId, String modelId) {
    final appRoot = Directory(ModelImporterService.resolveDefaultImportRoot()).parent.path;
    if (targetId == _builtinInochiTarget) {
      return p.join(appRoot, 'exported_inochi');
    }
    ExternalExporterPlugin? pl;
    for (final item in _plugins) {
      if (item.id == targetId) {
        pl = item;
        break;
      }
    }
    final folder = pl?.defaultOutFolder ?? 'exported_$targetId';
    return p.join(appRoot, folder, modelId.isNotEmpty ? modelId : 'model');
  }

  void _loadPluginDefaults(ExternalExporterPlugin pl) {
    _pluginOptions.clear();
    for (final c in _pluginStringCtrls.values) {
      c.dispose();
    }
    _pluginStringCtrls.clear();
    for (final opt in pl.options) {
      if (opt.type == 'bool') {
        _pluginOptions[opt.key] = opt.defaultValue == true;
      } else if (opt.type == 'select') {
        final def = opt.defaultValue?.toString() ??
            (opt.choices.isNotEmpty ? opt.choices.first : '');
        _pluginOptions[opt.key] = def;
      } else {
        final def = opt.defaultValue?.toString() ?? '';
        _pluginOptions[opt.key] = def;
        _pluginStringCtrls[opt.key] = TextEditingController(text: def);
      }
    }
  }

  void _selectTarget(String targetId) {
    setState(() {
      _selectedTarget = targetId;
      _error = null;
      _result = null;
      final pl = _activePlugin;
      if (pl != null) {
        _loadPluginDefaults(pl);
      }
      _outDirCtrl.text = _defaultOutPathForTarget(targetId, _idCtrl.text.trim());
    });
  }

  void _refreshPlugins(StudioController ctrl) {
    final discovered = ctrl.discoverExternalExporters();
    setState(() {
      _plugins = discovered;
      if (_selectedTarget != _builtinInochiTarget &&
          !_plugins.any((e) => e.id == _selectedTarget)) {
        _selectedTarget = _builtinInochiTarget;
        _outDirCtrl.text = _defaultOutPathForTarget(_builtinInochiTarget, _idCtrl.text.trim());
      }
    });
  }

  void _initDefaults(StudioController ctrl) {
    if (_initialized) return;
    _initialized = true;
    final meta = ctrl.rigManifest['meta'];
    final rawId = (meta is Map && meta['id'] is String && (meta['id'] as String).isNotEmpty)
        ? meta['id'] as String
        : deriveCleanModelId(ctrl.engineStatus.modelPath);
    final rawName = ctrl.engineStatus.modelName.isNotEmpty ? ctrl.engineStatus.modelName : rawId;
    _idCtrl.text = rawId;
    _nameCtrl.text = rawName;
    _authorCtrl.text = 'QiTide LangRig Studio';
    _plugins = ctrl.discoverExternalExporters();
    _outDirCtrl.text = _defaultOutPathForTarget(_builtinInochiTarget, rawId);
  }

  Future<void> _browseOutDir(StudioController ctrl) async {
    final pl = _activePlugin;
    final title = pl == null
        ? ctrl.tr('选择 Inochi2D (.inx / .inp) 导出目录', 'Select Inochi2D (.inx / .inp) Export Directory')
        : ctrl.tr('选择 ${pl.nameZh} 导出目录', 'Select ${pl.name} Export Directory');
    final picked = await ctrl.pickDirectory(title: title);
    if (picked == null || !mounted) return;
    setState(() {
      _outDirCtrl.text = picked;
    });
  }

  Future<void> _runExport(StudioController ctrl) async {
    final outDir = _outDirCtrl.text.trim();
    if (outDir.isEmpty) {
      setState(() {
        _error = ctrl.tr('请先选择输出目录', 'Please choose an output directory first.');
      });
      return;
    }
    setState(() {
      _submitting = true;
      _error = null;
      _result = null;
    });

    final pl = _activePlugin;
    late final Map<String, dynamic> res;
    if (pl == null) {
      res = await ctrl.exportToInochi({
        'outPath': outDir,
        'format': _format,
        if (_idCtrl.text.trim().isNotEmpty) 'id': _idCtrl.text.trim(),
        if (_nameCtrl.text.trim().isNotEmpty) 'name': _nameCtrl.text.trim(),
        if (_authorCtrl.text.trim().isNotEmpty) 'author': _authorCtrl.text.trim(),
        'includePhysics': _includePhysics,
        'includeParams': _includeParams,
        'includeExtMeta': _includeExtMeta,
      });
    } else {
      final opts = <String, dynamic>{..._pluginOptions};
      for (final entry in _pluginStringCtrls.entries) {
        opts[entry.key] = entry.value.text.trim();
      }
      res = await ctrl.exportToExternal({
        'pluginId': pl.id,
        'outPath': outDir,
        if (_idCtrl.text.trim().isNotEmpty) 'id': _idCtrl.text.trim(),
        if (_nameCtrl.text.trim().isNotEmpty) 'name': _nameCtrl.text.trim(),
        'options': opts,
      });
    }

    if (!mounted) return;
    setState(() {
      _submitting = false;
      if (res['ok'] == true) {
        _result = res;
      } else {
        _error = (res['error'] ?? 'Export failed').toString();
      }
    });
  }

  String _formatResultSummary(StudioController ctrl, Map<String, dynamic> res) {
    final parts = <String>[];
    if (res['partCount'] != null) {
      parts.add(ctrl.tr('部件：${res['partCount']}', 'Parts: ${res['partCount']}'));
    }
    if (res['drawableCount'] != null) {
      parts.add(ctrl.tr('绘制体：${res['drawableCount']}', 'Drawables: ${res['drawableCount']}'));
    }
    if (res['textureCount'] != null) {
      parts.add(ctrl.tr('贴图：${res['textureCount']}', 'Textures: ${res['textureCount']}'));
    }
    if (res['atlasCount'] != null) {
      parts.add(ctrl.tr('图集：${res['atlasCount']}', 'Atlases: ${res['atlasCount']}'));
    }
    if (res['paramCount'] != null) {
      parts.add(ctrl.tr('参数：${res['paramCount']}', 'Params: ${res['paramCount']}'));
    }
    if (res['parameterCount'] != null) {
      parts.add(ctrl.tr('参数：${res['parameterCount']}', 'Params: ${res['parameterCount']}'));
    }
    if (res['bytes'] is num) {
      parts.add(ctrl.tr(
        '体积：${((res['bytes'] as num) / 1024).toStringAsFixed(1)} KB',
        'Size: ${((res['bytes'] as num) / 1024).toStringAsFixed(1)} KB',
      ));
    }
    if (res['selfVerified'] == true) {
      parts.add(ctrl.tr('自校验通过', 'Self-Verified'));
    }
    return parts.join(' · ');
  }

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    _initDefaults(ctrl);
    final t = context.vl;
    final scale = context.vlScale;
    final bool busy = _submitting || ctrl.exportingInochi;
    final pl = _activePlugin;

    return Dialog(
      backgroundColor: Colors.transparent,
      insetPadding: const EdgeInsets.symmetric(horizontal: 28, vertical: 24),
      child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 620, maxHeight: 680),
        child: Container(
          decoration: BoxDecoration(
            color: t.bgSurface,
            border: Border.all(color: t.dividerHairline),
            boxShadow: [
              BoxShadow(
                color: Colors.black.withValues(alpha: t.isDark ? 0.45 : 0.16),
                blurRadius: 28,
                offset: const Offset(0, 12),
              ),
            ],
          ),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              // Header
              Padding(
                padding: EdgeInsets.symmetric(horizontal: scale.panePad + 4, vertical: 12),
                child: Row(
                  children: [
                    VlIcon('download', size: 16, color: t.primary.base),
                    const SizedBox(width: 8),
                    Expanded(
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.start,
                        children: [
                          Text(
                            pl == null
                                ? ctrl.tr('导出模型 · Inochi2D (.inx / .inp)', 'Export Model · Inochi2D (.inx / .inp)')
                                : ctrl.tr('导出模型 · ${pl.nameZh}', 'Export Model · ${pl.name}'),
                            style: TextStyle(
                              color: t.textPrimary,
                              fontSize: scale.fontMd,
                              fontWeight: FontWeight.w800,
                            ),
                          ),
                          const SizedBox(height: 2),
                          Text(
                            pl == null
                                ? ctrl.tr(
                                    '开放 BSD-2-Clause 标准 · 支持本地 exporter.plugin.json 外部导出插件扩展',
                                    'Open BSD-2-Clause standard · Extensible via local exporter.plugin.json plugins',
                                  )
                                : ctrl.tr(
                                    pl.descriptionZh.isNotEmpty ? pl.descriptionZh : pl.manifestPath,
                                    pl.description.isNotEmpty ? pl.description : pl.manifestPath,
                                  ),
                            style: TextStyle(
                              color: t.textMuted,
                              fontSize: scale.fontXs,
                            ),
                          ),
                        ],
                      ),
                    ),
                    VlIconButton(
                      icon: 'refresh',
                      size: VlIconButtonSize.sm,
                      tooltip: ctrl.tr('重新扫描本地导出插件', 'Rescan Local Exporter Plugins'),
                      onPressed: busy ? null : () => _refreshPlugins(ctrl),
                    ),
                    const SizedBox(width: 4),
                    VlIconButton(
                      icon: 'close',
                      size: VlIconButtonSize.sm,
                      onPressed: busy ? null : () => Navigator.of(context).pop(),
                    ),
                  ],
                ),
              ),
              Container(height: 1, color: t.dividerHairline),

              // Body
              Flexible(
                child: VlScrollArea(
                  padding: EdgeInsets.all(scale.panePad + 4),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      // Target selector: Built-in Inochi2D + discovered local external exporter plugins
                      VlCard(
                        padding: VlCardPadding.sm,
                        title: ctrl.tr('导出目标与本地插件', 'Export Target & Local Plugins'),
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.stretch,
                          children: [
                            Wrap(
                              spacing: 8,
                              runSpacing: 8,
                              children: [
                                VlButton(
                                  size: VlButtonSize.sm,
                                  variant: _selectedTarget == _builtinInochiTarget
                                      ? VlButtonVariant.primary
                                      : VlButtonVariant.secondary,
                                  onPressed: busy ? null : () => _selectTarget(_builtinInochiTarget),
                                  child: Text(ctrl.tr('Inochi2D (.inx / .inp)', 'Inochi2D (.inx / .inp)')),
                                ),
                                for (final item in _plugins)
                                  VlButton(
                                    size: VlButtonSize.sm,
                                    variant: _selectedTarget == item.id
                                        ? VlButtonVariant.primary
                                        : VlButtonVariant.secondary,
                                    onPressed: busy ? null : () => _selectTarget(item.id),
                                    child: Text(
                                      ctrl.tr(item.nameZh, item.name) +
                                          (item.available ? '' : ctrl.tr(' (未编译)', ' (missing exe)')),
                                    ),
                                  ),
                              ],
                            ),
                            if (_plugins.isEmpty) ...[
                              const SizedBox(height: 8),
                              Text(
                                ctrl.tr(
                                  '未检测到本地外部导出插件。可将包含 exporter.plugin.json 的目录放在仓库同级目录、%LOCALAPPDATA%\\QiTideLangRigStudio\\exporters 或设置 LANGRIG_EXTERNAL_EXPORTERS 环境变量。',
                                  'No local external exporter plugins detected. Place an exporter.plugin.json in a sibling folder, %LOCALAPPDATA%\\QiTideLangRigStudio\\exporters, or set LANGRIG_EXTERNAL_EXPORTERS.',
                                ),
                                style: TextStyle(color: t.textMuted, fontSize: scale.fontXs),
                              ),
                            ],
                          ],
                        ),
                      ),
                      const SizedBox(height: 10),

                      if (pl == null) ...[
                        // Built-in Inochi2D Format selector (.inx vs .inp)
                        VlCard(
                          padding: VlCardPadding.sm,
                          title: ctrl.tr('输出格式', 'Container Format'),
                          child: Row(
                            children: [
                              Expanded(
                                child: VlButton(
                                  size: VlButtonSize.sm,
                                  variant: _format == 'inx'
                                      ? VlButtonVariant.primary
                                      : VlButtonVariant.secondary,
                                  onPressed: busy ? null : () => setState(() => _format = 'inx'),
                                  child: Text(ctrl.tr('.inx (Inochi Creator 工程)', '.inx (Creator Project)')),
                                ),
                              ),
                              const SizedBox(width: 8),
                              Expanded(
                                child: VlButton(
                                  size: VlButtonSize.sm,
                                  variant: _format == 'inp'
                                      ? VlButtonVariant.primary
                                      : VlButtonVariant.secondary,
                                  onPressed: busy ? null : () => setState(() => _format = 'inp'),
                                  child: Text(ctrl.tr('.inp (Inochi Session 运行时)', '.inp (Session Puppet)')),
                                ),
                              ),
                            ],
                          ),
                        ),
                        const SizedBox(height: 10),
                      ] else if (!pl.available) ...[
                        VlAlert(
                          tone: VlTone.warning,
                          title: ctrl.tr('插件可执行文件未找到', 'Plugin Executable Missing'),
                          child: Text(
                            ctrl.tr(
                              '未在 ${pl.manifestDir} 找到 ${pl.command}，请先本地编译该插件。',
                              'Could not find ${pl.command} in ${pl.manifestDir}. Build the plugin locally first.',
                            ),
                          ),
                        ),
                        const SizedBox(height: 10),
                      ],

                      // Output directory
                      VlCard(
                        padding: VlCardPadding.sm,
                        title: ctrl.tr('输出路径', 'Output Path'),
                        child: Row(
                          crossAxisAlignment: CrossAxisAlignment.end,
                          children: [
                            Expanded(
                              child: VlInput(
                                controller: _outDirCtrl,
                                placeholder: ctrl.tr('选择输出目录或文件路径…', 'Select output directory or file path…'),
                              ),
                            ),
                            const SizedBox(width: 8),
                            VlButton(
                              size: VlButtonSize.sm,
                              variant: VlButtonVariant.secondary,
                              icon: 'folder-open',
                              onPressed: busy ? null : () => unawaited(_browseOutDir(ctrl)),
                              child: Text(ctrl.tr('浏览', 'Browse')),
                            ),
                          ],
                        ),
                      ),
                      const SizedBox(height: 10),

                      // Metadata & options
                      VlCard(
                        padding: VlCardPadding.sm,
                        title: ctrl.tr('模型元数据与导出选项', 'Metadata & Options'),
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.stretch,
                          children: [
                            Row(
                              children: [
                                Expanded(
                                  child: VlInput(
                                    controller: _idCtrl,
                                    label: ctrl.tr('模型 ID', 'Model ID'),
                                  ),
                                ),
                                const SizedBox(width: 8),
                                Expanded(
                                  child: VlInput(
                                    controller: _nameCtrl,
                                    label: ctrl.tr('显示名称', 'Display Name'),
                                  ),
                                ),
                              ],
                            ),
                            if (pl == null) ...[
                              const SizedBox(height: 8),
                              VlInput(
                                controller: _authorCtrl,
                                label: ctrl.tr('作者 / 绑定师', 'Artist / Rigger'),
                              ),
                              const SizedBox(height: 10),
                              Wrap(
                                spacing: 16,
                                runSpacing: 8,
                                children: [
                                  VlSwitch(
                                    value: _includePhysics,
                                    label: ctrl.tr('导出 SimplePhysics 摆锤物理', 'Include SimplePhysics'),
                                    disabled: busy,
                                    onChanged: (v) => setState(() => _includePhysics = v),
                                  ),
                                  VlSwitch(
                                    value: _includeParams,
                                    label: ctrl.tr('导出标准参数绑定', 'Include Parameter Bindings'),
                                    disabled: busy,
                                    onChanged: (v) => setState(() => _includeParams = v),
                                  ),
                                  VlSwitch(
                                    value: _includeExtMeta,
                                    label: ctrl.tr('保留 LangRig 无损回导扩展段', 'Embed LangRig EXT_SECT'),
                                    disabled: busy,
                                    onChanged: (v) => setState(() => _includeExtMeta = v),
                                  ),
                                ],
                              ),
                            ] else if (pl.options.isNotEmpty) ...[
                              const SizedBox(height: 10),
                              for (final opt in pl.options)
                                if (opt.type == 'select') ...[
                                  Text(
                                    ctrl.tr(opt.labelZh, opt.label),
                                    style: TextStyle(color: t.textSecondary, fontSize: scale.fontXs),
                                  ),
                                  const SizedBox(height: 6),
                                  Wrap(
                                    spacing: 6,
                                    runSpacing: 6,
                                    children: [
                                      for (final choice in opt.choices)
                                        VlButton(
                                          size: VlButtonSize.sm,
                                          variant: _pluginOptions[opt.key]?.toString() == choice
                                              ? VlButtonVariant.primary
                                              : VlButtonVariant.secondary,
                                          onPressed: busy
                                              ? null
                                              : () => setState(() => _pluginOptions[opt.key] = choice),
                                          child: Text(choice),
                                        ),
                                    ],
                                  ),
                                  const SizedBox(height: 10),
                                ] else if (opt.type == 'string') ...[
                                  VlInput(
                                    controller: _pluginStringCtrls[opt.key],
                                    label: ctrl.tr(opt.labelZh, opt.label),
                                  ),
                                  const SizedBox(height: 8),
                                ],
                              Wrap(
                                spacing: 16,
                                runSpacing: 8,
                                children: [
                                  for (final opt in pl.options)
                                    if (opt.type == 'bool')
                                      VlSwitch(
                                        value: _pluginOptions[opt.key] == true,
                                        label: ctrl.tr(opt.labelZh, opt.label),
                                        disabled: busy,
                                        onChanged: (v) => setState(() => _pluginOptions[opt.key] = v),
                                      ),
                                ],
                              ),
                            ],
                          ],
                        ),
                      ),

                      if (_error != null) ...[
                        const SizedBox(height: 10),
                        VlAlert(
                          tone: VlTone.danger,
                          title: ctrl.tr('导出失败', 'Export Failed'),
                          child: Text(_error!),
                        ),
                      ],

                      if (_result != null) ...[
                        const SizedBox(height: 10),
                        VlAlert(
                          tone: VlTone.success,
                          title: ctrl.tr('导出成功', 'Export Succeeded'),
                          child: Column(
                            crossAxisAlignment: CrossAxisAlignment.start,
                            children: [
                              Text('${_result!['outPath']}'),
                              if (_formatResultSummary(ctrl, _result!).isNotEmpty) ...[
                                const SizedBox(height: 4),
                                Text(_formatResultSummary(ctrl, _result!)),
                              ],
                              const SizedBox(height: 8),
                              VlButton(
                                size: VlButtonSize.sm,
                                variant: VlButtonVariant.secondary,
                                icon: 'folder-open',
                                onPressed: () {
                                  final pStr = (_result!['outPath'] ?? '').toString();
                                  if (pStr.isNotEmpty) {
                                    final targetDir = FileSystemEntity.isDirectorySync(pStr)
                                        ? pStr
                                        : p.dirname(pStr);
                                    unawaited(ctrl.openInExplorer(targetDir));
                                  }
                                },
                                child: Text(ctrl.tr('在资源管理器中打开', 'Reveal in Explorer')),
                              ),
                            ],
                          ),
                        ),
                      ],
                    ],
                  ),
                ),
              ),

              Container(height: 1, color: t.dividerHairline),
              // Footer actions
              Padding(
                padding: EdgeInsets.symmetric(horizontal: scale.panePad + 4, vertical: 10),
                child: Row(
                  mainAxisAlignment: MainAxisAlignment.end,
                  children: [
                    VlButton(
                      size: VlButtonSize.sm,
                      variant: VlButtonVariant.secondary,
                      onPressed: busy ? null : () => Navigator.of(context).pop(),
                      child: Text(ctrl.tr('关闭', 'Close')),
                    ),
                    const SizedBox(width: 8),
                    VlButton(
                      size: VlButtonSize.sm,
                      variant: VlButtonVariant.primary,
                      icon: 'download',
                      onPressed: (busy || (pl != null && !pl.available))
                          ? null
                          : () => unawaited(_runExport(ctrl)),
                      child: Text(
                        busy
                            ? ctrl.tr('正在导出…', 'Exporting…')
                            : (pl == null
                                ? ctrl.tr('导出 .$_format', 'Export .$_format')
                                : ctrl.tr('使用 ${pl.nameZh} 导出', 'Export via ${pl.name}')),
                      ),
                    ),
                  ],
                ),
              ),
            ],
          ),
        ),
      ),
    );
  }
}
