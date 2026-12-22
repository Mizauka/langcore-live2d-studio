import 'dart:async';

import 'package:flutter/gestures.dart';
import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../models/studio_models.dart';
import '../state/studio_controller.dart';

class StageViewport extends StatefulWidget {
  const StageViewport({
    super.key,
    required this.onOpenCommandPalette,
    this.onOpenImportDialog,
    this.onOpenExportDialog,
    this.pureObsMode = false,
    this.compactStageMode = false,
  });

  final VoidCallback onOpenCommandPalette;
  final VoidCallback? onOpenImportDialog;
  final VoidCallback? onOpenExportDialog;
  final bool pureObsMode;
  final bool compactStageMode;

  @override
  State<StageViewport> createState() => _StageViewportState();
}

class _StageViewportState extends State<StageViewport> {
  final GlobalKey _stageSurfaceKey = GlobalKey();
  int _lastPhysicalW = 0;
  int _lastPhysicalH = 0;
  Timer? _resizeDebounce;
  bool _pureCornerHover = false;
  bool _stageRectSyncQueued = false;
  bool _draggingStage = false;

  @override
  void dispose() {
    _resizeDebounce?.cancel();
    super.dispose();
  }

  void _queueNativeStageRectSync(StudioController ctrl, double dpr, bool darkTheme) {
    if (!ctrl.engineReady || _stageRectSyncQueued) return;
    _stageRectSyncQueued = true;
    WidgetsBinding.instance.addPostFrameCallback((_) {
      _stageRectSyncQueued = false;
      if (!mounted) return;
      final ro = _stageSurfaceKey.currentContext?.findRenderObject();
      if (ro is! RenderBox || !ro.hasSize || !ro.attached) return;
      final origin = ro.localToGlobal(Offset.zero);
      final px = (origin.dx * dpr).round();
      final py = (origin.dy * dpr).round();
      final pw = (ro.size.width * dpr).round().clamp(64, 4096);
      final ph = (ro.size.height * dpr).round().clamp(64, 4096);
      unawaited(ctrl.updateStageViewportRect(
        x: px,
        y: py,
        width: pw,
        height: ph,
        darkTheme: darkTheme,
      ));
    });
  }

  void _scheduleTextureResize(StudioController ctrl, int w, int h) {
    if (w == _lastPhysicalW && h == _lastPhysicalH) return;
    _lastPhysicalW = w;
    _lastPhysicalH = h;
    _resizeDebounce?.cancel();
    _resizeDebounce = Timer(const Duration(milliseconds: 45), () {
      if (!mounted) return;
      unawaited(ctrl.resizeViewport(w, h));
    });
  }

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final t = context.vl;
    final scale = context.vlScale;

    final modelTitle = ctrl.engineStatus.modelName.isNotEmpty
        ? ctrl.engineStatus.modelName
        : ctrl.tr('LangRig 舞台', 'LangRig Stage');

    final Color stageBg = switch (ctrl.view.backdrop) {
      BackdropMode.valance => t.bgBase,
      BackdropMode.studio => const Color(0xFFF4F6FB),
      BackdropMode.dark => const Color(0xFF0E1526),
      BackdropMode.chroma => const Color(0xFF00B140),
      BackdropMode.transparent => t.bgBase,
    };

