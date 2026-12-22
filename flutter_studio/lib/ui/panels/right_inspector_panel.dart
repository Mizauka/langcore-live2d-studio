import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../models/studio_models.dart';
import '../../state/studio_controller.dart';
import 'agent_dashboard_panel.dart';

class RightInspectorPanel extends StatelessWidget {
  const RightInspectorPanel({super.key});

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final t = context.vl;
    final scale = context.vlScale;

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Container(
          decoration: BoxDecoration(
            color: t.bgSurface,
            border: Border(bottom: BorderSide(color: t.dividerHairline)),
          ),
          padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 6),
          child: VlSegmentedControl<String>(
            size: VlSegmentSize.sm,
            surface: VlSegmentSurface.base,
            fullWidth: true,
            compactLabels: true,
            value: ctrl.activeRightTab,
            options: [
              VlSegmentOption(
                value: 'physics',
                label: ctrl.tr('物理', 'Physics'),
              ),
              VlSegmentOption(
                value: 'view',
                label: ctrl.tr('镜头', 'View'),
              ),
              const VlSegmentOption(
                value: 'agent',
                label: 'Agent',
              ),
              VlSegmentOption(
                value: 'logs',
                label: ctrl.tr('日志', 'Logs'),
              ),
            ],
            onChanged: ctrl.selectRightTab,
          ),
        ),
        Expanded(
          child: switch (ctrl.activeRightTab) {
            'view' => _buildViewTab(context, ctrl, t, scale),
            'agent' => const AgentDashboardPanel(embedded: true),
            'logs' => _buildLogsTab(context, ctrl, t, scale),
            _ => _buildPhysicsTab(context, ctrl, t, scale),
          },
        ),
      ],
    );
  }

  Widget _buildPhysicsTab(
    BuildContext context,
    StudioController ctrl,
    VlThemeTokens t,
    VlScaleMetrics scale,
  ) {
    final p = ctrl.physics;
    final bool isMoc3 = ctrl.isMoc3Runtime;
    void commit() => unawaited(ctrl.applyPhysicsPatch(p.toJson()));

    return VlScrollArea(
      padding: EdgeInsets.all(scale.panePad),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Row(
            children: [
              Expanded(
                child: VlSwitch(
                  value: p.enabled,
                  label: isMoc3
                      ? ctrl.tr(
                          '原生 .physics3 物理 (${ctrl.engineStatus.moc3PhysicsGroups} 组)',
                          'Native .physics3 (${ctrl.engineStatus.moc3PhysicsGroups} groups)',
                        )
                      : ctrl.tr('启用 480Hz 物理', '480Hz Physics'),
                  onChanged: (v) {
                    p.enabled = v;
                    commit();
                  },
                ),
              ),
              VlButton(
                size: VlButtonSize.sm,
                variant: VlButtonVariant.neutral,
                icon: 'reset',
                onPressed: () =>
                    unawaited(ctrl.applyPhysicsPatch(const {}, reset: true)),
                child: Text(ctrl.tr('重置', 'Reset')),
              ),
            ],
          ),
          const SizedBox(height: 12),
          const VlDivider(),
          const SizedBox(height: 12),

          VlSlider(
            label: isMoc3
                ? ctrl.tr('全局物理强度 (.physics3)', 'Physics3 Global Intensity')
                : ctrl.tr('头发弹性刚度', 'Hair Stiffness'),
            value: p.hairStiffness,
            min: isMoc3 ? 0.0 : 0.3,
            max: 2.0,
            step: 0.05,
            onChanged: (v) {
              p.hairStiffness = v;
              commit();
            },
          ),
          const SizedBox(height: 10),
          VlSlider(
            label: ctrl.tr('拖拽物理惯性 (VTS 手感)', 'Dragging Physics'),
            value: p.dragPhysicsStrength.clamp(0.0, 2.0),
            min: 0.0,
            max: 2.0,
            step: 0.05,
            unit: 'x',
            tone: VlTone.secondary,
            onChanged: (v) {
              p.dragPhysicsStrength = v;
              commit();
            },
          ),
          if (!isMoc3) ...[
            const SizedBox(height: 10),
            VlSlider(
              label: ctrl.tr('头发平滑阻尼', 'Hair Damping'),
              value: p.hairDamping,
              min: 0.2,
              max: 1.4,
              step: 0.02,
              onChanged: (v) {
                p.hairDamping = v;
                commit();
              },
            ),
            if (ctrl.hasEarControls) ...[
              const SizedBox(height: 10),
              VlSlider(
                label: ctrl.tr('兽耳弹性', 'Ear Bounce'),
                value: p.earBounce,
                min: 0.0,
                max: 2.0,
                step: 0.05,
                onChanged: (v) {
                  p.earBounce = v;
                  commit();
                },
              ),
            ],
            const SizedBox(height: 10),
            VlSlider(
              label: ctrl.tr('服装与丝带摆动', 'Cloth & Ribbon'),
              value: p.clothIntensity,
              min: 0.0,
              max: 2.0,
              step: 0.05,
              onChanged: (v) {
                p.clothIntensity = v;
                commit();
              },
            ),
            const SizedBox(height: 10),
            VlSlider(
              label: ctrl.tr('胸部物理幅度', 'Bust Physics'),
              value: p.bustIntensity,
              min: 0.0,
              max: 1.8,
              step: 0.05,
              tone: VlTone.secondary,
              onChanged: (v) {
                p.bustIntensity = v;
                commit();
              },
            ),
            const SizedBox(height: 10),
            VlSlider(
              label: ctrl.tr('胸部柔软度', 'Bust Softness'),
              value: p.bustSoftness,
              min: 0.4,
              max: 1.8,
              step: 0.05,
              tone: VlTone.secondary,
              onChanged: (v) {
                p.bustSoftness = v;
                commit();
              },
            ),
            const SizedBox(height: 10),
            VlSlider(
              label: ctrl.tr('瞳孔果冻微颤', 'Eye Jelly'),
              value: p.eyeJellyIntensity,
              min: 0.0,
              max: 1.8,
              step: 0.05,
              onChanged: (v) {
                p.eyeJellyIntensity = v;
                commit();
              },
            ),
          ],
          const SizedBox(height: 14),
          const VlDivider(),
          const SizedBox(height: 12),

          if (ctrl.modelMotions.isNotEmpty) ...[
            VlSwitch(
              value: ctrl.motionStatus.idleEnabled,
              label: ctrl.tr('背景待机动画 (Idle)', 'Background Idle Motion'),
              onChanged: (v) => unawaited(ctrl.controlMotion({
                'action': 'setIdle',
                'enabled': v,
              })),
            ),
            const SizedBox(height: 10),
          ],
          VlSwitch(
            value: p.breathEnabled,
            label: ctrl.tr('自然呼吸律动', 'Idle Breath'),
            onChanged: (v) {
              p.breathEnabled = v;
              commit();
            },
          ),
          if (p.breathEnabled) ...[
            const SizedBox(height: 10),
            VlSlider(
              label: ctrl.tr('呼吸频率', 'Breath Speed'),
              value: p.breathSpeed.clamp(0.4, 2.2),
              min: 0.4,
              max: 2.2,
              step: 0.05,
              unit: 'x',
              onChanged: (v) {
                p.breathSpeed = v;
                commit();
              },
            ),
            const SizedBox(height: 10),
            VlSlider(
              label: ctrl.tr('呼吸幅度', 'Breath Amp'),
              value: p.breathAmp.clamp(0.0, 1.4),
              min: 0.0,
              max: 1.4,
              step: 0.05,
              unit: 'x',
              onChanged: (v) {
                p.breathAmp = v;
                commit();
              },
            ),
          ],
          const SizedBox(height: 10),
          VlSwitch(
            value: p.autoBlink,
            label: ctrl.tr('自动眨眼', 'Auto Blink'),
            onChanged: (v) {
              p.autoBlink = v;
              commit();
            },
          ),
          const SizedBox(height: 10),
          VlSlider(
            label: ctrl.tr('眨眼间隔', 'Blink Interval'),
            value: p.blinkInterval,
            min: 1.5,
            max: 7.0,
            step: 0.1,
            unit: 's',
            onChanged: (v) {
              p.blinkInterval = v;
              commit();
            },
          ),
          if (!isMoc3) ...[
            const SizedBox(height: 10),
            VlSwitch(
              value: p.ledPulse,
              label: ctrl.tr('荧光装饰呼吸灯', 'Glow Accent Pulse'),
              onChanged: (v) {
                p.ledPulse = v;
                commit();
              },
            ),
          ],
        ],
      ),
    );
  }

  Widget _buildViewTab(
    BuildContext context,
    StudioController ctrl,
    VlThemeTokens t,
    VlScaleMetrics scale,
  ) {
    final v = ctrl.view;
    return VlScrollArea(
      padding: EdgeInsets.all(scale.panePad),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          VlCard(
            padding: VlCardPadding.sm,
            title: ctrl.tr('镜头与构图', 'Camera Framing'),
            extra: VlButton(
              size: VlButtonSize.xs,
              variant: VlButtonVariant.neutral,
              onPressed: ctrl.resetCamera,
              child: Text(ctrl.tr('重置', 'Reset')),
            ),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                VlSlider(
                  label: ctrl.tr('缩放倍率', 'Zoom'),
                  value: v.zoom,
                  min: 0.5,
                  max: 4.5,
                  step: 0.05,
                  unit: 'x',
                  onChanged: ctrl.setZoom,
                ),
                const SizedBox(height: 10),
                VlSlider(
                  label: ctrl.tr('水平平移 X', 'Pan X'),
                  value: v.panX,
                  min: -1.5,
                  max: 1.5,
                  step: 0.02,
                  onChanged: ctrl.setPanX,
                ),
                const SizedBox(height: 10),
                VlSlider(
                  label: ctrl.tr('垂直平移 Y', 'Pan Y'),
                  value: v.panY,
                  min: -2.5,
                  max: 1.5,
                  step: 0.02,
                  onChanged: ctrl.setPanY,
                ),
                const SizedBox(height: 12),
                Wrap(
                  spacing: 6,
                  runSpacing: 6,
                  children: [
                    VlButton(
                      size: VlButtonSize.sm,
                      variant: VlButtonVariant.neutral,
                      onPressed: () => unawaited(ctrl.applyViewPatch({
                        'zoom': 1.02,
                        'panX': 0.0,
                        'panY': 0.0,
                      })),
                      child: Text(ctrl.tr('全身', 'Full Body')),
                    ),
                    VlButton(
                      size: VlButtonSize.sm,
                      variant: VlButtonVariant.neutral,
                      onPressed: () => unawaited(ctrl.applyViewPatch({
                        'zoom': 2.0,
                        'panX': 0.0,
                        'panY': -0.68,
                      })),
                      child: Text(ctrl.tr('半身', 'Upper Body')),
                    ),
                    VlButton(
                      size: VlButtonSize.sm,
                      variant: VlButtonVariant.neutral,
                      onPressed: () => unawaited(ctrl.applyViewPatch({
                        'zoom': 3.4,
                        'panX': 0.0,
                        'panY': -1.25,
                      })),
                      child: Text(ctrl.tr('面部特写', 'Face Closeup')),
                    ),
                  ],
                ),
              ],
            ),
          ),
          const SizedBox(height: 12),
          VlCard(
            padding: VlCardPadding.sm,
            title: ctrl.tr('帧率与性能 (FPS)', 'Frame Rate (FPS)'),
            extra: VlBadge(
              size: VlBadgeSize.xs,
              tone: VlTone.primary,
              child: Text(
                '${ctrl.engineStatus.fps.toStringAsFixed(0)} FPS'
                '${ctrl.engineStatus.renderMs > 0 ? ' · ${ctrl.engineStatus.renderMs.toStringAsFixed(1)}ms' : ''}',
              ),
            ),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                Wrap(
                  spacing: 6,
                  runSpacing: 6,
                  children: [
                    for (final fps in kTargetFpsPresets)
                      VlTag(
                        clickable: true,
                        active: v.targetFps == fps,
                        tone: fps >= 120 || fps == 0
                            ? VlTone.secondary
                            : VlTone.primary,
                        size: VlTagSize.sm,
                        onTap: () => unawaited(ctrl.setTargetFps(fps)),
                        child: Text(
                          fps == 0 ? ctrl.tr('不限', 'Max') : '$fps',
                        ),
                      ),
                  ],
                ),
                const SizedBox(height: 8),
                Text(
                  ctrl.tr(
                    '独立高精度 C++20 渲染线程 + 三缓冲 DXGI 纹理，支持 60/90/120/144/240 FPS 与不限帧率。',
                    'Dedicated high-resolution C++20 render thread with triple-buffered DXGI textures.',
                  ),
                  style: TextStyle(
                    color: t.textMuted,
                    fontSize: scale.fontXs,
                    height: 1.4,
                  ),
                ),
              ],
            ),
          ),
          const SizedBox(height: 12),
          VlCard(
            padding: VlCardPadding.sm,
            title: ctrl.tr('渲染选项', 'Render Options'),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                if (!ctrl.isMoc3Runtime) ...[
                  VlSwitch(
                    value: v.head9AxisEnabled,
                    label: ctrl.tr('9 轴面部透视网格', '9-Axis Head Grids'),
                    onChanged: ctrl.setHead9AxisEnabled,
                  ),
                  const SizedBox(height: 10),
                ],
                VlSwitch(
                  value: v.showMeshWireframe,
                  label: ctrl.tr('显示 D3D11 变形网格', 'Show Mesh Wireframe'),
                  onChanged: ctrl.setWireframe,
                ),
                const SizedBox(height: 10),
                VlSwitch(
                  value: v.gazeFollowCursor,
                  label: ctrl.tr('鼠标悬停视线跟随', 'Cursor Gaze Follow'),
                  onChanged: ctrl.setGazeFollowCursor,
                ),
                const SizedBox(height: 10),
                VlSwitch(
                  value: v.renderPaused,
                  label: ctrl.tr('暂停渲染（省电）', 'Pause Render'),
                  onChanged: (paused) =>
                      unawaited(ctrl.applyViewPatch({'renderPaused': paused})),
                ),
              ],
            ),
          ),
        ],
      ),
    );
  }

  Widget _buildLogsTab(
    BuildContext context,
    StudioController ctrl,
    VlThemeTokens t,
    VlScaleMetrics scale,
  ) {
    final logs = ctrl.controlLogs;
    if (logs.isEmpty) {
      return Center(
        child: VlEmptyState(
          icon: 'terminal',
          title: ctrl.tr('暂无 MCP/CLI 请求', 'No MCP/CLI logs yet'),
        ),
      );
    }
    return ListView.separated(
      padding: EdgeInsets.all(scale.panePad),
      itemCount: logs.length,
      separatorBuilder: (_, _) => const SizedBox(height: 6),
      itemBuilder: (context, index) {
        final e = logs[index];
        final hh = e.timestamp.hour.toString().padLeft(2, '0');
        final mm = e.timestamp.minute.toString().padLeft(2, '0');
        final ss = e.timestamp.second.toString().padLeft(2, '0');
        return Container(
          padding: const EdgeInsets.all(8),
          decoration: BoxDecoration(
            color: t.bgElevated,
            border: Border.all(color: t.dividerHairline),
          ),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Row(
                children: [
                  VlBadge(
                    size: VlBadgeSize.xs,
                    tone: e.statusCode < 300 ? VlTone.success : VlTone.danger,
                    child: Text('${e.method} ${e.statusCode}'),
                  ),
                  const SizedBox(width: 6),
                  Expanded(
                    child: Text(
                      e.path,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(
                        color: t.textPrimary,
                        fontSize: 11,
                        fontWeight: FontWeight.w700,
                        fontFamily: 'Consolas',
                      ),
                    ),
                  ),
                  Text(
                    '$hh:$mm:$ss',
                    style: TextStyle(
                      color: t.textMuted,
                      fontSize: 10,
                      fontFamily: 'Consolas',
                    ),
                  ),
                ],
              ),
              if (e.summary.isNotEmpty) ...[
                const SizedBox(height: 4),
                Text(
                  e.summary,
                  style: TextStyle(color: t.textSecondary, fontSize: 11),
                ),
              ],
            ],
          ),
        );
      },
    );
  }
}
