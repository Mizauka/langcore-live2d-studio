import 'dart:async';

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../services/window_bridge.dart';
import '../state/studio_controller.dart';
import 'export_inochi_dialog.dart';
import 'import_model_dialog.dart';
import 'panels/agent_dashboard_panel.dart';
import 'panels/expressions_panel.dart';
import 'panels/extensions_panel.dart';
import 'panels/kinematics_panel.dart';
import 'panels/mcp_console_panel.dart';
import 'panels/obs_panel.dart';
import 'panels/params_panel.dart';
import 'panels/parts_panel.dart';
import 'panels/performance_panel.dart';
import 'panels/postfx_panel.dart';
import 'panels/right_inspector_panel.dart';
import 'panels/settings_panel.dart';
import 'panels/stage_control_bar.dart';
import 'panels/tracking_panel.dart';
import 'stage_viewport.dart';

class StudioShell extends StatefulWidget {
  const StudioShell({super.key});

  @override
  State<StudioShell> createState() => _StudioShellState();
}

class _StudioShellState extends State<StudioShell> {
  StudioController? _ctrlRef;

  @override
  void initState() {
    super.initState();
    HardwareKeyboard.instance.addHandler(_handleGlobalKeyEvent);
  }

  @override
  void dispose() {
    HardwareKeyboard.instance.removeHandler(_handleGlobalKeyEvent);
    super.dispose();
  }

  bool _handleGlobalKeyEvent(KeyEvent event) {
    if (event is! KeyDownEvent) return false;
    final ctrl = _ctrlRef;
    if (ctrl == null) return false;

    if (event.logicalKey == LogicalKeyboardKey.f11) {
      ctrl.togglePureObsMode();
      return true;
    }
    if (event.logicalKey == LogicalKeyboardKey.escape && ctrl.obs.pureObsMode) {
      ctrl.togglePureObsMode(false);
      return true;
    }
    return false;
  }