    final bool pure = widget.pureObsMode;
    final bool hideChrome = pure || widget.compactStageMode;

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        if (!hideChrome)
          // Top Workbench Tab Bar matching ValanceFlutter
          Container(
            decoration: BoxDecoration(
              color: t.bgSurface,
              border: Border(bottom: BorderSide(color: t.dividerHairline)),
            ),
            child: VlTabBar(
              tabs: [
                VlTabItem(
                  id: 'stage',
                  title: modelTitle,
                  icon: 'monitor',
                  pinned: true,
                ),
              ],
              activeId: 'stage',
              onSelect: (_) {},
              actions: Row(
                mainAxisSize: MainAxisSize.min,
                children: [
                  if (ctrl.importingModel) ...[
                    VlBadge(
                      tone: VlTone.warning,
                      dot: true,
                      child: Text(
                        ctrl.importStatusText.isNotEmpty
                            ? ctrl.importStatusText
                            : ctrl.tr('正在导入模型…', 'Importing…'),
                      ),
                    ),
                    const SizedBox(width: 6),
                  ],
                  if (ctrl.exportingInochi) ...[
                    VlBadge(
                      tone: VlTone.primary,
                      dot: true,
                      child: Text(ctrl.tr('正在导出 .inx…', 'Exporting .inx…')),
                    ),
                    const SizedBox(width: 6),
                  ],
                  if (ctrl.obs.spoutActive) ...[
                    const VlBadge(
                      tone: VlTone.success,
                      dot: true,
                      child: Text('Spout2 LIVE'),
                    ),
                    const SizedBox(width: 6),
                  ],
                  if (ctrl.obs.cleanWindowOpen) ...[
                    VlBadge(
                      tone: VlTone.primary,
                      dot: true,
                      child: Text('OBS ${ctrl.obs.width}×${ctrl.obs.height}'),
                    ),
                    const SizedBox(width: 6),
                  ],
                  if (ctrl.vtsStatus.receiving) ...[
                    const VlBadge(
                      tone: VlTone.success,
                      dot: true,
                      child: Text('VTS LIVE'),
                    ),
                    const SizedBox(width: 6),
                  ],
                  VlIconButton(
                    icon: 'folder-open',
                    size: VlIconButtonSize.sm,
                    tone: VlIconButtonTone.neutral,
                    tooltip: ctrl.tr(
                      '打开或导入模型 (.l2rig.json / .inx / .inp / .moc3 / Spine / .psd) (Ctrl+O)',
                      'Open or Import Model (.l2rig.json / .inx / .inp / .moc3 / Spine / .psd) (Ctrl+O)',
                    ),
                    onPressed: ctrl.importingModel ? null : ctrl.openModelDialog,
                  ),
                  if (widget.onOpenImportDialog != null) ...[
                    const SizedBox(width: 4),
                    VlButton(
                      size: VlButtonSize.sm,
                      variant: VlButtonVariant.secondary,
                      icon: 'layers',
                      onPressed: ctrl.importingModel ? null : widget.onOpenImportDialog,
                      child: Text(ctrl.tr('导入', 'Import')),
                    ),
                  ],
                  if (widget.onOpenExportDialog != null) ...[
                    const SizedBox(width: 4),
                    VlButton(
                      size: VlButtonSize.sm,
                      variant: VlButtonVariant.secondary,
                      icon: 'download',
                      onPressed: ctrl.exportingInochi || ctrl.importingModel
                          ? null
                          : widget.onOpenExportDialog,
                      child: Text(ctrl.tr('导出 .inx', 'Export .inx')),
                    ),
                  ],
                  const SizedBox(width: 4),
                  VlIconButton(
                    icon: 'refresh',
                    size: VlIconButtonSize.sm,
                    tone: VlIconButtonTone.neutral,
                    tooltip: ctrl.tr('热重载当前模型 (Ctrl+R)', 'Reload rig (Ctrl+R)'),
                    onPressed: () => unawaited(ctrl.reloadRig()),
                  ),
                  const SizedBox(width: 4),
                  VlIconButton(
                    icon: 'download',
                    size: VlIconButtonSize.sm,
                    tone: VlIconButtonTone.secondary,
                    tooltip: ctrl.tr('渲染 D3D11 PNG 快照', 'Render D3D11 PNG snapshot'),
                    onPressed: () => unawaited(ctrl.captureSnapshotToTemp()),
                  ),
                  const SizedBox(width: 4),
                  VlIconButton(
                    icon: 'maximize',
                    size: VlIconButtonSize.sm,
                    tone: VlIconButtonTone.neutral,
                    tooltip: ctrl.tr('主窗口 OBS 纯净模式 (F11)', 'Pure OBS Stage Mode (F11)'),
                    onPressed: () => ctrl.togglePureObsMode(true),
                  ),
                  const SizedBox(width: 4),
                  VlButton(
                    size: VlButtonSize.sm,
                    variant: VlButtonVariant.neutral,
                    shape: VlButtonShape.pill,
                    icon: 'search',
                    onPressed: widget.onOpenCommandPalette,
                    child: Text(ctrl.tr('命令 Ctrl+K', 'Commands Ctrl+K')),
                  ),
                ],
              ),
            ),
          ),

