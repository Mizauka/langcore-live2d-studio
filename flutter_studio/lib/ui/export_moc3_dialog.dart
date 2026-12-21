import 'dart:async';
import 'dart:io';

import 'package:material_ui/material_ui.dart';
import 'package:path/path.dart' as p;
import 'package:valance_ui/valance_ui.dart';

import '../services/model_importer_service.dart';
import '../state/studio_controller.dart';

Future<void> showExportMoc3Dialog(BuildContext context) {
  return showDialog<void>(
    context: context,
    barrierDismissible: true,
    builder: (ctx) => const _ExportMoc3Dialog(),
  );
}

class _ExportMoc3Dialog extends StatefulWidget {
  const _ExportMoc3Dialog();

  @override
  State<_ExportMoc3Dialog> createState() => _ExportMoc3DialogState();
}

class _ExportMoc3DialogState extends State<_ExportMoc3Dialog> {
  final TextEditingController _outDirCtrl = TextEditingController();
  final TextEditingController _idCtrl = TextEditingController();
  final TextEditingController _nameCtrl = TextEditingController();

  bool _initialized = false;
  int _atlasSize = 2048;
  bool _includePhysics = true;
  bool _includeExpressions = true;
  bool _includeCdi = true;
  bool _includeVtubeJson = true;
  bool _includeIdleMotion = true;
  bool _submitting = false;
  String? _error;
  Map<String, dynamic>? _result;

  @override
  void dispose() {
    _outDirCtrl.dispose();
    _idCtrl.dispose();
    _nameCtrl.dispose();
    super.dispose();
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
    final defaultRoot = p.join(
      Directory(ModelImporterService.resolveDefaultImportRoot()).parent.path,
      'exported_moc3',
      '${rawId}_moc3',
    );
    _outDirCtrl.text = defaultRoot;
  }