  void _openCommandPalette(StudioController ctrl) {
    final items = <VlCommandItem>[
      VlCommandItem(
        id: 'mode-stage',
        title: ctrl.tr('切换外壳模式：舞台模式 (Stage)', 'Switch Shell Mode: Stage'),
        subtitle: 'Ctrl+1',
        icon: 'monitor',
        onTrigger: () => ctrl.setShellMode(StudioShellMode.stage),
      ),
      VlCommandItem(
        id: 'mode-workspace',
        title: ctrl.tr('切换外壳模式：工作台模式 (Workspace + Agent)', 'Switch Shell Mode: Workspace'),
        subtitle: 'Ctrl+2',
        icon: 'layout',
        onTrigger: () => ctrl.setShellMode(StudioShellMode.workspace),
      ),
      VlCommandItem(
        id: 'mode-agent',
        title: ctrl.tr('切换外壳模式：智能体表演台 (Agent)', 'Switch Shell Mode: Agent'),
        subtitle: 'Ctrl+3',
        icon: 'sparkles',
        onTrigger: () => ctrl.setShellMode(StudioShellMode.agent),
      ),
      VlCommandItem(
        id: 'open-extensions',
        title: ctrl.tr('打开扩展与插件中心 (plugin.json v1)', 'Open Extensions & Plugins Center'),
        icon: 'tiles',
        onTrigger: () {
          ctrl.setShellMode(StudioShellMode.workspace);
          ctrl.selectLeftSection('extensions');
        },
      ),
      VlCommandItem(
        id: 'open-model',
        title: ctrl.tr(
          '打开或导入模型 (.l2rig.json / .inx / .inp / .moc3 / Spine / .psd)',
          'Open / Import Model (.l2rig.json / .inx / .inp / .moc3 / Spine / .psd)',
        ),
        subtitle: 'Ctrl+O',
        icon: 'folder-open',
        onTrigger: () => unawaited(ctrl.openModelDialog()),
      ),
      VlCommandItem(
        id: 'import-model-dialog',
        title: ctrl.tr(
          '导入外部模型向导与模型库 (.inx / .inp / .moc3 / Spine / .psd)',
          'Import External Model & Library (.inx / .inp / .moc3 / Spine / .psd)',
        ),
        subtitle: 'Ctrl+I',
        icon: 'layers',
        onTrigger: () => unawaited(showImportModelDialog(context)),
      ),
      VlCommandItem(
        id: 'export-inochi',
        title: ctrl.tr(
          '导出模型 (Inochi2D .inx / .inp 及本地导出插件)',
          'Export Model (Inochi2D .inx / .inp & Local Exporter Plugins)',
        ),
        subtitle: 'Ctrl+Shift+E',
        icon: 'download',
        onTrigger: () => unawaited(showExportInochiDialog(context)),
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
        title: ctrl.tr('复位全部参数', 'Reset All Parameters'),
        icon: 'sliders',
        onTrigger: () => unawaited(ctrl.resetAllParams()),
      ),
      if (!ctrl.isMoc3Runtime && ctrl.hasEarControls) ...[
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
      ],
      if (!ctrl.isMoc3Runtime && ctrl.hasTailControls)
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
        id: 'obs-spout-toggle',
        title: ctrl.obs.spoutActive
            ? ctrl.tr('关闭 OBS Spout2 推流', 'Stop OBS Spout2 Sender')
            : ctrl.tr('开启 OBS Spout2 透明推流', 'Start OBS Spout2 Sender'),
        subtitle: ctrl.obs.spoutSenderName,
        icon: 'rss',
        onTrigger: () => unawaited(ctrl.toggleSpout(!ctrl.obs.spoutEnabled)),
      ),
      VlCommandItem(
        id: 'obs-window-toggle',
        title: ctrl.obs.cleanWindowOpen
            ? ctrl.tr('关闭 OBS 独立纯净窗口', 'Close OBS Clean-Feed Window')
            : ctrl.tr('打开 OBS 独立纯净窗口', 'Open OBS Clean-Feed Window'),
        subtitle: '${ctrl.obs.width}×${ctrl.obs.height} · ${ctrl.obs.backdrop}',
        icon: 'external-link',
        onTrigger: () => unawaited(ctrl.toggleObsWindow(!ctrl.obs.cleanWindowOpen)),
      ),
      VlCommandItem(
        id: 'obs-pure-mode',
        title: ctrl.tr('切换主窗口 OBS 纯净模式', 'Toggle Pure OBS Stage Mode'),
        subtitle: 'F11 / Esc',
        icon: 'maximize',
        onTrigger: () => ctrl.togglePureObsMode(),
      ),
      VlCommandItem(
        id: 'open-perf-panel',
        title: ctrl.tr('打开性能监控面板 (FPS/采样率/CPU/GPU/显存)', 'Open Performance Monitor Panel'),
        icon: 'curve',
        onTrigger: () => ctrl.selectLeftSection('perf'),
      ),
      VlCommandItem(
        id: 'fps-60',
        title: ctrl.tr('设置帧率上限：60 FPS', 'Set Target FPS: 60'),
        icon: 'clock',
        onTrigger: () => unawaited(ctrl.setTargetFps(60)),
      ),
      VlCommandItem(
        id: 'fps-120',
        title: ctrl.tr('设置帧率上限：120 FPS', 'Set Target FPS: 120'),
        icon: 'clock',
        onTrigger: () => unawaited(ctrl.setTargetFps(120)),
      ),
      VlCommandItem(
        id: 'fps-144',
        title: ctrl.tr('设置帧率上限：144 FPS', 'Set Target FPS: 144'),
        icon: 'clock',
        onTrigger: () => unawaited(ctrl.setTargetFps(144)),
      ),
      VlCommandItem(
        id: 'fps-unlimited',
        title: ctrl.tr('设置帧率上限：不限帧率', 'Set Target FPS: Unlimited'),
        icon: 'clock',
        onTrigger: () => unawaited(ctrl.setTargetFps(0)),
      ),
      VlCommandItem(
        id: 'postfx-off',
        title: ctrl.tr('关闭后处理与着色器（零开销直通）', 'Disable Post-FX & Shaders (Bypass)'),
        icon: 'sun',
        onTrigger: () => unawaited(ctrl.setPostFxPreset('none')),
      ),
      VlCommandItem(
        id: 'postfx-anime-bloom',
        title: ctrl.tr('特效预设：二次元柔光 (Anime Bloom)', 'Post-FX Preset: Anime Bloom'),
        icon: 'sun',
        onTrigger: () => unawaited(ctrl.setPostFxPreset('anime_bloom')),
      ),
      VlCommandItem(
        id: 'postfx-cyber-neon',
        title: ctrl.tr('特效预设：赛博霓虹 (Cyber Neon)', 'Post-FX Preset: Cyber Neon'),
        icon: 'sun',
        onTrigger: () => unawaited(ctrl.setPostFxPreset('cyber_neon')),
      ),
      for (final sample in ctrl.postFx.samples)
        VlCommandItem(
          id: 'shader-${sample.id}',
          title: ctrl.tr('加载着色器示例：${sample.name}', 'Load Shader Sample: ${sample.name}'),
          subtitle: '${sample.id}.hlsl',
          icon: 'code',
          onTrigger: () => unawaited(ctrl.selectShaderSample(sample.id)),
        ),
      VlCommandItem(
        id: 'toggle-theme',
        title: ctrl.tr('切换亮色 / 暗色主题', 'Toggle Light / Dark Theme'),
        icon: 'moon',
        onTrigger: () => ctrl.theme.toggleTheme(),
      ),
      for (final expr in ctrl.modelExpressions)
        VlCommandItem(
          id: 'expr-${expr.id}',
          title: ctrl.tr('切换表情：${expr.nameZh}', 'Set Expression: ${expr.name}'),
          subtitle: expr.id,
          icon: 'heart',
          onTrigger: () => unawaited(ctrl.toggleExpressionById(expr.id)),
        ),
      for (final m in ctrl.modelMotions)
        VlCommandItem(
          id: 'motion-${m.id}',
          title: ctrl.tr('播放动作：${m.name}', 'Play Motion: ${m.name}'),
          subtitle: '${m.group} · ${m.duration.toStringAsFixed(1)}s',
          icon: 'play',
          onTrigger: () => unawaited(ctrl.controlMotion({
            'action': 'play',
            'id': m.id,
            'loop': m.loop,
          })),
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
      'postfx' => const PostFxPanel(),
      'obs' => const ObsPanel(),
      'mcp' => const McpConsolePanel(),
      'extensions' => const ExtensionsPanel(),
      'perf' => const PerformancePanel(),
      'settings' => const SettingsPanel(),
      _ => const ExpressionsPanel(),
    };
  }

