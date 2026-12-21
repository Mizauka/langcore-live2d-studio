import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../models/studio_models.dart';
import '../../state/studio_controller.dart';

class ExpressionsPanel extends StatelessWidget {
  const ExpressionsPanel({super.key});

  static String _pickExprIcon(String id) {
    final l = id.toLowerCase();
    if (l == 'default' || l == 'neutral') return 'user';
    if (l.contains('love') || l.contains('heart') || l.contains('happy') || l.contains('smile')) {
      return 'heart';
    }
    if (l.contains('cry') || l.contains('tear') || l.contains('sad')) return 'moon';
    if (l.contains('angry') || l.contains('mad') || l.contains('shock') || l.contains('surpris')) {
      return 'alert-circle';
    }
    if (l.contains('shy') || l.contains('blush') || l.contains('star')) return 'star';
    if (l.contains('focus') || l.contains('eye') || l.contains('wink')) return 'eye';
    if (l.contains('sleep')) return 'moon';
    return 'sparkles';
  }

  static String _formatSec(double sec) {
    if (sec <= 0) return '--';
    return '${sec.toStringAsFixed(sec >= 10 ? 1 : 2)}s';
  }

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final t = context.vl;
    final scale = context.vlScale;

    final exprItems = ctrl.modelExpressions;
    final nonDefaultExprCount = exprItems.where((e) => e.id != 'default').length;
    final motions = ctrl.modelMotions;
    final ms = ctrl.motionStatus;

    final skClipsRaw = ctrl.skeletonStatus['clips'];
    final List<String> spineClips = (ctrl.hasSkeleton && skClipsRaw is List)
        ? skClipsRaw
            .map((e) => e is Map ? (e['name'] ?? e['id'] ?? '').toString() : e.toString())
            .where((s) => s.isNotEmpty)
            .toList(growable: false)
        : const [];
    final activeSpineClip = (ctrl.skeletonStatus['activeClip'] ?? '').toString();
    final spineClipPlaying = ctrl.skeletonStatus['clipPlaying'] == true;

    final totalMotionCount = motions.length + spineClips.length;
    final headerBadge = totalMotionCount > 0
        ? '$nonDefaultExprCount / $totalMotionCount'
        : '$nonDefaultExprCount';

