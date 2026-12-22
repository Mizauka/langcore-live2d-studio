import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../services/model_importer_service.dart';
import '../state/studio_controller.dart';

Future<void> showImportModelDialog(BuildContext context) {
  return showDialog<void>(
    context: context,
    barrierDismissible: true,
    builder: (ctx) => const _ImportModelDialog(),
  );
}

class _ImportModelDialog extends StatefulWidget {
  const _ImportModelDialog();

  @override
  State<_ImportModelDialog> createState() => _ImportModelDialogState();
}

class _ImportModelDialogState extends State<_ImportModelDialog> {
  final TextEditingController _sourceCtrl = TextEditingController();
  final TextEditingController _nameCtrl = TextEditingController();
  final TextEditingController _outDirCtrl = TextEditingController();

  ModelSourceFormat _detectedFormat = ModelSourceFormat.unknown;
  int _height = 1328;
  bool _nativeCanvas = false;
  bool _includeHidden = false;
  String _moc3Backend = 'auto'; // auto (Zero-DLL) | cubism-core
  String? _localError;
  bool _submitting = false;

  @override
  void dispose() {
    _sourceCtrl.dispose();
    _nameCtrl.dispose();
    _outDirCtrl.dispose();
    super.dispose();
  }

  void _onSourceChanged(String raw) {
    final trimmed = raw.trim();
    final fmt = detectModelFormat(trimmed);
    setState(() {
      _detectedFormat = fmt;
      _localError = null;
      if (trimmed.isNotEmpty && _nameCtrl.text.trim().isEmpty) {
        _nameCtrl.text = deriveDisplayName(trimmed);
      }
    });
  }

  Future<void> _browseSource(StudioController ctrl) async {
    final picked = await ctrl.pickModelFile(
      title: ctrl.tr(
        '选择模型文件 (.inx / .inp / .moc3 / Spine .json / .atlas / .psd / .l2rig.json)',
        'Select Model (.inx / .inp / .moc3 / Spine .json / .atlas / .psd / .l2rig.json)',
      ),
    );
    if (picked == null || !mounted) return;
    _sourceCtrl.text = picked;
    _nameCtrl.text = deriveDisplayName(picked);
    _onSourceChanged(picked);
  }

  Future<void> _browseOutDir(StudioController ctrl) async {
    final picked = await ctrl.pickDirectory(
      title: ctrl.tr('选择转换后 LangRig 输出目录', 'Select Output Directory'),
    );
    if (picked == null || !mounted) return;
    setState(() {
      _outDirCtrl.text = picked;
    });
  }

  Future<void> _runImport(StudioController ctrl) async {
    final src = _sourceCtrl.text.trim();
    if (src.isEmpty) {
      setState(() {
        _localError = ctrl.tr('请先选择需要导入的模型文件', 'Please select a model file first.');
      });
      return;
    }
    setState(() {
      _submitting = true;
      _localError = null;
    });

    final res = await ctrl.openOrImportFile(
      src,
      outDir: _outDirCtrl.text.trim().isNotEmpty ? _outDirCtrl.text.trim() : null,
      name: _nameCtrl.text.trim().isNotEmpty ? _nameCtrl.text.trim() : null,
      height: _height,
      nativeCanvas: _nativeCanvas,
      includeHidden: _includeHidden,
      backend: _moc3Backend,
      loadAfterImport: true,
    );

    if (!mounted) return;
    if (res['ok'] == true) {
      Navigator.of(context).pop();
    } else {
      setState(() {
        _submitting = false;
        _localError = (res['error'] ?? res['loadError'] ?? 'Import failed').toString();
      });
    }
  }

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final t = context.vl;
    final scale = context.vlScale;

    final bool busy = _submitting || ctrl.importingModel;
    final bool isMoc3 = _detectedFormat == ModelSourceFormat.cubismMoc3;
    final bool isInochi = _detectedFormat == ModelSourceFormat.inochi;
    final bool isSpine = _detectedFormat == ModelSourceFormat.spine;
    final bool isLangRig = _detectedFormat == ModelSourceFormat.langRig;
    final bool needsConvert =
        _detectedFormat != ModelSourceFormat.unknown && !isLangRig;