  Widget _buildStatusBar(
    StudioController ctrl,
    bool isDark,
    String fpsCapLabel,
  ) {
    final eng = ctrl.engineStatus;
    final bool isV2 = eng.format == 'langrig/2.0' || ctrl.activeV2Session != null;
    return VlStatusBar(
      brand: isV2 ? 'LANGRIG v2' : 'LANGRIG v1',
      left: [
        Text(ctrl.shellMode.label(zh: ctrl.isZh).toUpperCase()),
        Text(fpsCapLabel),
        if (ctrl.obs.spoutActive) Text('Spout2: ${ctrl.obs.spoutSenderName}'),
        if (ctrl.obs.cleanWindowOpen) Text('OBS ${ctrl.obs.width}×${ctrl.obs.height}'),
        if (ctrl.postFx.active)
          Text(
            ctrl.postFx.isCustomShaderActive
                ? 'FX: ${ctrl.postFx.customShaderName.isNotEmpty ? ctrl.postFx.customShaderName : 'HLSL'}'
                : 'FX: ${ctrl.postFx.preset}',
          ),
        if (eng.hotReloadCount > 0) Text('reload #${eng.hotReloadCount}'),
        Text(
          ctrl.controlServer.isRunning ? 'MCP :${ctrl.controlServer.port}' : 'MCP OFF',
        ),
        if (ctrl.discoveredExtensions.isNotEmpty)
          Text('EXT:${ctrl.discoveredExtensions.length}'),
        if (ctrl.vtsStatus.connected)
          Text(
            ctrl.vtsStatus.receiving
                ? 'VTS LIVE'
                : 'VTS waiting (${ctrl.vtsStatus.iphoneIp})',
          ),
      ],
      right: [
        Text('${ctrl.tr('镜头', 'Cam')} ${(ctrl.view.zoom * 100).round()}%'),
        Text(
          '${isDark ? ctrl.tr('暗色', 'Dark') : ctrl.tr('亮色', 'Light')} ${ctrl.theme.activePalette.name}',
        ),
      ],
    );
  }

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    _ctrlRef = ctrl;
    final t = context.vl;
    final scale = context.vlScale;
    final isDark = ctrl.theme.resolvedTheme == VlResolvedTheme.dark;

