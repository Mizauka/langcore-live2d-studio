import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../state/studio_controller.dart';

class ExpressionsPanel extends StatelessWidget {
  const ExpressionsPanel({super.key});

  static const Map<String, ({String zh, String en, String icon})> _exprLabels = {
    'default': (zh: '默认自然', en: 'Default', icon: 'user'),
    'happy': (zh: '开心微笑', en: 'Happy', icon: 'heart'),
    'focused': (zh: '专注凝视', en: 'Focused', icon: 'eye'),
    'amused': (zh: '忍俊不禁', en: 'Amused', icon: 'sparkles'),
    'sleepy': (zh: '困倦半睁', en: 'Sleepy', icon: 'moon'),
    'shy': (zh: '害羞脸红', en: 'Shy', icon: 'star'),
    'surprised': (zh: '惊讶星星眼', en: 'Surprised', icon: 'alert-circle'),
    'smug': (zh: '得意坏笑', en: 'Smug', icon: 'compass'),
  };

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final t = context.vl;
    final scale = context.vlScale;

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
          title: ctrl.tr('表情与耳尾控制', 'Expressions & Ears/Tail'),
          badge: '${ctrl.engineStatus.expressions.length}',
          action: VlButton(
            size: VlButtonSize.sm,
            variant: VlButtonVariant.neutral,
            icon: 'reset',
            onPressed: () => unawaited(ctrl.resetAllParams()),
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
                VlSectionHeader(
                  title: ctrl.tr('快捷表情', 'Expressions'),
                  meta: ctrl.activeExpression,
                ),
                const SizedBox(height: 8),
                GridView.count(
                  crossAxisCount: 2,
                  shrinkWrap: true,
                  physics: const NeverScrollableScrollPhysics(),
                  mainAxisSpacing: 8,
                  crossAxisSpacing: 8,
                  childAspectRatio: 2.85,
                  children: [
                    for (final id in ctrl.engineStatus.expressions)
                      VlButton(
                        variant: ctrl.activeExpression == id
                            ? VlButtonVariant.primary
                            : VlButtonVariant.neutral,
                        shape: VlButtonShape.morph,
                        size: VlButtonSize.sm,
                        icon: _exprLabels[id]?.icon ?? 'sparkles',
                        active: ctrl.activeExpression == id,
                        onPressed: () => unawaited(ctrl.setExpressionById(id)),
                        child: Text(
                          ctrl.isZh
                              ? (_exprLabels[id]?.zh ?? id)
                              : (_exprLabels[id]?.en ?? id),
                          overflow: TextOverflow.ellipsis,
                        ),
                      ),
                  ],
                ),
                const SizedBox(height: 16),
                const VlDivider(),
                const SizedBox(height: 12),

                // Independent Ears Card
                VlSectionHeader(
                  title: ctrl.tr('独立兽耳控制', 'Independent Ears'),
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

                const SizedBox(height: 14),
                // Independent Tail Card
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
                      const SizedBox(height: 10),
                      VlButton(
                        size: VlButtonSize.sm,
                        variant: VlButtonVariant.primary,
                        icon: 'play',
                        block: true,
                        onPressed: () => unawaited(ctrl.triggerTailWag(strength: 1.0)),
                        child: Text(ctrl.tr('触发尾巴开心摇摆', 'Trigger Tail Wag Burst')),
                      ),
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
}