    return Dialog(
      backgroundColor: Colors.transparent,
      insetPadding: const EdgeInsets.symmetric(horizontal: 28, vertical: 24),
      child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 640, maxHeight: 720),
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
                padding: EdgeInsets.symmetric(
                  horizontal: scale.panePad + 4,
                  vertical: 12,
                ),
                child: Row(
                  children: [
                    VlIcon(
                      'folder-open',
                      size: 16,
                      color: t.primary.base,
                    ),
                    const SizedBox(width: 8),
                    Expanded(
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.start,
                        children: [
                          Text(
                            ctrl.tr('导入模型 / 模型库', 'Import Model & Library'),
                            style: TextStyle(
                              color: t.textPrimary,
                              fontSize: scale.fontMd,
                              fontWeight: FontWeight.w800,
                            ),
                          ),
                          Text(
                            ctrl.tr(
                              '支持直接拖入窗口或选择文件，自动转换为可编辑 PSD + LangRig v1',
                              'Drop files anywhere onto Studio or browse — auto-converts to editable PSD + LangRig v1',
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
                      tone: VlIconButtonTone.neutral,
                      tooltip: ctrl.tr('关闭', 'Close'),
                      onPressed: busy ? null : () => Navigator.of(context).pop(),
                    ),
                  ],
                ),
              ),
              const VlDivider(),

              // Scrollable body
              Flexible(
                child: VlScrollArea(
                  padding: EdgeInsets.all(scale.panePad + 4),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      // Supported formats summary strip
                      Wrap(
                        spacing: 6,
                        runSpacing: 6,
                        children: [
                          VlBadge(
                            size: VlBadgeSize.xs,
                            tone: isInochi ? VlTone.primary : VlTone.neutral,
                            child: Text(ctrl.tr('Inochi2D .inx / .inp (开放标准)', 'Inochi2D .inx / .inp (Open)')),
                          ),
                          VlBadge(
                            size: VlBadgeSize.xs,
                            tone: isMoc3 ? VlTone.primary : VlTone.neutral,
                            child: Text(ctrl.tr('Live2D .moc3 / .model3.json (只读迁移)', 'Live2D .moc3 / .model3.json (Read-only)')),
                          ),
                          VlBadge(
                            size: VlBadgeSize.xs,
                            tone: isSpine ? VlTone.primary : VlTone.neutral,
                            child: Text(ctrl.tr('Spine .json / .atlas', 'Spine .json / .atlas')),
                          ),
                          VlBadge(
                            size: VlBadgeSize.xs,
                            tone: _detectedFormat == ModelSourceFormat.psd
                                ? VlTone.primary
                                : VlTone.neutral,
                            child: Text(ctrl.tr('Photoshop .psd', 'Photoshop .psd')),
                          ),
                          VlBadge(
                            size: VlBadgeSize.xs,
                            tone: isLangRig ? VlTone.success : VlTone.neutral,
                            child: Text(ctrl.tr('LangRig .l2rig.json', 'LangRig .l2rig.json')),
                          ),
                        ],
                      ),
                      const SizedBox(height: 14),

                      // Source file picker row
                      VlCard(
                        padding: VlCardPadding.sm,
                        title: ctrl.tr('源文件', 'Source Model File'),
                        extra: _detectedFormat != ModelSourceFormat.unknown
                            ? VlBadge(
                                size: VlBadgeSize.xs,
                                tone: isLangRig ? VlTone.success : VlTone.primary,
                                child: Text(_detectedFormat.label(zh: ctrl.isZh)),
                              )
                            : null,
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.stretch,
                          children: [
                            Row(
                              crossAxisAlignment: CrossAxisAlignment.end,
                              children: [
                                Expanded(
                                  child: VlInput(
                                    controller: _sourceCtrl,
                                    placeholder: ctrl.tr(
                                      '选择或粘贴 .inx / .inp / .model3.json / .moc3 / Spine .json / .psd 路径…',
                                      'Browse or paste .inx / .inp / .model3.json / .moc3 / Spine .json / .psd path…',
                                    ),
                                    onChanged: _onSourceChanged,
                                  ),
                                ),
                                const SizedBox(width: 8),
                                VlButton(
                                  size: VlButtonSize.sm,
                                  variant: VlButtonVariant.primary,
                                  icon: 'folder-open',
                                  onPressed: busy ? null : () => unawaited(_browseSource(ctrl)),
                                  child: Text(ctrl.tr('浏览文件', 'Browse')),
                                ),
                              ],
                            ),
                            if (needsConvert) ...[
                              const SizedBox(height: 12),
                              Row(
                                crossAxisAlignment: CrossAxisAlignment.end,
                                children: [
                                  Expanded(
                                    flex: 2,
                                    child: VlInput(
                                      controller: _nameCtrl,
                                      label: ctrl.tr('模型名称', 'Model Name'),
                                      placeholder: ctrl.tr('自动从文件名推断', 'Auto from filename'),
                                    ),
                                  ),
                                  const SizedBox(width: 8),
                                  Expanded(
                                    flex: 3,
                                    child: VlInput(
                                      controller: _outDirCtrl,
                                      label: ctrl.tr('输出目录（留空则存入 Studio 模型库）', 'Output Folder (blank = Studio Library)'),
                                      placeholder: ModelImporterService.resolveDefaultImportRoot(),
                                    ),
                                  ),
                                  const SizedBox(width: 6),
                                  VlIconButton(
                                    icon: 'folder-open',
                                    size: VlIconButtonSize.sm,
                                    tone: VlIconButtonTone.neutral,
                                    tooltip: ctrl.tr('选择输出目录', 'Choose output folder'),
                                    onPressed: busy ? null : () => unawaited(_browseOutDir(ctrl)),
                                  ),
                                ],
                              ),
                            ],
                          ],
                        ),
                      ),

                      // Format-specific conversion options (.moc3 & Spine)
                      if (isMoc3 || isSpine) ...[
                        const SizedBox(height: 12),
                        VlCard(
                          padding: VlCardPadding.sm,
                          title: ctrl.tr('转换选项', 'Conversion Options'),
                          child: Column(
                            crossAxisAlignment: CrossAxisAlignment.stretch,
                            children: [
                              Row(
                                children: [
                                  Text(
                                    ctrl.tr('目标画布高度', 'Target Canvas Height'),
                                    style: TextStyle(
                                      color: t.textSecondary,
                                      fontSize: scale.fontXs,
                                      fontWeight: FontWeight.w600,
                                    ),
                                  ),
                                  const Spacer(),
                                  Wrap(
                                    spacing: 6,
                                    children: [
                                      for (final h in [1024, 1328, 2048])
                                        VlTag(
                                          clickable: true,
                                          active: !_nativeCanvas && _height == h,
                                          tone: VlTone.primary,
                                          size: VlTagSize.sm,
                                          onTap: busy
                                              ? null
                                              : () => setState(() {
                                                    _nativeCanvas = false;
                                                    _height = h;
                                                  }),
                                          child: Text('${h}px'),
                                        ),
                                      VlTag(
                                        clickable: true,
                                        active: _nativeCanvas,
                                        tone: VlTone.secondary,
                                        size: VlTagSize.sm,
                                        onTap: busy
                                            ? null
                                            : () => setState(() {
                                                  _nativeCanvas = true;
                                                }),
                                        child: Text(ctrl.tr('原画布尺寸', 'Native')),
                                      ),
                                    ],
                                  ),
                                ],
                              ),
                              if (isMoc3) ...[
                                const SizedBox(height: 10),
                                Row(
                                  children: [
                                    Text(
                                      ctrl.tr('.moc3 解析引擎', '.moc3 Parser Backend'),
                                      style: TextStyle(
                                        color: t.textSecondary,
                                        fontSize: scale.fontXs,
                                        fontWeight: FontWeight.w600,
                                      ),
                                    ),
                                    const Spacer(),
                                    VlSegmentedControl<String>(
                                      size: VlSegmentSize.sm,
                                      value: _moc3Backend,
                                      options: [
                                        VlSegmentOption(
                                          value: 'auto',
                                          label: ctrl.tr('内置零 DLL (推荐)', 'Built-in Zero-DLL'),
                                        ),
                                        VlSegmentOption(
                                          value: 'cubism-core',
                                          label: 'CubismCore DLL',
                                        ),
                                      ],
                                      onChanged: (v) {
                                        if (!busy) setState(() => _moc3Backend = v);
                                      },
                                    ),
                                  ],
                                ),
                                const SizedBox(height: 8),
                                VlSwitch(
                                  value: _includeHidden,
                                  label: ctrl.tr(
                                    '包含隐藏/备用差分部件 (例如换装、隐藏表情)',
                                    'Include hidden / alternate drawables',
                                  ),
                                  onChanged: (v) {
                                    if (!busy) setState(() => _includeHidden = v);
                                  },
                                ),
                              ],
                            ],
                          ),
                        ),
                      ],

                      if (_localError != null && _localError!.isNotEmpty) ...[
                        const SizedBox(height: 10),
                        Container(
                          padding: const EdgeInsets.all(10),
                          decoration: BoxDecoration(
                            color: t.danger.soft,
                            border: Border.all(color: t.danger.base.withValues(alpha: 0.4)),
                          ),
                          child: Text(
                            _localError!,
                            style: TextStyle(
                              color: t.danger.text,
                              fontSize: scale.fontXs,
                              height: 1.4,
                            ),
                          ),
                        ),
                      ],

                      // Recent & Imported Models Library
                      if (ctrl.recentModels.isNotEmpty) ...[
                        const SizedBox(height: 14),
                        VlSectionHeader(
                          title: ctrl.tr(
                            '最近打开与已导入模型 (${ctrl.recentModels.length})',
                            'Recent & Imported Models (${ctrl.recentModels.length})',
                          ),
                        ),
                        const SizedBox(height: 8),
                        for (final item in ctrl.recentModels)
                          Padding(
                            padding: const EdgeInsets.only(bottom: 6),
                            child: Container(
                              padding: const EdgeInsets.symmetric(
                                horizontal: 10,
                                vertical: 8,
                              ),
                              decoration: BoxDecoration(
                                color: t.bgElevated,
                                border: Border.all(color: t.dividerHairline),
                              ),
                              child: Row(
                                children: [
                                  VlBadge(
                                    size: VlBadgeSize.xs,
                                    tone: item.sourceFormat == 'moc3'
                                        ? VlTone.primary
                                        : (item.sourceFormat == 'spine'
                                            ? VlTone.secondary
                                            : (item.sourceFormat == 'psd'
                                                ? VlTone.warning
                                                : VlTone.neutral)),
                                    child: Text(item.sourceFormat.toUpperCase()),
                                  ),
                                  const SizedBox(width: 8),
                                  Expanded(
                                    child: Column(
                                      crossAxisAlignment: CrossAxisAlignment.start,
                                      children: [
                                        Text(
                                          item.name,
                                          overflow: TextOverflow.ellipsis,
                                          style: TextStyle(
                                            color: t.textPrimary,
                                            fontSize: scale.fontSm,
                                            fontWeight: FontWeight.w700,
                                          ),
                                        ),
                                        Text(
                                          item.rigPath,
                                          overflow: TextOverflow.ellipsis,
                                          style: TextStyle(
                                            color: t.textMuted,
                                            fontSize: scale.fontXs,
                                            fontFamily: 'Consolas',
                                          ),
                                        ),
                                      ],
                                    ),
                                  ),
                                  const SizedBox(width: 6),
                                  VlIconButton(
                                    icon: 'external-link',
                                    size: VlIconButtonSize.sm,
                                    tone: VlIconButtonTone.neutral,
                                    tooltip: ctrl.tr('在资源管理器中定位 PSD/模型', 'Reveal in Explorer'),
                                    onPressed: busy
                                        ? null
                                        : () => unawaited(
                                              ctrl.openPathInExplorer(
                                                item.psdPath.isNotEmpty
                                                    ? item.psdPath
                                                    : item.rigPath,
                                              ),
                                            ),
                                  ),
                                  const SizedBox(width: 4),
                                  VlButton(
                                    size: VlButtonSize.sm,
                                    variant: VlButtonVariant.neutral,
                                    onPressed: busy
                                        ? null
                                        : () async {
                                            final navigator = Navigator.of(context);
                                            await ctrl.openOrImportFile(item.rigPath);
                                            if (mounted) navigator.pop();
                                          },
                                    child: Text(ctrl.tr('加载', 'Load')),
                                  ),
                                ],
                              ),
                            ),
                          ),
                      ],
                    ],
                  ),
                ),
              ),

              const VlDivider(),
              // Footer actions
              Padding(
                padding: EdgeInsets.symmetric(
                  horizontal: scale.panePad + 4,
                  vertical: 10,
                ),
                child: Row(
                  children: [
                    if (busy) ...[
                      SizedBox(
                        width: 14,
                        height: 14,
                        child: CircularProgressIndicator(
                          strokeWidth: 2,
                          color: t.primary.base,
                        ),
                      ),
                      const SizedBox(width: 8),
                      Expanded(
                        child: Text(
                          ctrl.importStatusText.isNotEmpty
                              ? ctrl.importStatusText
                              : ctrl.tr('正在转换并加载模型…', 'Converting & loading model…'),
                          overflow: TextOverflow.ellipsis,
                          style: TextStyle(
                            color: t.textSecondary,
                            fontSize: scale.fontXs,
                          ),
                        ),
                      ),
                    ] else
                      Expanded(
                        child: Text(
                          ctrl.tr(
                            '提示：也可直接把 .moc3 / .model3.json / Spine / .psd 拖进 Studio 窗口',
                            'Tip: Drag & drop .moc3 / .model3.json / Spine / .psd directly onto the window',
                          ),
                          style: TextStyle(
                            color: t.textMuted,
                            fontSize: scale.fontXs,
                          ),
                        ),
                      ),
                    const SizedBox(width: 8),
                    VlButton(
                      size: VlButtonSize.sm,
                      variant: VlButtonVariant.neutral,
                      onPressed: busy ? null : () => Navigator.of(context).pop(),
                      child: Text(ctrl.tr('取消', 'Cancel')),
                    ),
                    const SizedBox(width: 6),
                    VlButton(
                      size: VlButtonSize.sm,
                      variant: VlButtonVariant.primary,
                      icon: isLangRig ? 'play' : 'download',
                      onPressed: busy ? null : () => unawaited(_runImport(ctrl)),
                      child: Text(
                        isLangRig
                            ? ctrl.tr('立即加载', 'Load Now')
                            : ctrl.tr('导入并加载', 'Import & Load'),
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