    final eng = ctrl.engineStatus;
    final fpsCapLabel = ctrl.view.targetFps == 0
        ? ctrl.tr('不限帧率', 'MAX FPS')
        : '${ctrl.view.targetFps} FPS';
    // Keep the title bar clean & static (no ticking FPS/ms numbers); live metrics live in PerformancePanel!
    final centerPillText = eng.modelLoaded
        ? '${eng.modelName} · LangRig v1'
        : ctrl.tr('LangRig Native Studio · 等待加载模型', 'LangRig Native Studio · Ready');

    return CallbackShortcuts(
      bindings: <ShortcutActivator, VoidCallback>{
        const SingleActivator(LogicalKeyboardKey.keyK, control: true): () =>
            _openCommandPalette(ctrl),
        const SingleActivator(LogicalKeyboardKey.keyO, control: true): () =>
            unawaited(ctrl.openModelDialog()),
        const SingleActivator(LogicalKeyboardKey.keyI, control: true): () =>
            unawaited(showImportModelDialog(context)),
        const SingleActivator(LogicalKeyboardKey.keyE, control: true, shift: true): () =>
            unawaited(showExportInochiDialog(context)),
        const SingleActivator(LogicalKeyboardKey.keyR, control: true): () =>
            unawaited(ctrl.reloadRig()),
        const SingleActivator(LogicalKeyboardKey.keyS, control: true): () =>
            unawaited(ctrl.saveRig()),
        const SingleActivator(LogicalKeyboardKey.digit1, control: true): () =>
            ctrl.setShellMode(StudioShellMode.stage),
        const SingleActivator(LogicalKeyboardKey.digit2, control: true): () =>
            ctrl.setShellMode(StudioShellMode.workspace),
        const SingleActivator(LogicalKeyboardKey.digit3, control: true): () =>
            ctrl.setShellMode(StudioShellMode.agent),
        const SingleActivator(LogicalKeyboardKey.keyZ, control: true): () =>
            unawaited(ctrl.undoV2Edit()),
        const SingleActivator(LogicalKeyboardKey.keyY, control: true): () =>
            unawaited(ctrl.redoV2Edit()),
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
              if (ctrl.obs.pureObsMode)
                StageViewport(
                  onOpenCommandPalette: () => _openCommandPalette(ctrl),
                  pureObsMode: true,
                )
              else if (ctrl.shellMode == StudioShellMode.stage)
                Column(
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: [
                    _buildTitleBar(context, ctrl, t, scale, isDark, centerPillText),
                    Expanded(
                      child: StageViewport(
                        onOpenCommandPalette: () => _openCommandPalette(ctrl),
                        onOpenImportDialog: () => unawaited(showImportModelDialog(context)),
                        onOpenExportDialog: () => unawaited(showExportInochiDialog(context)),
                        compactStageMode: true,
                      ),
                    ),
                    const StageControlBar(),
                    _buildStatusBar(ctrl, isDark, fpsCapLabel),
                  ],
                )
              else if (ctrl.shellMode == StudioShellMode.agent)
                Column(
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: [
                    _buildTitleBar(context, ctrl, t, scale, isDark, centerPillText),
                    Expanded(
                      child: Row(
                        crossAxisAlignment: CrossAxisAlignment.stretch,
                        children: [
                          Expanded(
                            child: StageViewport(
                              onOpenCommandPalette: () => _openCommandPalette(ctrl),
                              onOpenImportDialog: () => unawaited(showImportModelDialog(context)),
                              onOpenExportDialog: () => unawaited(showExportInochiDialog(context)),
                            ),
                          ),
                          const SizedBox(
                            width: 392,
                            child: RepaintBoundary(child: AgentDashboardPanel()),
                          ),
                        ],
                      ),
                    ),
                    _buildStatusBar(ctrl, isDark, fpsCapLabel),
                  ],
                )
              else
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
                      label: ctrl.tr('表情与动作', 'Expressions'),
                      title: ctrl.tr('模型表情与动作播放控制', 'Model Expressions & Motions'),
                    ),
                    VlActivityItem(
                      id: 'params',
                      icon: 'sliders',
                      label: ctrl.tr('参数调试', 'Parameters'),
                      title: ctrl.tr('${eng.parameterCount} 项模型参数滑块', '${eng.parameterCount} Model Parameters'),
                    ),
                    VlActivityItem(
                      id: 'parts',
                      icon: 'layers',
                      label: ctrl.tr('部件图层', 'Parts'),
                      title: ctrl.tr('${eng.partCount} 件部件显隐与不透明度', '${eng.partCount} Parts & Layers'),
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
                      id: 'postfx',
                      icon: 'sun',
                      label: ctrl.tr('特效着色器', 'Post-FX'),
                      title: ctrl.tr('轻量 D3D11 后处理特效与自定义 HLSL 着色器', 'Lightweight D3D11 Post-FX & Custom HLSL Shaders'),
                      secondaryTone: ctrl.postFx.active,
                    ),
                    VlActivityItem(
                      id: 'obs',
                      icon: 'rss',
                      label: ctrl.tr('OBS 推流', 'OBS Output'),
                      title: ctrl.tr('Spout2 零拷贝 / 独立纯净窗口 / 浏览器源', 'Spout2, Clean Window & OBS Browser Source'),
                      secondaryTone: ctrl.obs.spoutActive || ctrl.obs.cleanWindowOpen,
                    ),
                    VlActivityItem(
                      id: 'mcp',
                      icon: 'terminal',
                      label: ctrl.tr('MCP & CLI', 'MCP & CLI'),
                      title: ctrl.tr('Agent MCP 与命令行远程控制台', 'MCP & CLI Control Server'),
                      secondaryTone: true,
                    ),
                    VlActivityItem(
                      id: 'extensions',
                      icon: 'tiles',
                      label: ctrl.tr('扩展插件', 'Extensions'),
                      title: ctrl.tr('统一插件生态 (plugin.json v1)', 'Unified Extensions Host (plugin.json v1)'),
                      secondaryTone: ctrl.discoveredExtensions.isNotEmpty,
                    ),
                  ],
                  bottomItems: [
                    VlActivityItem(
                      id: 'perf',
                      icon: 'curve',
                      label: ctrl.tr('性能监控', 'Performance'),
                      title: ctrl.tr('FPS、采样率、CPU/GPU 与内存显存监控', 'FPS, Sampling, CPU/GPU, RAM & VRAM'),
                    ),
                    VlActivityItem(
                      id: 'settings',
                      icon: 'settings',
                      label: ctrl.tr('外观与设置', 'Settings'),
                      title: ctrl.tr('Valance UI 主题、语言与帧率', 'Valance UI Theme, Locale & FPS'),
                    ),
                  ],
                  onSelect: (item) => ctrl.selectLeftSection(item.id),
                ),
                left: RepaintBoundary(child: _buildLeftPanel(ctrl)),
                center: StageViewport(
                  onOpenCommandPalette: () => _openCommandPalette(ctrl),
                  onOpenImportDialog: () => unawaited(showImportModelDialog(context)),
                  onOpenExportDialog: () => unawaited(showExportInochiDialog(context)),
                ),
                right: const RepaintBoundary(child: RightInspectorPanel()),
                statusbar: _buildStatusBar(ctrl, isDark, fpsCapLabel),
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
          center: Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              VlSegmentedControl<StudioShellMode>(
                size: VlSegmentSize.sm,
                surface: VlSegmentSurface.base,
                value: ctrl.shellMode,
                options: [
                  VlSegmentOption(
                    value: StudioShellMode.stage,
                    label: ctrl.tr('舞台', 'Stage'),
                    icon: 'monitor',
                    tooltip: 'Ctrl+1',
                  ),
                  VlSegmentOption(
                    value: StudioShellMode.workspace,
                    label: ctrl.tr('工作台', 'Workspace'),
                    icon: 'layout',
                    tooltip: 'Ctrl+2',
                  ),
                  VlSegmentOption(
                    value: StudioShellMode.agent,
                    label: ctrl.tr('智能体', 'Agent'),
                    icon: 'sparkles',
                    tooltip: 'Ctrl+3',
                  ),
                ],
                onChanged: ctrl.setShellMode,
              ),
              if (ctrl.engineStatus.modelLoaded) ...[
                const SizedBox(width: 10),
                Container(
                  height: 26,
                  padding: const EdgeInsets.symmetric(horizontal: 10),
                  decoration: ShapeDecoration(
                    color: t.bgBase,
                    shape: const StadiumBorder(),
                  ),
                  child: Row(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      Container(
                        width: 6,
                        height: 6,
                        decoration: BoxDecoration(
                          color: t.primary.base,
                          shape: BoxShape.circle,
                        ),
                      ),
                      const SizedBox(width: 6),
                      Text(
                        ctrl.engineStatus.modelName,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: TextStyle(
                          color: t.textSecondary,
                          fontSize: scale.fontXs,
                          fontWeight: FontWeight.w600,
                        ),
                      ),
                    ],
                  ),
                ),
              ],
            ],
          ),
          rightPadding: hasWinControls ? 0 : scale.panePad,
          right: Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              if (ctrl.shellMode == StudioShellMode.workspace) ...[
                VlIconButton(
                  icon: 'curve',
                  size: VlIconButtonSize.sm,
                  tone: VlIconButtonTone.neutral,
                  active: ctrl.leftVisible && ctrl.activeLeftSection == 'perf',
                  circular: ctrl.leftVisible && ctrl.activeLeftSection == 'perf',
                  morphOnHover: true,
                  tooltip: ctrl.tr('性能监控面板', 'Performance Monitor'),
                  onPressed: () => ctrl.selectLeftSection('perf'),
                ),
                const SizedBox(width: 6),
              ],
              VlIconButton(
                icon: isDark ? 'sun' : 'moon',
                size: VlIconButtonSize.sm,
                tone: VlIconButtonTone.neutral,
                morphOnHover: true,
                tooltip: ctrl.tr('切换亮/暗主题', 'Toggle Light/Dark Theme'),
                onPressedWithOrigin: (origin) =>
                    ctrl.theme.toggleTheme(origin: origin),
              ),
              if (ctrl.shellMode == StudioShellMode.workspace) ...[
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
              ],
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
