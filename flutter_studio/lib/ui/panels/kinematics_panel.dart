import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../state/studio_controller.dart';

class KinematicsPanel extends StatelessWidget {
  const KinematicsPanel({super.key});

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final k = ctrl.kinematics;
    final t = context.vl;
    final scale = context.vlScale;

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        VlPanelHeader(
          title: ctrl.tr('LangRig 动力学', 'LangRig Kinematics'),
          badge: 'v1',
          action: Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              VlIconButton(
                icon: 'refresh',
                size: VlIconButtonSize.sm,
                tone: VlIconButtonTone.neutral,
                tooltip: ctrl.tr('从磁盘热重载', 'Reload from disk'),
                onPressed: () => unawaited(ctrl.reloadRig()),
              ),
              const SizedBox(width: 6),
              VlButton(
                size: VlButtonSize.sm,
                variant: VlButtonVariant.primary,
                icon: 'check',
                onPressed: () => unawaited(ctrl.saveRig()),
                child: Text(ctrl.tr('保存', 'Save')),
              ),
            ],
          ),
        ),
        const VlDivider(),
        Expanded(
          child: VlScrollArea(
            padding: EdgeInsets.all(scale.panePad),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                VlCard(
                  padding: VlCardPadding.sm,
                  accentSide: VlCardAccentSide.left,
                  title: ctrl.tr('脖子与领口', 'Neck & Collar'),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      VlSlider(
                        label: ctrl.tr('脖子随动比', 'Neck Roll Follow'),
                        value: k.neckRollFollow,
                        min: 0.0,
                        max: 0.45,
                        step: 0.01,
                        onChanged: (v) => unawaited(
                            ctrl.updateKinematicKnob('kinematics.neck.rollFollow', v)),
                      ),
                      const SizedBox(height: 10),
                      VlSlider(
                        label: ctrl.tr('身体歪斜保直', 'Upright Body Roll'),
                        value: k.neckUprightOnBodyRoll,
                        min: 0.0,
                        max: 1.0,
                        step: 0.05,
                        onChanged: (v) => unawaited(ctrl.updateKinematicKnob(
                            'kinematics.neck.uprightOnBodyRoll', v)),
                      ),
                      const SizedBox(height: 10),
                      VlSlider(
                        label: ctrl.tr('脖子水平随动', 'Neck Follow X'),
                        value: k.neckFollowX,
                        min: 0.0,
                        max: 0.15,
                        step: 0.005,
                        onChanged: (v) => unawaited(
                            ctrl.updateKinematicKnob('kinematics.neck.followX', v)),
                      ),
                      const SizedBox(height: 10),
                      VlSwitch(
                        value: k.neckCollarPinned,
                        label: ctrl.tr('领口钉死防错位', 'Pin Collar Join'),
                        onChanged: (v) => unawaited(
                            ctrl.updateKinematicKnob('kinematics.neck.collarPinned', v)),
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 12),

                VlCard(
                  padding: VlCardPadding.sm,
                  accentSide: VlCardAccentSide.left,
                  accentTone: VlTone.secondary,
                  title: ctrl.tr('头发重力下垂', 'Hair Gravity Drape'),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      VlSlider(
                        label: ctrl.tr('背后长发下垂', 'Back Hair Gravity'),
                        value: k.hairBackGravityRelax,
                        min: 0.0,
                        max: 1.0,
                        step: 0.02,
                        tone: VlTone.secondary,
                        onChanged: (v) => unawaited(ctrl.updateKinematicKnob(
                            'kinematics.hair.backGravityRelax', v)),
                      ),
                      const SizedBox(height: 10),
                      VlSlider(
                        label: ctrl.tr('胸前长发下垂', 'Side Hair Gravity'),
                        value: k.hairSideGravityRelax,
                        min: 0.0,
                        max: 1.0,
                        step: 0.02,
                        tone: VlTone.secondary,
                        onChanged: (v) => unawaited(ctrl.updateKinematicKnob(
                            'kinematics.hair.sideGravityRelax', v)),
                      ),
                      const SizedBox(height: 10),
                      VlSwitch(
                        value: k.hairChestDarkConstantWidth,
                        tone: VlTone.secondary,
                        label: ctrl.tr('胸前双簇恒定宽度', 'Constant Chest Width'),
                        onChanged: (v) => unawaited(ctrl.updateKinematicKnob(
                            'kinematics.hair.chestDarkConstantWidth', v)),
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 12),

                VlCard(
                  padding: VlCardPadding.sm,
                  title: ctrl.tr('头部、嘴唇与刘海透显', 'Head, Mouth & Eyes'),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      VlSlider(
                        label: ctrl.tr('歪头角度系数', 'Head Roll Scale'),
                        value: k.headRollScale,
                        min: 0.3,
                        max: 1.0,
                        step: 0.02,
                        onChanged: (v) => unawaited(
                            ctrl.updateKinematicKnob('kinematics.head.rollScale', v)),
                      ),
                      const SizedBox(height: 10),
                      VlSlider(
                        label: ctrl.tr('吐舌最小张嘴下限', 'Tongue Min Mouth Open'),
                        value: k.mouthTongueOutMinOpen,
                        min: 0.1,
                        max: 0.6,
                        step: 0.02,
                        onChanged: (v) => unawaited(ctrl.updateKinematicKnob(
                            'kinematics.mouth.tongueOutMinOpen', v)),
                      ),
                      const SizedBox(height: 10),
                      VlSlider(
                        label: ctrl.tr('刘海透眉透明度', 'Over-Bangs Brow Alpha'),
                        value: k.eyesOverBangsBrowAlpha,
                        min: 0.0,
                        max: 1.0,
                        step: 0.02,
                        onChanged: (v) => unawaited(ctrl.updateKinematicKnob(
                            'kinematics.eyes.overBangsBrowAlpha', v)),
                      ),
                      const SizedBox(height: 10),
                      VlSlider(
                        label: ctrl.tr('刘海透睫透明度', 'Over-Bangs Lash Alpha'),
                        value: k.eyesOverBangsLashAlpha,
                        min: 0.0,
                        max: 1.0,
                        step: 0.02,
                        onChanged: (v) => unawaited(ctrl.updateKinematicKnob(
                            'kinematics.eyes.overBangsLashAlpha', v)),
                      ),
                      const SizedBox(height: 10),
                      VlSwitch(
                        value: k.headNoseProfileShadow,
                        label: ctrl.tr('转头侧面鼻影', 'Nose Profile Shadow'),
                        onChanged: (v) => unawaited(ctrl.updateKinematicKnob(
                            'kinematics.head.noseProfileShadow', v)),
                      ),
                      const SizedBox(height: 8),
                      VlSwitch(
                        value: k.headFaceTurnPlaneShade,
                        label: ctrl.tr('脸颊立体明暗过渡', 'Face Turn Plane Shade'),
                        onChanged: (v) => unawaited(ctrl.updateKinematicKnob(
                            'kinematics.head.faceTurnPlaneShade', v)),
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 12),
                Text(
                  ctrl.tr(
                    '所有滑块实时热更新至 C++20 Direct3D 11 引擎，点击右上角「保存」即写回 .l2rig.json，也可直接用外部编辑器或 CLI/MCP 修改文件自动触发热重载。',
                    'Every knob hot-patches the live C++20 D3D11 engine immediately. Click Save to persist to .l2rig.json, or edit externally for 250ms hot-reload.',
                  ),
                  style: TextStyle(
                    color: t.textMuted,
                    fontSize: scale.fontXs,
                    height: 1.5,
                  ),
                ),
              ],
            ),
          ),
        ),
      ],
    );
  }
}
