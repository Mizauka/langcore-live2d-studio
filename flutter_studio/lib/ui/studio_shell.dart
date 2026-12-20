import 'dart:async';

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../services/window_bridge.dart';
import '../state/studio_controller.dart';
import 'panels/expressions_panel.dart';
import 'panels/kinematics_panel.dart';
import 'panels/mcp_console_panel.dart';
import 'panels/params_panel.dart';
import 'panels/parts_panel.dart';
import 'panels/right_inspector_panel.dart';
import 'panels/settings_panel.dart';
import 'panels/tracking_panel.dart';
import 'stage_viewport.dart';

class StudioShell extends StatefulWidget {
  const StudioShell({super.key});

  @override
  State<StudioShell> createState() => _StudioShellState();
}

class _StudioShellState extends State<StudioShell> {
  void _openCommandPalette(StudioController ctrl) {
    final items = <VlCommandItem>[
      VlCommandItem(
        id: 'open-model',
        title: ctrl.tr('打开 LangRig 模型 (.l2rig.json)', 'Open LangRig Model (.l2rig.json)'),
        subtitle: 'Ctrl+O',
        icon: 'folder-open',
        onTrigger: () => unawaited(ctrl.openModelDialog()),
      ),
      VlCommandItem(
        id: 'reload-rig',
        title: ctrl.tr('热重载当前 .l2rig.json 模型', 'Hot-Reload Active .l2rig.json'),
        subtitle: 'Ctrl+R',
        icon: 'refresh',
        onTrigger: () => unawaited(ctrl.reloadRig()),
      ),
      VlCommandItem(
        id: 'save-rig',
        title: ctrl.tr('保存动力学修改至磁盘', 'Save Kinematics to .l2rig.json'),
        subtitle: 'Ctrl+S',
        icon: 'check',
        onTrigger: () => unawaited(ctrl.saveRig()),
      ),
      VlCommandItem(
        id: 'snapshot',
        title: ctrl.tr('渲染 D3D11 PNG 快照', 'Render D3D11 PNG Snapshot'),
        subtitle: 'Native Direct3D 11 WIC PNG',
        icon: 'download',
        onTrigger: () => unawaited(ctrl.captureSnapshotToTemp()),
      ),
      VlCommandItem(
        id: 'reset-camera',
        title: ctrl.tr('复位镜头视角', 'Reset Camera Framing'),
        subtitle: 'Ctrl+0',
        icon: 'reset',
        onTrigger: ctrl.resetCamera,
      ),
      VlCommandItem(
        id: 'reset-params',
        title: ctrl.tr('复位全部 68 个参数', 'Reset All 68 Parameters'),
        icon: 'sliders',
        onTrigger: () => unawaited(ctrl.resetAllParams()),
      ),
      VlCommandItem(
        id: 'ear-twitch-l',
        title: ctrl.tr('触发左耳抖动', 'Trigger Left Ear Twitch'),
        icon: 'sparkles',
        onTrigger: () => unawaited(ctrl.triggerEarTwitch('L')),
      ),
      VlCommandItem(
        id: 'ear-twitch-r',
        title: ctrl.tr('触发右耳抖动', 'Trigger Right Ear Twitch'),
        icon: 'sparkles',
        onTrigger: () => unawaited(ctrl.triggerEarTwitch('R')),
      ),
      VlCommandItem(
        id: 'tail-wag',
        title: ctrl.tr('触发尾巴开心摇摆', 'Trigger Tail Wag Burst'),
        icon: 'play',
        onTrigger: () => unawaited(ctrl.triggerTailWag()),
      ),
      VlCommandItem(
        id: 'toggle-wireframe',
        title: ctrl.tr('切换 D3D11 网格线框显示', 'Toggle D3D11 Mesh Wireframe'),
        icon: 'grid',
        onTrigger: () => ctrl.setWireframe(!ctrl.view.showMeshWireframe),
      ),
      VlCommandItem(
        id: 'toggle-theme',
        title: ctrl.tr('切换亮色 / 暗色主题', 'Toggle Light / Dark Theme'),
        icon: 'moon',
        onTrigger: () => ctrl.theme.toggleTheme(),
      ),
      for (final expr in ctrl.engineStatus.expressions)
        VlCommandItem(
          id: 'expr-$expr',
          title: ctrl.tr('切换表情：$expr', 'Set Expression: $expr'),
          subtitle: 'Expression preset',
          icon: 'heart',
          onTrigger: () => unawaited(ctrl.setExpressionById(expr)),
        ),
    ];

    unawaited(
      showVlCommandPalette(
        context: context,
        items: items,
        placeholder: ctrl.tr('搜索表情、动作、模型或窗口命令…', 'Search expressions, actions, rig commands…'),
      ),
    );
  }