    final earL = ctrl.params['ParamEarL'] ?? 0.0;
    final earR = ctrl.params['ParamEarR'] ?? 0.0;
    final tailSide = ctrl.params['ParamTailSide'] ?? 1.0;
    final tailPos = ctrl.params['ParamTailPos'] ?? 0.0;
    final tailHeight = ctrl.params['ParamTailHeight'] ?? 0.0;
    final tailSway = ctrl.params['ParamTailSway'] ?? 0.0;

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        VlPanelHeader(
          title: ctrl.tr('表情与动作', 'Expressions & Motions'),
          badge: headerBadge,
          action: VlButton(
            size: VlButtonSize.sm,
            variant: VlButtonVariant.neutral,
            icon: 'reset',
            onPressed: () {
              unawaited(ctrl.resetAllParams());
              if (ms.playing || ms.paused || ms.activeMotion.isNotEmpty) {
                unawaited(ctrl.controlMotion({'action': 'stop'}));
              }
            },
            child: Text(ctrl.tr('复位', 'Reset')),
          ),
        ),
        const VlDivider(),
        Expanded(
          child: VlScrollArea(
            padding: EdgeInsets.all(scale.panePad),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                // 1. Model Expressions (100% driven by loaded model's manifest)
                VlSectionHeader(
                  title: ctrl.tr('模型表情', 'Expressions'),
                  meta: ctrl.isMoc3Runtime && ctrl.activeExpressions.length > 1
                      ? ctrl.tr(
                          '已叠加 ${ctrl.activeExpressions.length} 项',
                          '${ctrl.activeExpressions.length} active',
                        )
                      : ctrl.activeExpression,
                ),
                const SizedBox(height: 8),
                if (nonDefaultExprCount == 0)
                  VlCard(
                    padding: VlCardPadding.sm,
                    child: Text(
                      ctrl.tr(
                        '当前模型未附带 .exp3.json 表情预设（可在下方播放配套动作或在「参数调试」手动调节）。',
                        'This model has no bundled .exp3.json expressions. Play its motions below or adjust parameters.',
                      ),
                      style: TextStyle(color: t.textMuted, fontSize: scale.fontXs),
                    ),
                  )
                else ...[
                  GridView.count(
                    crossAxisCount: 2,
                    shrinkWrap: true,
                    physics: const NeverScrollableScrollPhysics(),
                    mainAxisSpacing: 8,
                    crossAxisSpacing: 8,
                    childAspectRatio: 2.75,
                    children: [
                      for (final ex in exprItems)
                        _buildExpressionButton(ctrl, ex),
                    ],
                  ),
                  if (ctrl.isMoc3Runtime) ...[
                    const SizedBox(height: 6),
                    Text(
                      ctrl.tr(
                        '提示：.moc3 表情支持点击叠加/取消，点击「默认」一键清空。',
                        'Tip: .moc3 expressions can be toggled & stacked; click Default to clear.',
                      ),
                      style: TextStyle(color: t.textMuted, fontSize: scale.fontXs),
                    ),
                  ],
                ],

                // 2. Bundled Live2D .motion3.json Motions
                if (motions.isNotEmpty) ...[
                  const SizedBox(height: 16),
                  const VlDivider(),
                  const SizedBox(height: 12),
                  _buildMoc3MotionsSection(context, ctrl, t, scale, motions, ms),
                ],

                // 3. Spine Skeleton Timeline Clips (when a Spine model is loaded)
                if (spineClips.isNotEmpty) ...[
                  const SizedBox(height: 16),
                  const VlDivider(),
                  const SizedBox(height: 12),
                  VlSectionHeader(
                    title: ctrl.tr('骨骼动画片段', 'Skeleton Clips'),
                    meta: spineClipPlaying ? activeSpineClip : '${spineClips.length}',
                  ),
                  const SizedBox(height: 8),
                  Wrap(
                    spacing: 6,
                    runSpacing: 6,
                    children: [
                      for (final c in spineClips)
                        VlButton(
                          size: VlButtonSize.sm,
                          variant: (spineClipPlaying && c == activeSpineClip)
                              ? VlButtonVariant.primary
                              : VlButtonVariant.neutral,
                          icon: (spineClipPlaying && c == activeSpineClip) ? 'square' : 'play',
                          onPressed: () => unawaited(ctrl.controlSkeletonClip({
                            'action': (spineClipPlaying && c == activeSpineClip) ? 'stop' : 'play',
                            'name': c,
                            'loop': true,
                          })),
                          child: Text(c),
                        ),
                    ],
                  ),
                ],

                // 4. Independent Ears Card (shown ONLY for models declaring ParamEarL/ParamEarR)
                if (ctrl.hasEarControls) ...[
                  const SizedBox(height: 16),
                  const VlDivider(),
                  const SizedBox(height: 12),
                  VlSectionHeader(
                    title: ctrl.tr('独立兽耳控制', 'Independent Ears'),
                  ),
                  const SizedBox(height: 8),
                  VlCard(
                    padding: VlCardPadding.sm,
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.stretch,
                      children: [
                        if (!ctrl.isMoc3Runtime) ...[
                          Row(
                            children: [
                              Expanded(
                                child: VlButton(
                                  size: VlButtonSize.sm,
                                  variant: VlButtonVariant.primarySoft,
                                  onPressed: () => unawaited(ctrl.triggerEarTwitch('L')),
                                  child: Text(ctrl.tr('左耳抖一下', 'Twitch L')),
                                ),
                              ),
                              const SizedBox(width: 6),
                              Expanded(
                                child: VlButton(
                                  size: VlButtonSize.sm,
                                  variant: VlButtonVariant.primarySoft,
                                  onPressed: () => unawaited(ctrl.triggerEarTwitch('R')),
                                  child: Text(ctrl.tr('右耳抖一下', 'Twitch R')),
                                ),
                              ),
                              const SizedBox(width: 6),
                              VlButton(
                                size: VlButtonSize.sm,
                                variant: VlButtonVariant.secondary,
                                onPressed: () => unawaited(ctrl.triggerEarTwitch('both')),
                                child: Text(ctrl.tr('双耳', 'Both')),
                              ),
                            ],
                          ),
                          const SizedBox(height: 12),
                        ],
                        VlSlider(
                          label: ctrl.tr('左耳立起 / 耷拉', 'Left Ear Perk / Droop'),
                          value: earL,
                          min: -1.0,
                          max: 1.0,
                          step: 0.02,
                          onChanged: (v) => unawaited(ctrl.setParam('ParamEarL', v)),
                        ),
                        const SizedBox(height: 10),
                        VlSlider(
                          label: ctrl.tr('右耳立起 / 耷拉', 'Right Ear Perk / Droop'),
                          value: earR,
                          min: -1.0,
                          max: 1.0,
                          step: 0.02,
                          onChanged: (v) => unawaited(ctrl.setParam('ParamEarR', v)),
                        ),
                        const SizedBox(height: 10),
                        Row(
                          children: [
                            Expanded(
                              child: VlButton(
                                size: VlButtonSize.sm,
                                variant: VlButtonVariant.neutral,
                                onPressed: () => unawaited(ctrl.applyParamsPatch({
                                  'ParamEarL': -0.95,
                                  'ParamEarR': -0.95,
                                })),
                                child: Text(ctrl.tr('双耳耷拉', 'Droop Both')),
                              ),
                            ),
                            const SizedBox(width: 6),
                            Expanded(
                              child: VlButton(
                                size: VlButtonSize.sm,
                                variant: VlButtonVariant.neutral,
                                onPressed: () => unawaited(ctrl.applyParamsPatch({
                                  'ParamEarL': 0.0,
                                  'ParamEarR': 0.0,
                                })),
                                child: Text(ctrl.tr('双耳归位', 'Neutral Ears')),
                              ),
                            ),
                          ],
                        ),
                      ],
                    ),
                  ),
                ],

                // 5. Independent Tail Card (shown ONLY for models declaring ParamTail*)
                if (ctrl.hasTailControls) ...[
                  const SizedBox(height: 14),
                  VlSectionHeader(
                    title: ctrl.tr('独立尾巴控制', 'Independent Tail'),
                  ),
                  const SizedBox(height: 8),
                  VlCard(
                    padding: VlCardPadding.sm,
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.stretch,
                      children: [
                        Row(
                          children: [
                            Expanded(
                              child: VlSegmentedControl<int>(
                                size: VlSegmentSize.sm,
                                fullWidth: true,
                                value: tailSide < 0 ? -1 : 1,
                                options: [
                                  VlSegmentOption(value: -1, label: ctrl.tr('尾巴在左', 'Left Side')),
                                  VlSegmentOption(value: 1, label: ctrl.tr('尾巴在右', 'Right Side')),
                                ],
                                onChanged: (v) =>
                                    unawaited(ctrl.setParam('ParamTailSide', v.toDouble())),
                              ),
                            ),
                          ],
                        ),
                        if (!ctrl.isMoc3Runtime) ...[
                          const SizedBox(height: 10),
                          VlButton(
                            size: VlButtonSize.sm,
                            variant: VlButtonVariant.primary,
                            icon: 'play',
                            block: true,
                            onPressed: () => unawaited(ctrl.triggerTailWag(strength: 1.0)),
                            child: Text(ctrl.tr('触发尾巴开心摇摆', 'Trigger Tail Wag Burst')),
                          ),
                        ],
                        const SizedBox(height: 12),
                        VlSlider(
                          label: ctrl.tr('尾巴左右位置', 'Tail Horizontal Pos'),
                          value: tailPos,
                          min: -1.0,
                          max: 1.0,
                          step: 0.02,
                          tone: VlTone.secondary,
                          onChanged: (v) => unawaited(ctrl.setParam('ParamTailPos', v)),
                        ),
                        const SizedBox(height: 10),
                        VlSlider(
                          label: ctrl.tr('尾巴高度抬起', 'Tail Elevation'),
                          value: tailHeight,
                          min: -1.0,
                          max: 1.0,
                          step: 0.02,
                          tone: VlTone.secondary,
                          onChanged: (v) => unawaited(ctrl.setParam('ParamTailHeight', v)),
                        ),
                        const SizedBox(height: 10),
                        VlSlider(
                          label: ctrl.tr('尾巴手动摆动', 'Tail Manual Sway'),
                          value: tailSway,
                          min: -1.0,
                          max: 1.0,
                          step: 0.02,
                          tone: VlTone.secondary,
                          onChanged: (v) => unawaited(ctrl.setParam('ParamTailSway', v)),
                        ),
                      ],
                    ),
                  ),
                ],

