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
    builder: (ctx) => const _ExportInochiDialog(),
  );
}

class _ExportInochiDialog extends StatefulWidget {
  const _ExportInochiDialog();

  @override
  State<_ExportInochiDialog> createState() => _ExportInochiDialogState();
}

class _ExportInochiDialogState extends State<_ExportInochiDialog> {
  final TextEditingController _outDirCtrl = TextEditingController();
  final TextEditingController _idCtrl = TextEditingController();
  final TextEditingController _nameCtrl = TextEditingController();
  final TextEditingController _authorCtrl = TextEditingController();

  bool _initialized = false;
  String _format = 'inx'; // inx (Inochi Creator) | inp (Inochi Session)
  bool _includePhysics = true;
  bool _includeParams = true;
  bool _includeExtMeta = true;
  bool _submitting = false;
  String? _error;
  Map<String, dynamic>? _result;

  @override
  void dispose() {
    _outDirCtrl.dispose();
    _idCtrl.dispose();
    _nameCtrl.dispose();
    _authorCtrl.dispose();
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
    _authorCtrl.text = 'QiTide LangRig Studio';
    final defaultRoot = p.join(
      Directory(ModelImporterService.resolveDefaultImportRoot()).parent.path,
      'exported_inochi',
    );
    _outDirCtrl.text = defaultRoot;
  }

  Future<void> _browseOutDir(StudioController ctrl) async {
    final picked = await ctrl.pickDirectory(
      title: ctrl.tr('选择 Inochi2D (.inx / .inp) 导出目录', 'Select Inochi2D (.inx / .inp) Export Directory'),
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

    final res = await ctrl.exportToInochi({
      'outPath': outDir,
      'format': _format,
      if (_idCtrl.text.trim().isNotEmpty) 'id': _idCtrl.text.trim(),
      if (_nameCtrl.text.trim().isNotEmpty) 'name': _nameCtrl.text.trim(),
      if (_authorCtrl.text.trim().isNotEmpty) 'author': _authorCtrl.text.trim(),
      'includePhysics': _includePhysics,
      'includeParams': _includeParams,
      'includeExtMeta': _includeExtMeta,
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
    final bool busy = _submitting || ctrl.exportingInochi;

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
                            ctrl.tr('导出为 Inochi2D (.inx / .inp)', 'Export to Inochi2D (.inx / .inp)'),
                            style: TextStyle(
                              color: t.textPrimary,
                              fontSize: scale.fontMd,
                              fontWeight: FontWeight.w800,
                            ),
                          ),
                          const SizedBox(height: 2),
                          Text(
                            ctrl.tr(
                              '开放 BSD-2-Clause 标准 · 可直接在 Inochi Creator / Inochi Session 打开',
                              'Open BSD-2-Clause standard · Compatible with Inochi Creator & Inochi Session',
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
                      // Format selector (.inx vs .inp)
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

                      // Output directory
                      VlCard(
                        padding: VlCardPadding.sm,
                        title: ctrl.tr('输出路径', 'Output Directory'),
                        child: Row(
                          crossAxisAlignment: CrossAxisAlignment.end,
                          children: [
                            Expanded(
                              child: VlInput(
                                controller: _outDirCtrl,
                                placeholder: ctrl.tr('选择输出目录或 .inx/.inp 文件路径…', 'Select output directory or file path…'),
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
                              const SizedBox(height: 4),
                              Text(
                                ctrl.tr(
                                  '部件：${_result!['partCount']} · 贴图：${_result!['textureCount']} · 参数：${_result!['paramCount']} · 体积：${((_result!['bytes'] as num? ?? 0) / 1024).toStringAsFixed(1)} KB',
                                  'Parts: ${_result!['partCount']} · Textures: ${_result!['textureCount']} · Params: ${_result!['paramCount']} · Size: ${((_result!['bytes'] as num? ?? 0) / 1024).toStringAsFixed(1)} KB',
                                ),
                              ),
                              const SizedBox(height: 8),
                              VlButton(
                                size: VlButtonSize.sm,
                                variant: VlButtonVariant.secondary,
                                icon: 'folder-open',
                                onPressed: () {
                                  final pStr = (_result!['outPath'] ?? '').toString();
                                  if (pStr.isNotEmpty) {
                                    unawaited(ctrl.openInExplorer(p.dirname(pStr)));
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
                      onPressed: busy ? null : () => unawaited(_runExport(ctrl)),
                      child: Text(
                        busy
                            ? ctrl.tr('正在导出…', 'Exporting…')
                            : ctrl.tr('导出 .$_format', 'Export .$_format'),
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