  Widget _buildLeftPanel(StudioController ctrl) {
    return switch (ctrl.activeLeftSection) {
      'params' => const ParamsPanel(),
      'parts' => const PartsPanel(),
      'kinematics' => const KinematicsPanel(),
      'tracking' => const TrackingPanel(),
      'mcp' => const McpConsolePanel(),
      'settings' => const SettingsPanel(),
      _ => const ExpressionsPanel(),
    };
  }

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final t = context.vl;
    final scale = context.vlScale;
    final isDark = ctrl.theme.resolvedTheme == VlResolvedTheme.dark;

    final eng = ctrl.engineStatus;
    final centerPillText = eng.modelLoaded
        ? '${eng.modelName} · ${eng.partCount} ${ctrl.tr('部件', 'parts')} · ${eng.fps.round()} FPS'
        : ctrl.tr('LangRig Native Studio · 等待加载模型', 'LangRig Native Studio · Ready');

    return CallbackShortcuts(
      bindings: <ShortcutActivator, VoidCallback>{
        const SingleActivator(LogicalKeyboardKey.keyK, control: true): () =>
            _openCommandPalette(ctrl),
        const SingleActivator(LogicalKeyboardKey.keyO, control: true): () =>
            unawaited(ctrl.openModelDialog()),
        const SingleActivator(LogicalKeyboardKey.keyR, control: true): () =>
            unawaited(ctrl.reloadRig()),
        const SingleActivator(LogicalKeyboardKey.keyS, control: true): () =>
            unawaited(ctrl.saveRig()),
        const SingleActivator(LogicalKeyboardKey.digit0, control: true):
            ctrl.resetCamera,
      },
      child: Focus(
        autofocus: true,
        child: RepaintBoundary(
          key: ctrl.uiBoundaryKey,
          child: Scaffold(
          backgroundColor: t.bgBase,
          body: Stack(
            fit: StackFit.expand,
            children: [
              VlWorkbenchShell(
                isMobile: false,
                leftVisible: ctrl.leftVisible,
                rightVisible: ctrl.rightVisible,
                leftWidth: ctrl.leftWidth,
                rightWidth: ctrl.rightWidth,
                onLeftWidthChanged: ctrl.setLeftWidth,
                onRightWidthChanged: ctrl.setRightWidth,
                titlebar: _buildTitleBar(context, ctrl, t, scale, isDark, centerPillText),
                activity: VlActivityBar(
                  activeId: ctrl.activeLeftSection,
                  activeVisible: ctrl.leftVisible,
                  items: [
                    VlActivityItem(
                      id: 'expressions',
                      icon: 'sparkles',
                      label: ctrl.tr('表情与耳尾', 'Expressions'),
                      title: ctrl.tr('表情与独立耳尾控制', 'Expressions, Ears & Tail'),
                    ),
                    VlActivityItem(
                      id: 'params',
                      icon: 'sliders',
                      label: ctrl.tr('参数调试', 'Parameters'),
                      title: ctrl.tr('68 项 Live2D 参数滑块', '68 Live2D Parameters'),
                    ),
                    VlActivityItem(
                      id: 'parts',
                      icon: 'layers',
                      label: ctrl.tr('部件图层', 'Parts'),
                      title: ctrl.tr('83 件部件显隐与不透明度', '83 Parts & Layers'),
                    ),
                    VlActivityItem(
                      id: 'kinematics',
                      icon: 'code',
                      label: ctrl.tr('动力学配置', 'Kinematics'),
                      title: ctrl.tr('LangRig 脖子/头发/嘴唇实时热改', 'Live LangRig Kinematics'),
                    ),
                    VlActivityItem(
                      id: 'tracking',
                      icon: 'smartphone',
                      label: ctrl.tr('VTS 面捕', 'VTS Tracking'),
                      title: ctrl.tr('iPhone VTube Studio ARKit 52', 'iPhone VTS ARKit 52'),
                      secondaryTone: ctrl.vtsStatus.receiving,
                    ),
                    VlActivityItem(
                      id: 'mcp',
                      icon: 'terminal',
                      label: ctrl.tr('MCP & CLI', 'MCP & CLI'),
                      title: ctrl.tr('Agent MCP 与命令行远程控制台', 'MCP & CLI Control Server'),
                      secondaryTone: true,
                    ),
                  ],
                  bottomItems: [
                    VlActivityItem(
                      id: 'settings',
                      icon: 'settings',
                      label: ctrl.tr('外观与设置', 'Settings'),
                      title: ctrl.tr('Valance UI 主题与语言', 'Valance UI Theme & Locale'),
                    ),
                  ],
                  onSelect: (item) => ctrl.selectLeftSection(item.id),
                ),
                left: _buildLeftPanel(ctrl),
                center: StageViewport(
                  onOpenCommandPalette: () => _openCommandPalette(ctrl),
                ),
                right: const RightInspectorPanel(),
                statusbar: VlStatusBar(
                  brand: 'LANGRIG v1',
                  left: [
                    Text(eng.renderer),
                    if (eng.hotReloadCount > 0)
                      Text('reload #${eng.hotReloadCount}'),
                    Text(
                      ctrl.controlServer.isRunning
                          ? 'MCP/CLI ${ctrl.controlServer.baseUrl}'
                          : 'MCP/CLI OFF',
                    ),
                    if (ctrl.vtsStatus.connected)
                      Text(
                        ctrl.vtsStatus.receiving
                            ? 'VTS ${ctrl.vtsStatus.pps} pps'
                            : 'VTS waiting (${ctrl.vtsStatus.iphoneIp})',
                      ),
                  ],
                  right: [
                    Text(
                      '${ctrl.tr('镜头', 'Cam')} ${(ctrl.view.zoom * 100).round()}%',
                    ),
                    Text(
                      '${isDark ? ctrl.tr('暗色', 'Dark') : ctrl.tr('亮色', 'Light')} ${ctrl.theme.activePalette.name}',
                    ),
                  ],
                ),
              ),
              VlToastOverlay(controller: ctrl.toast, bottomOffset: 38),
            ],
          ),
        ),
        ),
      ),
    );
  }

  Widget _buildTitleBar(
    BuildContext context,
    StudioController ctrl,
    VlThemeTokens t,
    VlScaleMetrics scale,
    bool isDark,
    String centerPillText,
  ) {
    final bool hasWinControls = WindowBridge.isSupported;

    return GestureDetector(
      behavior: HitTestBehavior.translucent,
      onPanStart: (_) {
        if (hasWinControls) unawaited(WindowBridge.startDragging());
      },
      onDoubleTap: () {
        if (hasWinControls) unawaited(WindowBridge.toggleMaximize());
      },
      child: Container(
        decoration: BoxDecoration(
          border: Border(bottom: BorderSide(color: t.dividerHairline)),
        ),
        child: VlTitleBar(
          brandName: 'QITIDE',
          brandTag: 'LANGRIG STUDIO',
          centerText: centerPillText,
          centerActive: ctrl.engineStatus.modelLoaded,
          rightPadding: hasWinControls ? 0 : scale.panePad,
          right: Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              VlIconButton(
                icon: isDark ? 'sun' : 'moon',
                size: VlIconButtonSize.sm,
                tone: VlIconButtonTone.neutral,
                morphOnHover: true,
                tooltip: ctrl.tr('切换亮/暗主题', 'Toggle Light/Dark Theme'),
                onPressedWithOrigin: (origin) =>
                    ctrl.theme.toggleTheme(origin: origin),
              ),
              const SizedBox(width: 6),
              VlIconButton(
                icon: 'panel-left',
                size: VlIconButtonSize.sm,
                tone: VlIconButtonTone.primary,
                active: ctrl.leftVisible,
                circular: ctrl.leftVisible,
                morphOnHover: true,
                tooltip: ctrl.tr('切换左侧面板', 'Toggle Left Sidebar'),
                onPressed: ctrl.toggleLeftPanel,
              ),
              const SizedBox(width: 6),
              VlIconButton(
                icon: 'panel-right',
                size: VlIconButtonSize.sm,
                tone: VlIconButtonTone.secondary,
                active: ctrl.rightVisible,
                circular: ctrl.rightVisible,
                morphOnHover: true,
                tooltip: ctrl.tr('切换右侧检视器', 'Toggle Right Inspector'),
                onPressed: ctrl.toggleRightPanel,
              ),
              if (hasWinControls) ...[
                const SizedBox(width: 8),
                ValueListenableBuilder<bool>(
                  valueListenable: WindowBridge.maximizedListenable,
                  builder: (context, maximized, _) => SizedBox(
                    height: 42,
                    child: VlWindowControls(
                      maximized: maximized,
                      fillHeight: true,
                      edgeInsetRight: scale.panePad,
                      minimizeTooltip: ctrl.tr('最小化', 'Minimize'),
                      maximizeTooltip: ctrl.tr('最大化', 'Maximize'),
                      restoreTooltip: ctrl.tr('还原', 'Restore'),
                      closeTooltip: ctrl.tr('关闭', 'Close'),
                      onMinimize: () => unawaited(WindowBridge.minimize()),
                      onToggleMaximize: () =>
                          unawaited(WindowBridge.toggleMaximize()),
                      onClose: () => unawaited(WindowBridge.close()),
                    ),
                  ),
                ),
              ],
            ],
          ),
        ),
      ),
    );
  }
}