        // Center Live Direct3D 11 GPU Surface
        Expanded(
          child: LayoutBuilder(
            builder: (context, constraints) {
              final rawDpr = MediaQuery.devicePixelRatioOf(context);
              final dpr = rawDpr.clamp(1.0, 2.5);
              final physW = (constraints.maxWidth * dpr).round().clamp(64, 4096);
              final physH = (constraints.maxHeight * dpr).round().clamp(64, 4096);
              if (ctrl.engineReady) {
                _scheduleTextureResize(ctrl, physW, physH);
                _queueNativeStageRectSync(ctrl, rawDpr, t.isDark);
              }

              return MouseRegion(
                cursor: _draggingStage ? SystemMouseCursors.grabbing : SystemMouseCursors.grab,
                onHover: (ev) {
                  if (_draggingStage ||
                      !ctrl.view.gazeFollowCursor ||
                      constraints.maxWidth <= 0 ||
                      constraints.maxHeight <= 0) {
                    return;
                  }
                  final nx = (ev.localPosition.dx / constraints.maxWidth) * 2.0 - 1.0;
                  final ny = -((ev.localPosition.dy / constraints.maxHeight) * 2.0 - 1.0);
                  ctrl.updateCursorGaze(nx, ny);
                },
                child: Listener(
                  onPointerSignal: (event) {
                    if (event is PointerScrollEvent) {
                      final factor = event.scrollDelta.dy < 0 ? 1.08 : 0.925;
                      ctrl.setZoom(ctrl.view.zoom * factor);
                    }
                  },
                  child: GestureDetector(
                    behavior: HitTestBehavior.opaque,
                    onDoubleTap: ctrl.resetCamera,
                    onPanStart: (_) {
                      if (!_draggingStage) setState(() => _draggingStage = true);
                    },
                    onPanUpdate: (details) {
                      if (constraints.maxWidth <= 0 || constraints.maxHeight <= 0) return;
                      final dx = (details.delta.dx / constraints.maxWidth) * 2.0;
                      final dy = -(details.delta.dy / constraints.maxHeight) * 2.0;
                      ctrl.panBy(dx, dy, liveDrag: true);
                    },
                    onPanEnd: (_) {
                      if (_draggingStage) setState(() => _draggingStage = false);
                      ctrl.finishStageDrag();
                    },
                    onPanCancel: () {
                      if (_draggingStage) setState(() => _draggingStage = false);
                      ctrl.finishStageDrag();
                    },
                    child: Stack(
                      key: _stageSurfaceKey,
                      fit: StackFit.expand,
                      children: [
                        if (ctrl.view.backdrop == BackdropMode.transparent && !pure)
                          RepaintBoundary(
                            child: CustomPaint(
                              painter: _CheckerboardPainter(
                                light: t.isDark
                                    ? const Color(0xFF1F242D)
                                    : const Color(0xFFEBEEF5),
                                dark: t.isDark
                                    ? const Color(0xFF151920)
                                    : const Color(0xFFDCE1EC),
                              ),
                            ),
                          )
                        else
                          ColoredBox(
                            color: pure && ctrl.view.backdrop == BackdropMode.transparent
                                ? const Color(0xFF00B140)
                                : stageBg,
                          ),

                        if (ctrl.textureId != null)
                          Positioned.fill(
                            child: RepaintBoundary(
                              child: Texture(
                                textureId: ctrl.textureId!,
                                filterQuality: FilterQuality.low,
                              ),
                            ),
                          )
                        else
                          Center(
                            child: SizedBox(
                              width: 360,
                              child: VlCard(
                                title: ctrl.tr('LangRig C++20 D3D11 舞台', 'LangRig C++20 D3D11 Stage'),
                                subtitle: ctrl.tr(
                                  '正在等待原生 Direct3D 11 渲染上下文就绪',
                                  'Waiting for native Direct3D 11 GPU surface',
                                ),
                                accentSide: VlCardAccentSide.left,
                                child: Column(
                                  crossAxisAlignment: CrossAxisAlignment.start,
                                  mainAxisSize: MainAxisSize.min,
                                  children: [
                                    Text(
                                      ctrl.tr(
                                        'Windows 桌面环境下将通过零拷贝 DXGI 共享纹理实时渲染 83 层网格与 480Hz 物理引擎。',
                                        'On Windows desktop, renders the 83-layer mesh and 480Hz physics engine via zero-copy DXGI shared GPU texture.',
                                      ),
                                      style: TextStyle(
                                        color: t.textSecondary,
                                        fontSize: scale.fontSm,
                                        height: 1.5,
                                      ),
                                    ),
                                    const SizedBox(height: 12),
                                    Wrap(
                                      spacing: 8,
                                      runSpacing: 8,
                                      children: [
                                        VlButton(
                                          variant: VlButtonVariant.primary,
                                          icon: 'folder-open',
                                          onPressed: ctrl.openModelDialog,
                                          child: Text(ctrl.tr('打开 / 导入模型', 'Open / Import Model')),
                                        ),
                                        if (widget.onOpenImportDialog != null)
                                          VlButton(
                                            variant: VlButtonVariant.secondary,
                                            icon: 'layers',
                                            onPressed: widget.onOpenImportDialog,
                                            child: Text(ctrl.tr('导入 .inx / .moc3 / Spine / .psd', 'Import .inx / .moc3 / Spine / .psd')),
                                          ),
                                      ],
                                    ),
                                  ],
                                ),
                              ),
                            ),
                          ),

                        // Subtle hover-only top-right escape hatch in pure OBS mode
                        // (completely invisible until cursor hovers the top-right corner)
                        if (pure)
                          Positioned(
                            top: 0,
                            right: 0,
                            width: 180,
                            height: 54,
                            child: MouseRegion(
                              onEnter: (_) {
                                setState(() => _pureCornerHover = true);
                                unawaited(ctrl.suspendNativeStage('pureHover'));
                              },
                              onExit: (_) {
                                setState(() => _pureCornerHover = false);
                                unawaited(ctrl.resumeNativeStage('pureHover'));
                              },
                              child: Align(
                                alignment: Alignment.topRight,
                                child: Padding(
                                  padding: const EdgeInsets.only(top: 10, right: 10),
                                  child: AnimatedOpacity(
                                    opacity: _pureCornerHover ? 1.0 : 0.0,
                                    duration: const Duration(milliseconds: 140),
                                    child: IgnorePointer(
                                      ignoring: !_pureCornerHover,
                                      child: VlButton(
                                        size: VlButtonSize.sm,
                                        variant: VlButtonVariant.neutral,
                                        icon: 'close',
                                        onPressed: () {
                                          setState(() => _pureCornerHover = false);
                                          unawaited(ctrl.resumeNativeStage('pureHover'));
                                          ctrl.togglePureObsMode(false);
                                        },
                                        child: Text(
                                          ctrl.tr('退出纯净 (Esc/F11)', 'Exit Pure (Esc/F11)'),
                                        ),
                                      ),
                                    ),
                                  ),
                                ),
                              ),
                            ),
                          ),
                      ],
                    ),
                  ),
                ),
              );
            },
          ),
        ),

