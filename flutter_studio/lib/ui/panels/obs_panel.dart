import 'dart:async';

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../state/studio_controller.dart';

class _ObsResPreset {
  const _ObsResPreset(this.label, this.width, this.height);
  final String label;
  final int width;
  final int height;
}

const List<_ObsResPreset> _kResPresets = [
  _ObsResPreset('1080×1080', 1080, 1080),
  _ObsResPreset('1920×1080', 1920, 1080),
  _ObsResPreset('1280×720', 1280, 720),
  _ObsResPreset('900×1200', 900, 1200),
];

class ObsPanel extends StatelessWidget {
  const ObsPanel({super.key});

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final obs = ctrl.obs;
    final t = context.vl;
    final scale = context.vlScale;

    void patchObs(Map<String, dynamic> patch) {
      unawaited(ctrl.applyObsPatch(patch));
    }

    final bool anyActive = obs.spoutActive || obs.cleanWindowOpen || obs.pureObsMode;

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        VlPanelHeader(
          title: ctrl.tr('OBS 直播推流适配', 'OBS Broadcast Output'),
          badge: anyActive ? 'LIVE' : 'READY',
        ),
        const VlDivider(),
        Expanded(
          child: VlScrollArea(
            padding: EdgeInsets.all(scale.panePad),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                // 1. Native Zero-Copy Spout2 GPU Sender (Recommended for OBS)
                VlCard(
                  padding: VlCardPadding.sm,
                  accentSide: obs.spoutActive
                      ? VlCardAccentSide.left
                      : VlCardAccentSide.none,
                  title: ctrl.tr('Spout2 零拷贝透明输出', 'Spout2 GPU Output'),
                  extra: VlBadge(
                    size: VlBadgeSize.xs,
                    tone: obs.spoutActive ? VlTone.success : VlTone.neutral,
                    dot: true,
                    child: Text(
                      obs.spoutActive
                          ? ctrl.tr('推流中', 'LIVE')
                          : ctrl.tr('未开启', 'OFF'),
                    ),
                  ),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      VlSwitch(
                        value: obs.spoutEnabled,
                        label: ctrl.tr('启用 Spout2 共享纹理', 'Enable Spout2 Sender'),
                        onChanged: (v) => unawaited(ctrl.toggleSpout(v)),
                      ),
                      const SizedBox(height: 8),
                      Row(
                        children: [
                          Expanded(
                            child: Container(
                              padding: const EdgeInsets.symmetric(
                                horizontal: 8,
                                vertical: 5,
                              ),
                              decoration: BoxDecoration(
                                color: t.bgElevated,
                                border: Border.all(color: t.dividerHairline),
                              ),
                              child: Text(
                                obs.spoutSenderName,
                                overflow: TextOverflow.ellipsis,
                                style: TextStyle(
                                  color: t.textPrimary,
                                  fontSize: scale.fontXs,
                                  fontFamily: 'Consolas',
                                  fontWeight: FontWeight.w700,
                                ),
                              ),
                            ),
                          ),
                          const SizedBox(width: 6),
                          VlIconButton(
                            icon: 'copy',
                            size: VlIconButtonSize.sm,
                            tooltip: ctrl.tr('复制发送端名称', 'Copy sender name'),
                            onPressed: () {
                              unawaited(
                                Clipboard.setData(
                                  ClipboardData(text: obs.spoutSenderName),
                                ),
                              );
                              ctrl.toast.show(
                                ctrl.tr('已复制 Spout2 名称', 'Copied Spout2 name'),
                                tone: VlToastTone.success,
                              );
                            },
                          ),
                        ],
                      ),
                      const SizedBox(height: 8),
                      Text(
                        ctrl.tr(
                          '推荐：在 OBS 添加「Spout2 Capture」，源选 ${obs.spoutSenderName}，Composite Mode 选 Default，即可零拷贝 60~144 FPS 透明采集。',
                          'Recommended: Add "Spout2 Capture" in OBS, pick "${obs.spoutSenderName}", Composite Mode = Default for zero-copy alpha at 60–144 FPS.',
                        ),
                        style: TextStyle(
                          color: t.textMuted,
                          fontSize: scale.fontXs,
                          height: 1.45,
                        ),
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 12),

                // 2. Dedicated Frameless OBS Clean-Feed Window
                VlCard(
                  padding: VlCardPadding.sm,
                  accentSide: obs.cleanWindowOpen
                      ? VlCardAccentSide.left
                      : VlCardAccentSide.none,
                  title: ctrl.tr('OBS 独立纯净窗口', 'OBS Clean-Feed Window'),
                  extra: VlBadge(
                    size: VlBadgeSize.xs,
                    tone: obs.cleanWindowOpen ? VlTone.primary : VlTone.neutral,
                    dot: true,
                    child: Text(
                      obs.cleanWindowOpen
                          ? '${obs.width}×${obs.height}'
                          : ctrl.tr('已关闭', 'CLOSED'),
                    ),
                  ),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      VlButton(
                        variant: obs.cleanWindowOpen
                            ? VlButtonVariant.secondary
                            : VlButtonVariant.primary,
                        icon: obs.cleanWindowOpen ? 'close' : 'external-link',
                        onPressed: () =>
                            unawaited(ctrl.toggleObsWindow(!obs.cleanWindowOpen)),
                        child: Text(
                          obs.cleanWindowOpen
                              ? ctrl.tr('关闭独立输出窗口', 'Close Clean-Feed Window')
                              : ctrl.tr('打开独立输出窗口', 'Open Clean-Feed Window'),
                        ),
                      ),
                      const SizedBox(height: 10),
                      Text(
                        ctrl.tr(
                          '无边框 D3D11 角色专属窗口（QiTide OBS Output），支持 OBS 游戏采集/窗口采集与桌面置顶。拖拽窗口可移动，按 Esc 关闭。',
                          'Frameless D3D11 character-only window ("QiTide OBS Output") for OBS Game/Window Capture or desktop overlay. Drag to move, Esc to close.',
                        ),
                        style: TextStyle(
                          color: t.textMuted,
                          fontSize: scale.fontXs,
                          height: 1.45,
                        ),
                      ),
                      const SizedBox(height: 10),
                      VlSwitch(
                        value: obs.alwaysOnTop,
                        label: ctrl.tr('窗口始终置顶', 'Always on Top'),
                        onChanged: (v) => patchObs({'alwaysOnTop': v}),
                      ),
                      const SizedBox(height: 8),
                      VlSwitch(
                        value: obs.clickThrough,
                        label: ctrl.tr('鼠标穿透 (桌宠)', 'Click-Through'),
                        onChanged: (v) => patchObs({'clickThrough': v}),
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 12),

                // 3. Shared OBS Output Canvas (Resolution, Backdrop, Framing)
                VlCard(
                  padding: VlCardPadding.sm,
                  title: ctrl.tr('OBS 输出画布设置', 'OBS Output Canvas'),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Text(
                        ctrl.tr('背景抠像模式（同时作用于 Spout2 / 独立窗 / 浏览器源）',
                            'Backdrop (applies to Spout2, Clean Window & Browser Source)'),
                        style: TextStyle(
                          color: t.textMuted,
                          fontSize: scale.fontXs,
                        ),
                      ),
                      const SizedBox(height: 6),
                      VlSegmentedControl<String>(
                        size: VlSegmentSize.sm,
                        fullWidth: true,
                        value: obs.backdrop,
                        options: [
                          VlSegmentOption(
                            value: 'transparent',
                            label: ctrl.tr('透明', 'Alpha'),
                          ),
                          VlSegmentOption(
                            value: 'chromaGreen',
                            label: ctrl.tr('绿幕', 'Green'),
                          ),
                          VlSegmentOption(
                            value: 'chromaBlue',
                            label: ctrl.tr('蓝幕', 'Blue'),
                          ),
                          VlSegmentOption(
                            value: 'dark',
                            label: ctrl.tr('深色', 'Dark'),
                          ),
                        ],
                        onChanged: (bg) => patchObs({'backdrop': bg}),
                      ),
                      const SizedBox(height: 12),
                      Text(
                        ctrl.tr('输出分辨率', 'Output Resolution'),
                        style: TextStyle(
                          color: t.textMuted,
                          fontSize: scale.fontXs,
                        ),
                      ),
                      const SizedBox(height: 6),
                      Wrap(
                        spacing: 6,
                        runSpacing: 6,
                        children: [
                          for (final preset in _kResPresets)
                            VlTag(
                              clickable: true,
                              active: obs.width == preset.width &&
                                  obs.height == preset.height,
                              tone: VlTone.primary,
                              size: VlTagSize.sm,
                              onTap: () => patchObs({
                                'width': preset.width,
                                'height': preset.height,
                              }),
                              child: Text(preset.label),
                            ),
                        ],
                      ),
                      const SizedBox(height: 12),
                      VlSwitch(
                        value: obs.followStudioView,
                        label: ctrl.tr('跟随主舞台镜头', 'Follow Stage Camera'),
                        onChanged: (v) => patchObs({'followStudioView': v}),
                      ),
                      if (!obs.followStudioView) ...[
                        const SizedBox(height: 10),
                        VlSlider(
                          label: ctrl.tr('OBS 缩放', 'OBS Zoom'),
                          value: obs.zoom,
                          min: 0.45,
                          max: 3.0,
                          step: 0.05,
                          unit: 'x',
                          onChanged: (v) => patchObs({'zoom': v}),
                        ),
                        const SizedBox(height: 8),
                        VlSlider(
                          label: ctrl.tr('OBS 水平', 'OBS Pan X'),
                          value: obs.panX,
                          min: -1.5,
                          max: 1.5,
                          step: 0.02,
                          onChanged: (v) => patchObs({'panX': v}),
                        ),
                        const SizedBox(height: 8),
                        VlSlider(
                          label: ctrl.tr('OBS 垂直', 'OBS Pan Y'),
                          value: obs.panY,
                          min: -1.5,
                          max: 1.5,
                          step: 0.02,
                          onChanged: (v) => patchObs({'panY': v}),
                        ),
                      ],
                    ],
                  ),
                ),
                const SizedBox(height: 12),

                // 4. Pure OBS Stage Mode (F11) & Zero-Plugin Browser Source
                VlCard(
                  padding: VlCardPadding.sm,
                  title: ctrl.tr('纯净舞台与免插件浏览器源', 'Pure Mode & Browser Source'),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      VlButton(
                        variant: VlButtonVariant.neutral,
                        icon: 'maximize',
                        onPressed: () => ctrl.togglePureObsMode(true),
                        child: Text(
                          ctrl.tr('进入主窗口纯净模式 (F11)', 'Enter Pure OBS Mode (F11)'),
                        ),
                      ),
                      const SizedBox(height: 10),
                      Text(
                        ctrl.tr(
                          'OBS 浏览器源 URL（无需安装 Spout2 插件，直接粘贴即可透明采集）',
                          'OBS Browser Source URL (no Spout2 plugin required, transparent out-of-the-box)',
                        ),
                        style: TextStyle(
                          color: t.textMuted,
                          fontSize: scale.fontXs,
                          height: 1.4,
                        ),
                      ),
                      const SizedBox(height: 6),
                      Row(
                        children: [
                          Expanded(
                            child: Container(
                              padding: const EdgeInsets.symmetric(
                                horizontal: 8,
                                vertical: 5,
                              ),
                              decoration: BoxDecoration(
                                color: t.bgElevated,
                                border: Border.all(color: t.dividerHairline),
                              ),
                              child: Text(
                                ctrl.obsBrowserSourceUrl,
                                overflow: TextOverflow.ellipsis,
                                style: TextStyle(
                                  color: t.textPrimary,
                                  fontSize: scale.fontXs,
                                  fontFamily: 'Consolas',
                                ),
                              ),
                            ),
                          ),
                          const SizedBox(width: 6),
                          VlIconButton(
                            icon: 'copy',
                            size: VlIconButtonSize.sm,
                            tooltip: ctrl.tr('复制 OBS 浏览器源地址', 'Copy OBS Browser URL'),
                            onPressed: () {
                              unawaited(
                                Clipboard.setData(
                                  ClipboardData(text: ctrl.obsBrowserSourceUrl),
                                ),
                              );
                              ctrl.toast.show(
                                ctrl.tr('已复制 OBS 浏览器源 URL', 'Copied OBS Browser URL'),
                                tone: VlToastTone.success,
                              );
                            },
                          ),
                        ],
                      ),
                    ],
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