  Future<void> _browseOutDir(StudioController ctrl) async {
    final picked = await ctrl.pickDirectory(
      title: ctrl.tr('选择 .moc3 导出目录', 'Select .moc3 Export Directory'),
    );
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

    final res = await ctrl.exportToMoc3({
      'outDir': outDir,
      if (_idCtrl.text.trim().isNotEmpty) 'id': _idCtrl.text.trim(),
      if (_nameCtrl.text.trim().isNotEmpty) 'name': _nameCtrl.text.trim(),
      'atlasSize': _atlasSize,
      'includePhysics': _includePhysics,
      'includeExpressions': _includeExpressions,
      'includeCdi': _includeCdi,
      'includeVtubeJson': _includeVtubeJson,
      'includeIdleMotion': _includeIdleMotion,
    });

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

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    _initDefaults(ctrl);
    final t = context.vl;
    final scale = context.vlScale;
    final bool busy = _submitting || ctrl.exportingMoc3;

    return Dialog(
      backgroundColor: Colors.transparent,
      insetPadding: const EdgeInsets.symmetric(horizontal: 28, vertical: 24),
      child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 580, maxHeight: 640),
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
                            ctrl.tr('导出为 Live2D Cubism (.moc3)', 'Export to Live2D Cubism (.moc3)'),
                            style: TextStyle(
                              color: t.textPrimary,
                              fontSize: scale.fontMd,
                              fontWeight: FontWeight.w800,
                            ),
                          ),
                          Text(
                            ctrl.tr(
                              '纯 C++20 零依赖序列化 .moc3 v3 + 纹理图集 + 物理 + 表情 + .vtube.json + 待机动作（VTube Studio 开箱即用）',
                              'Zero-DLL C++20 .moc3 v3 + Atlas + Physics + Expressions + .vtube.json + Idle Motion (VTS ready)',
                            ),
                            style: TextStyle(color: t.textMuted, fontSize: scale.fontXs),
                          ),
                        ],
                      ),
                    ),
                    VlIconButton(
                      icon: 'close',
                      size: VlIconButtonSize.sm,
                      tone: VlIconButtonTone.neutral,
                      tooltip: ctrl.tr('关闭', 'Close'),
                      onPressed: busy ? null : () => Navigator.of(context).pop(),
                    ),
                  ],
                ),
              ),
              const VlDivider(),

              Flexible(
                child: SingleChildScrollView(
                  padding: EdgeInsets.all(scale.panePad + 4),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      // Output folder
                      Text(
                        ctrl.tr('导出目录', 'Output Directory'),
                        style: TextStyle(
                          color: t.textSecondary,
                          fontSize: scale.fontXs,
                          fontWeight: FontWeight.w700,
                        ),
                      ),
                      const SizedBox(height: 6),
                      Row(
                        children: [
                          Expanded(
                            child: VlInput(
                              controller: _outDirCtrl,
                              placeholder: ctrl.tr('输出文件夹路径', 'Output directory path'),
                              readOnly: busy,
                            ),
                          ),
                          const SizedBox(width: 8),
                          VlButton(
                            size: VlButtonSize.sm,
                            variant: VlButtonVariant.secondary,
                            icon: 'folder-open',
                            onPressed: busy ? null : () => _browseOutDir(ctrl),
                            child: Text(ctrl.tr('选择目录', 'Browse')),
                          ),
                        ],
                      ),
                      const SizedBox(height: 12),

                      // Model ID & Name
                      Row(
                        children: [
                          Expanded(
                            child: Column(
                              crossAxisAlignment: CrossAxisAlignment.start,
                              children: [
                                Text(
                                  ctrl.tr('文件前缀 ID', 'Model File ID'),
                                  style: TextStyle(color: t.textSecondary, fontSize: scale.fontXs),
                                ),
                                const SizedBox(height: 4),
                                VlInput(
                                  controller: _idCtrl,
                                  placeholder: 'qitide',
                                  readOnly: busy,
                                ),
                              ],
                            ),
                          ),
                          const SizedBox(width: 10),
                          Expanded(
                            child: Column(
                              crossAxisAlignment: CrossAxisAlignment.start,
                              children: [
                                Text(
                                  ctrl.tr('显示名称', 'Display Name'),
                                  style: TextStyle(color: t.textSecondary, fontSize: scale.fontXs),
                                ),
                                const SizedBox(height: 4),
                                VlInput(
                                  controller: _nameCtrl,
                                  placeholder: 'Model Name',
                                  readOnly: busy,
                                ),
                              ],
                            ),
                          ),
                        ],
                      ),
                      const SizedBox(height: 14),

                      // Atlas resolution
                      Text(
                        ctrl.tr('纹理图集分辨率 (Atlas Size)', 'Texture Atlas Resolution'),
                        style: TextStyle(
                          color: t.textSecondary,
                          fontSize: scale.fontXs,
                          fontWeight: FontWeight.w700,
                        ),
                      ),
                      const SizedBox(height: 6),
                      Wrap(
                        spacing: 6,
                        runSpacing: 6,
                        children: [
                          for (final sz in [1024, 2048, 4096])
                            VlButton(
                              size: VlButtonSize.sm,
                              variant: _atlasSize == sz
                                  ? VlButtonVariant.primary
                                  : VlButtonVariant.secondary,
                              onPressed: busy ? null : () => setState(() => _atlasSize = sz),
                              child: Text('$sz×$sz${sz == 2048 ? ' (推荐)' : ''}'),
                            ),
                        ],
                      ),
                      const SizedBox(height: 14),

                      // Companion files
                      Wrap(
                        spacing: 14,
                        runSpacing: 8,
                        children: [
                          VlCheckbox(
                            value: _includePhysics,
                            disabled: busy,
                            onChanged: (v) => setState(() => _includePhysics = v),
                            label: ctrl.tr('生成物理配置 (.physics3.json)', 'Include .physics3.json'),
                          ),
                          VlCheckbox(
                            value: _includeExpressions,
                            disabled: busy,
                            onChanged: (v) => setState(() => _includeExpressions = v),
                            label: ctrl.tr('导出表情文件 (.exp3.json)', 'Include .exp3.json'),
                          ),
                          VlCheckbox(
                            value: _includeCdi,
                            disabled: busy,
                            onChanged: (v) => setState(() => _includeCdi = v),
                            label: ctrl.tr('导出参数名称表 (.cdi3.json)', 'Include .cdi3.json'),
                          ),
                          VlCheckbox(
                            value: _includeVtubeJson,
                            disabled: busy,
                            onChanged: (v) => setState(() => _includeVtubeJson = v),
                            label: ctrl.tr('生成 VTS 预设参数与热键 (.vtube.json)', 'Include .vtube.json (VTS preset & hotkeys)'),
                          ),
                          VlCheckbox(
                            value: _includeIdleMotion,
                            disabled: busy,
                            onChanged: (v) => setState(() => _includeIdleMotion = v),
                            label: ctrl.tr('生成待机呼吸动画 (idle.motion3.json)', 'Include idle.motion3.json'),
                          ),
                        ],
                      ),

                      if (_error != null) ...[
                        const SizedBox(height: 12),
                        Container(
                          padding: const EdgeInsets.all(10),
                          decoration: BoxDecoration(
                            color: t.danger.base.withValues(alpha: 0.10),
                            border: Border.all(color: t.danger.base.withValues(alpha: 0.4)),
                          ),
                          child: Text(
                            _error!,
                            style: TextStyle(color: t.danger.base, fontSize: scale.fontXs),
                          ),
                        ),
                      ],

                      if (_result != null) ...[
                        const SizedBox(height: 12),
                        Container(
                          padding: const EdgeInsets.all(10),
                          decoration: BoxDecoration(
                            color: t.success.base.withValues(alpha: 0.10),
                            border: Border.all(color: t.success.base.withValues(alpha: 0.4)),
                          ),
                          child: Column(
                            crossAxisAlignment: CrossAxisAlignment.start,
                            children: [
                              Row(
                                children: [
                                  VlIcon('check', size: 14, color: t.success.base),
                                  const SizedBox(width: 6),
                                  Text(
                                    ctrl.tr('已成功导出 Live2D .moc3 模型包', 'Exported Live2D .moc3 Bundle'),
                                    style: TextStyle(
                                      color: t.success.base,
                                      fontSize: scale.fontSm,
                                      fontWeight: FontWeight.w700,
                                    ),
                                  ),
                                ],
                              ),
                              const SizedBox(height: 6),
                              Text(
                                'ArtMeshes: ${_result!['artMeshCount'] ?? '-'}  ·  '
                                'WarpDeformers: ${_result!['warpDeformerCount'] ?? '-'}  ·  '
                                'Textures: ${_result!['textureCount'] ?? '-'}  ·  '
                                'Physics: ${_result!['physicsGroups'] ?? '-'}  ·  '
                                'Expressions: ${_result!['expressionsExported'] ?? '-'}'
                                '${(_result!['vtubeJsonPath']?.toString().isNotEmpty == true) ? '  ·  VTS Preset ✓' : ''}'
                                '${(_result!['idleMotionPath']?.toString().isNotEmpty == true) ? '  ·  Idle ✓' : ''}',
                                style: TextStyle(color: t.textPrimary, fontSize: scale.fontXs),
                              ),
                              const SizedBox(height: 4),
                              Text(
                                (_result!['model3Path'] ?? _result!['moc3Path'] ?? '').toString(),
                                style: TextStyle(color: t.textMuted, fontSize: scale.fontXs),
                                maxLines: 2,
                                overflow: TextOverflow.ellipsis,
                              ),
                              const SizedBox(height: 8),
                              VlButton(
                                size: VlButtonSize.sm,
                                variant: VlButtonVariant.secondary,
                                icon: 'folder-open',
                                onPressed: () => unawaited(
                                  ctrl.openInExplorer(
                                    (_result!['outDir'] ?? _outDirCtrl.text.trim()).toString(),
                                  ),
                                ),
                                child: Text(ctrl.tr('在资源管理器中打开', 'Open Output Folder')),
                              ),
                            ],
                          ),
                        ),
                      ],
                    ],
                  ),
                ),
              ),

              const VlDivider(),
              Padding(
                padding: EdgeInsets.symmetric(horizontal: scale.panePad + 4, vertical: 10),
                child: Row(
                  mainAxisAlignment: MainAxisAlignment.end,
                  children: [
                    VlButton(
                      size: VlButtonSize.sm,
                      variant: VlButtonVariant.ghost,
                      onPressed: busy ? null : () => Navigator.of(context).pop(),
                      child: Text(ctrl.tr('关闭', 'Close')),
                    ),
                    const SizedBox(width: 8),
                    VlButton(
                      size: VlButtonSize.sm,
                      variant: VlButtonVariant.primary,
                      icon: 'download',
                      onPressed: busy ? null : () => _runExport(ctrl),
                      child: Text(
                        busy
                            ? ctrl.tr('正在烘焙并导出 .moc3…', 'Baking & Exporting .moc3…')
                            : ctrl.tr('导出 .moc3', 'Export .moc3'),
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