        if (!hideChrome)
          // Bottom Flat Stage Controls Strip
          Container(
          padding: EdgeInsets.symmetric(horizontal: scale.panePad, vertical: 8),
          decoration: BoxDecoration(
            color: t.bgSurface,
            border: Border(top: BorderSide(color: t.dividerHairline)),
          ),
          child: Wrap(
            spacing: 10,
            runSpacing: 8,
            crossAxisAlignment: WrapCrossAlignment.center,
            alignment: WrapAlignment.spaceBetween,
            children: [
              VlSegmentedControl<BackdropMode>(
                size: VlSegmentSize.sm,
                value: ctrl.view.backdrop,
                options: [
                  VlSegmentOption(value: BackdropMode.valance, label: ctrl.tr('跟随主题', 'Theme')),
                  VlSegmentOption(value: BackdropMode.studio, label: ctrl.tr('亮白', 'Studio')),
                  VlSegmentOption(value: BackdropMode.dark, label: ctrl.tr('深蓝', 'Dark')),
                  VlSegmentOption(value: BackdropMode.chroma, label: ctrl.tr('绿幕', 'Chroma')),
                  VlSegmentOption(value: BackdropMode.transparent, label: ctrl.tr('透明', 'Alpha')),
                ],
                onChanged: ctrl.setBackdrop,
              ),
              Row(
                mainAxisSize: MainAxisSize.min,
                children: [
                  VlTag(
                    clickable: true,
                    active: ctrl.view.gazeFollowCursor,
                    tone: VlTone.primary,
                    size: VlTagSize.sm,
                    icon: 'eye',
                    onTap: () => ctrl.setGazeFollowCursor(!ctrl.view.gazeFollowCursor),
                    child: Text(ctrl.tr('目光跟随', 'Gaze')),
                  ),
                  if (!ctrl.isMoc3Runtime) ...[
                    const SizedBox(width: 6),
                    VlTag(
                      clickable: true,
                      active: ctrl.view.head9AxisEnabled,
                      tone: VlTone.secondary,
                      size: VlTagSize.sm,
                      icon: 'compass',
                      onTap: () => ctrl.setHead9AxisEnabled(!ctrl.view.head9AxisEnabled),
                      child: const Text('9-Axis'),
                    ),
                  ],
                  const SizedBox(width: 6),
                  VlTag(
                    clickable: true,
                    active: ctrl.view.showMeshWireframe,
                    tone: VlTone.warning,
                    size: VlTagSize.sm,
                    icon: 'grid',
                    onTap: () => ctrl.setWireframe(!ctrl.view.showMeshWireframe),
                    child: Text(ctrl.tr('网格线框', 'Mesh')),
                  ),
                  if (ctrl.hasSkeleton) ...[
                    const SizedBox(width: 6),
                    VlTag(
                      clickable: true,
                      active: ctrl.view.showSkeletonOverlay,
                      tone: VlTone.success,
                      size: VlTagSize.sm,
                      icon: 'layers',
                      onTap: () => ctrl.setSkeletonOverlay(!ctrl.view.showSkeletonOverlay),
                      child: Text(ctrl.tr('骨骼叠加', 'Bones')),
                    ),
                  ],
                  const SizedBox(width: 8),
                  VlButton(
                    size: VlButtonSize.sm,
                    variant: VlButtonVariant.neutral,
                    icon: 'reset',
                    onPressed: ctrl.resetCamera,
                    child: Text('${(ctrl.view.zoom * 100).round()}%'),
                  ),
                ],
              ),
            ],
          ),
        ),
      ],
    );
  }
}

class _CheckerboardPainter extends CustomPainter {
  const _CheckerboardPainter({required this.light, required this.dark});
  final Color light;
  final Color dark;

  @override
  void paint(Canvas canvas, Size size) {
    const double cell = 14.0;
    final pLight = Paint()..color = light;
    final pDark = Paint()..color = dark;
    canvas.drawRect(Offset.zero & size, pLight);
    for (double y = 0; y < size.height; y += cell) {
      final int row = (y / cell).floor();
      for (double x = (row.isEven ? 0 : cell); x < size.width; x += cell * 2) {
        canvas.drawRect(Rect.fromLTWH(x, y, cell, cell), pDark);
      }
    }
  }

  @override
  bool shouldRepaint(covariant _CheckerboardPainter oldDelegate) =>
      oldDelegate.light != light || oldDelegate.dark != dark;
}