                const SizedBox(height: 14),
                Text(
                  ctrl.tr(
                    '提示：鼠标在右侧舞台拖拽可平移镜头，滚轮缩放，双击复位。',
                    'Tip: Drag stage to pan, scroll to zoom, double-click to reset view.',
                  ),
                  style: TextStyle(color: t.textMuted, fontSize: scale.fontXs),
                ),
              ],
            ),
          ),
        ),
      ],
    );
  }

  Widget _buildExpressionButton(StudioController ctrl, ExpressionItem ex) {
    final bool isDefault = ex.id == 'default';
    final bool isActive = isDefault
        ? (ctrl.isMoc3Runtime ? ctrl.activeExpressions.isEmpty : ctrl.activeExpression == 'default')
        : (ctrl.isMoc3Runtime
            ? ctrl.activeExpressions.contains(ex.id)
            : ctrl.activeExpression == ex.id);
    final label = ctrl.isZh ? ex.nameZh : ex.name;

    return VlButton(
      variant: isActive ? VlButtonVariant.primary : VlButtonVariant.neutral,
      shape: VlButtonShape.morph,
      size: VlButtonSize.sm,
      icon: _pickExprIcon(ex.id),
      active: isActive,
      onPressed: () => unawaited(ctrl.toggleExpressionById(ex.id)),
      child: Text(
        label,
        overflow: TextOverflow.ellipsis,
      ),
    );
  }

  Widget _buildMoc3MotionsSection(
    BuildContext context,
    StudioController ctrl,
    VlThemeTokens t,
    VlScaleMetrics scale,
    List<MotionItem> motions,
    MotionStatus ms,
  ) {
    // Group motions preserving insertion order
    final grouped = <String, List<MotionItem>>{};
    for (final m in motions) {
      final g = m.group.isNotEmpty ? m.group : 'Animations';
      grouped.putIfAbsent(g, () => <MotionItem>[]).add(m);
    }

    final bool hasActive = ms.activeMotion.isNotEmpty && (ms.playing || ms.paused);
    final double progress = (ms.duration > 0.01)
        ? (ms.timeSec / ms.duration).clamp(0.0, 1.0)
        : 0.0;
    final idleCandidates = motions
        .where((m) =>
            m.group.toLowerCase().contains('idle') ||
            m.id.toLowerCase().contains('idle') ||
            m.name.toLowerCase().contains('idle') ||
            m.id == ms.idleMotion)
        .toList(growable: false);

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        VlSectionHeader(
          title: ctrl.tr('配套动作 (.motion3)', 'Model Motions'),
          meta: hasActive
              ? '${ms.activeMotionName.isNotEmpty ? ms.activeMotionName : ms.activeMotion} · ${_formatSec(ms.timeSec)}/${_formatSec(ms.duration)}'
              : '${motions.length}',
        ),
        const SizedBox(height: 8),

        // VTS-style background Idle Animation toggle & active clip selector
        VlCard(
          padding: VlCardPadding.sm,
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              Row(
                children: [
                  Expanded(
                    child: VlSwitch(
                      value: ms.idleEnabled,
                      label: ctrl.tr('背景待机动画 (Idle)', 'Background Idle Motion'),
                      onChanged: (v) => unawaited(ctrl.controlMotion({
                        'action': 'setIdle',
                        'enabled': v,
                      })),
                    ),
                  ),
                  VlBadge(
                    size: VlBadgeSize.xs,
                    tone: ms.idlePlaying
                        ? VlTone.success
                        : (ms.idleEnabled && hasActive ? VlTone.warning : VlTone.neutral),
                    child: Text(
                      ms.idlePlaying
                          ? ctrl.tr('待机中', 'Idle')
                          : (ms.idleEnabled && hasActive
                              ? ctrl.tr('让位动作', 'Paused')
                              : ctrl.tr('已关闭', 'Off')),
                    ),
                  ),
                ],
              ),
              if (ms.idleMotion.isNotEmpty) ...[
                const SizedBox(height: 4),
                Text(
                  ctrl.tr(
                    '当前待机：${ms.idleMotionName.isNotEmpty ? ms.idleMotionName : ms.idleMotion}（与面捕/鼠标跟随/自然呼吸自动叠合）',
                    'Idle clip: ${ms.idleMotionName.isNotEmpty ? ms.idleMotionName : ms.idleMotion} (layers under tracking & breath)',
                  ),
                  style: TextStyle(color: t.textMuted, fontSize: scale.fontXs),
                ),
              ],
              if (idleCandidates.length > 1) ...[
                const SizedBox(height: 8),
                Wrap(
                  spacing: 6,
                  runSpacing: 6,
                  children: [
                    for (final im in idleCandidates)
                      VlTag(
                        clickable: true,
                        active: ms.idleEnabled && ms.idleMotion == im.id,
                        size: VlTagSize.sm,
                        onTap: () => unawaited(ctrl.controlMotion({
                          'action': 'setIdle',
                          'id': im.id,
                          'enabled': true,
                        })),
                        child: Text(im.name),
                      ),
                  ],
                ),
              ],
            ],
          ),
        ),
        const SizedBox(height: 10),

        // Live playback transport card when a motion is active
        if (hasActive) ...[
          VlCard(
            padding: VlCardPadding.sm,
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                Row(
                  children: [
                    Expanded(
                      child: Text(
                        ms.activeMotionName.isNotEmpty ? ms.activeMotionName : ms.activeMotion,
                        style: TextStyle(
                          fontWeight: FontWeight.w600,
                          fontSize: scale.fontSm,
                          color: t.textPrimary,
                        ),
                        overflow: TextOverflow.ellipsis,
                      ),
                    ),
                    Text(
                      '${_formatSec(ms.timeSec)} / ${_formatSec(ms.duration)}',
                      style: TextStyle(
                        fontSize: scale.fontXs,
                        color: t.textMuted,
                        fontFamily: 'Consolas',
                      ),
                    ),
                  ],
                ),
                const SizedBox(height: 6),
                ClipRRect(
                  borderRadius: BorderRadius.circular(4),
                  child: LinearProgressIndicator(
                    value: progress,
                    minHeight: 5,
                    backgroundColor: t.dividerHairline,
                    valueColor: AlwaysStoppedAnimation<Color>(t.primary.base),
                  ),
                ),
                const SizedBox(height: 8),
                Row(
                  children: [
                    Expanded(
                      child: VlButton(
                        size: VlButtonSize.sm,
                        variant: VlButtonVariant.primarySoft,
                        icon: ms.paused ? 'play' : 'clock',
                        onPressed: () => unawaited(ctrl.controlMotion({
                          'action': ms.paused ? 'resume' : 'pause',
                        })),
                        child: Text(ms.paused ? ctrl.tr('继续', 'Resume') : ctrl.tr('暂停', 'Pause')),
                      ),
                    ),
                    const SizedBox(width: 6),
                    Expanded(
                      child: VlButton(
                        size: VlButtonSize.sm,
                        variant: VlButtonVariant.neutral,
                        icon: 'reset',
                        onPressed: () => unawaited(ctrl.controlMotion({'action': 'stop'})),
                        child: Text(ctrl.tr('停止', 'Stop')),
                      ),
                    ),
                    const SizedBox(width: 6),
                    VlTag(
                      clickable: true,
                      active: ms.loop,
                      size: VlTagSize.sm,
                      onTap: () => unawaited(ctrl.controlMotion({
                        'action': 'loop',
                        'loop': !ms.loop,
                      })),
                      child: Text(ctrl.tr('循环', 'Loop')),
                    ),
                  ],
                ),
                const SizedBox(height: 8),
                Row(
                  children: [
                    Text(
                      ctrl.tr('倍速', 'Speed'),
                      style: TextStyle(fontSize: scale.fontXs, color: t.textMuted),
                    ),
                    const SizedBox(width: 8),
                    for (final spd in const [0.5, 1.0, 1.5]) ...[
                      VlTag(
                        clickable: true,
                        active: (ms.speed - spd).abs() < 0.05,
                        size: VlTagSize.sm,
                        onTap: () => unawaited(ctrl.controlMotion({
                          'action': 'speed',
                          'speed': spd,
                        })),
                        child: Text('${spd}x'),
                      ),
                      const SizedBox(width: 6),
                    ],
                    const Spacer(),
                    VlTag(
                      clickable: true,
                      active: ms.idleEnabled && ms.idleMotion == ms.activeMotion,
                      size: VlTagSize.sm,
                      onTap: () => unawaited(ctrl.controlMotion({
                        'action': 'setIdle',
                        'id': ms.activeMotion,
                        'enabled': true,
                      })),
                      child: Text(ctrl.tr('设为待机', 'Set Idle')),
                    ),
                  ],
                ),
              ],
            ),
          ),
          const SizedBox(height: 10),
        ],

        // Grouped motion trigger grid
        for (final entry in grouped.entries) ...[
          if (grouped.length > 1) ...[
            Padding(
              padding: const EdgeInsets.only(bottom: 6, top: 4),
              child: Text(
                entry.key,
                style: TextStyle(
                  fontSize: scale.fontXs,
                  fontWeight: FontWeight.w600,
                  color: t.textMuted,
                ),
              ),
            ),
          ],
          GridView.count(
            crossAxisCount: 2,
            shrinkWrap: true,
            physics: const NeverScrollableScrollPhysics(),
            mainAxisSpacing: 8,
            crossAxisSpacing: 8,
            childAspectRatio: 2.55,
            children: [
              for (final m in entry.value)
                _buildMotionButton(ctrl, m, ms),
            ],
          ),
          const SizedBox(height: 8),
        ],
      ],
    );
  }

  Widget _buildMotionButton(StudioController ctrl, MotionItem m, MotionStatus ms) {
    final bool isActive = ms.activeMotion == m.id && (ms.playing || ms.paused);
    final durLabel = m.duration > 0 ? ' · ${_formatSec(m.duration)}' : '';
    return VlButton(
      variant: isActive ? VlButtonVariant.secondary : VlButtonVariant.neutral,
      shape: VlButtonShape.morph,
      size: VlButtonSize.sm,
      icon: isActive ? 'sparkles' : 'play',
      active: isActive,
      onPressed: () {
        if (isActive) {
          unawaited(ctrl.controlMotion({'action': 'stop'}));
        } else {
          unawaited(ctrl.controlMotion({
            'action': 'play',
            'id': m.id,
            'loop': m.loop,
          }));
        }
      },
      child: Text(
        '${m.name}$durLabel',
        overflow: TextOverflow.ellipsis,
      ),
    );
  }
}
