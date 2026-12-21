import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../models/studio_models.dart';
import '../../state/studio_controller.dart';

class SettingsPanel extends StatelessWidget {
  const SettingsPanel({super.key});

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final theme = ctrl.theme;
    final t = context.vl;
    final scale = context.vlScale;

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        VlPanelHeader(
          title: ctrl.tr('外观与偏好设置', 'Appearance & Settings'),
          badge: 'Valance UI',
        ),
        const VlDivider(),
        Expanded(
          child: VlScrollArea(
            padding: EdgeInsets.all(scale.panePad),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                VlSectionHeader(title: ctrl.tr('界面语言', 'Language')),
                const SizedBox(height: 8),
                VlSegmentedControl<VlLocalePreference>(
                  size: VlSegmentSize.sm,
                  fullWidth: true,
                  value: ctrl.locale.preference,
                  options: [
                    VlSegmentOption(
                      value: VlLocalePreference.system,
                      label: ctrl.tr('系统', 'Auto'),
                    ),
                    const VlSegmentOption(
                      value: VlLocalePreference.zhCN,
                      label: '简体中文',
                    ),
                    const VlSegmentOption(
                      value: VlLocalePreference.en,
                      label: 'English',
                    ),
                  ],
                  onChanged: (_) {},
                  onSelectWithOrigin: (next, origin) {
                    theme.runRipple(origin, () => ctrl.locale.setLocale(next));
                  },
                ),
                const SizedBox(height: 16),

                VlSectionHeader(title: ctrl.tr('外观模式', 'Theme Mode')),
                const SizedBox(height: 8),
                VlSegmentedControl<VlThemePreference>(
                  size: VlSegmentSize.sm,
                  fullWidth: true,
                  value: theme.themePreference,
                  options: [
                    VlSegmentOption(
                      value: VlThemePreference.system,
                      label: ctrl.tr('系统', 'System'),
                    ),
                    VlSegmentOption(
                      value: VlThemePreference.light,
                      label: ctrl.tr('亮色', 'Light'),
                    ),
                    VlSegmentOption(
                      value: VlThemePreference.dark,
                      label: ctrl.tr('暗色', 'Dark'),
                    ),
                  ],
                  onChanged: (_) {},
                  onSelectWithOrigin: (pref, origin) {
                    theme.setThemePreference(pref, origin: origin);
                  },
                ),
                const SizedBox(height: 16),

                VlSectionHeader(title: ctrl.tr('主题色对调', 'Accent Polarity')),
                const SizedBox(height: 8),
                VlSegmentedControl<VlAccentScheme>(
                  size: VlSegmentSize.sm,
                  fullWidth: true,
                  value: theme.accentScheme,
                  options: [
                    VlSegmentOption(
                      value: VlAccentScheme.standard,
                      label: ctrl.tr('默认', 'Standard'),
                    ),
                    VlSegmentOption(
                      value: VlAccentScheme.swapped,
                      label: ctrl.tr('对调', 'Swapped'),
                    ),
                  ],
                  onChanged: (_) {},
                  onSelectWithOrigin: (scheme, origin) {
                    theme.setAccentScheme(scheme, origin: origin);
                  },
                ),
                const SizedBox(height: 16),

                VlSectionHeader(title: ctrl.tr('配色方案与莫内取色', 'Palettes & Monet')),
                const SizedBox(height: 8),
                VlPalettePicker(
                  themeController: theme,
                  locale: ctrl.locale.locale,
                  compact: true,
                ),
                const SizedBox(height: 16),

                VlSectionHeader(
                  title: ctrl.tr('渲染帧率上限 (Target FPS)', 'Render Frame Rate (FPS)'),
                ),
                const SizedBox(height: 8),
                Wrap(
                  spacing: 6,
                  runSpacing: 6,
                  children: [
                    for (final fps in kTargetFpsPresets)
                      VlTag(
                        clickable: true,
                        active: ctrl.view.targetFps == fps,
                        tone: fps >= 120 || fps == 0
                            ? VlTone.secondary
                            : VlTone.primary,
                        size: VlTagSize.sm,
                        onTap: () => unawaited(ctrl.setTargetFps(fps)),
                        child: Text(
                          fps == 0 ? ctrl.tr('不限', 'Unlimited') : '$fps FPS',
                        ),
                      ),
                  ],
                ),
                const SizedBox(height: 16),

                VlSectionHeader(
                  title: ctrl.tr('贴图分辨率上限 (省显存)', 'Max Texture Resolution (VRAM)'),
                ),
                const SizedBox(height: 8),
                Wrap(
                  spacing: 6,
                  runSpacing: 6,
                  children: [
                    for (final sz in kMaxTextureSizePresets)
                      VlTag(
                        clickable: true,
                        active: ctrl.view.maxTextureSize == sz,
                        tone: sz == 0 ? VlTone.primary : VlTone.secondary,
                        size: VlTagSize.sm,
                        onTap: () => unawaited(ctrl.setMaxTextureSize(sz)),
                        child: Text(
                          sz == 0
                              ? ctrl.tr('原图', 'Native')
                              : '${sz}px',
                        ),
                      ),
                  ],
                ),
                const SizedBox(height: 12),
                VlSectionHeader(
                  title: ctrl.tr('资源分配档位 (游戏直播防抢占)', 'Resource Allocation Profile'),
                ),
                const SizedBox(height: 8),
                Wrap(
                  spacing: 6,
                  runSpacing: 6,
                  children: [
                    for (final item in [
                      ('low', ctrl.tr('低 · 游戏优先', 'Low / Game-Safe'), VlTone.success),
                      ('balanced', ctrl.tr('均衡推荐', 'Balanced'), VlTone.primary),
                      ('high', ctrl.tr('高 · 零跳过', 'High / Zero-Skip'), VlTone.secondary),
                    ])
                      VlTag(
                        clickable: true,
                        active: ctrl.view.resourceProfile == item.$1,
                        tone: item.$3,
                        size: VlTagSize.sm,
                        onTap: () => unawaited(ctrl.applyResourceProfile(item.$1)),
                        child: Text(item.$2),
                      ),
                    VlTag(
                      clickable: true,
                      active: false,
                      tone: VlTone.neutral,
                      size: VlTagSize.sm,
                      onTap: () {
                        ctrl.setPerfSubTab('tuning');
                        ctrl.selectLeftSection('perf');
                      },
                      child: Text(ctrl.tr('细项优化 →', 'Fine-Tune →')),
                    ),
                  ],
                ),
                const SizedBox(height: 12),
                VlSwitch(
                  value: ctrl.view.bakeCoMovingStacks,
                  label: ctrl.tr('共动堆叠自动烘焙 (挡位1 · 4K 混色加速 & 省显存)', 'Co-Moving Stack Baking (Tier 1 · 4K Blend & VRAM)'),
                  onChanged: (v) => unawaited(ctrl.setBakeCoMovingStacks(v)),
                ),
                const SizedBox(height: 8),
                VlSwitch(
                  value: ctrl.view.staticCacheTier > 0,
                  label: ctrl.tr('静态/缓动图层组跨帧缓存 (挡位2 · 跳过静止运算)', 'Quasi-Static Band & Deform Cache (Tier 2)'),
                  onChanged: (v) => unawaited(ctrl.setStaticCacheEnabled(v)),
                ),
                if (ctrl.engineStatus.bakedStackCount > 0 ||
                    ctrl.engineStatus.staticCacheHitBands > 0 ||
                    ctrl.engineStatus.staticCacheSkippedDeforms > 0 ||
                    ctrl.engineStatus.dualOutputShared) ...[
                  const SizedBox(height: 6),
                  Text(
                    [
                      if (ctrl.engineStatus.bakedStackCount > 0)
                        ctrl.tr(
                          '已烘焙 ${ctrl.engineStatus.bakedStackCount} 组 (${ctrl.engineStatus.bakedPartCount} 层) · 省 ${ctrl.engineStatus.savedVramBakeMB.toStringAsFixed(1)} MB',
                          'Baked ${ctrl.engineStatus.bakedStackCount} stacks (${ctrl.engineStatus.bakedPartCount} layers) · -${ctrl.engineStatus.savedVramBakeMB.toStringAsFixed(1)} MB',
                        ),
                      if (ctrl.engineStatus.staticCacheHitBands > 0 ||
                          ctrl.engineStatus.staticCacheSkippedDeforms > 0)
                        ctrl.tr(
                          '缓动缓存命中 ${ctrl.engineStatus.staticCacheHitBands} 组 (省 ${ctrl.engineStatus.staticCacheSkippedDraws} 绘制 / ${ctrl.engineStatus.staticCacheSkippedDeforms} 变形 · ${ctrl.engineStatus.staticCacheVramMB.toStringAsFixed(1)} MB)',
                          'Static cache ${ctrl.engineStatus.staticCacheHitBands} bands (-${ctrl.engineStatus.staticCacheSkippedDraws} draws / -${ctrl.engineStatus.staticCacheSkippedDeforms} deforms · ${ctrl.engineStatus.staticCacheVramMB.toStringAsFixed(1)} MB)',
                        ),
                      if (ctrl.engineStatus.dualOutputShared)
                        ctrl.tr('4K 双输出共享渲染已启用', '4K Dual-Output Shared Blit Active'),
                    ].join(' · '),
                    style: TextStyle(
                      color: t.textMuted,
                      fontSize: scale.fontXs,
                      height: 1.4,
                    ),
                  ),
                ],
                const SizedBox(height: 16),
                const VlDivider(),
                const SizedBox(height: 12),

                VlCard(
                  padding: VlCardPadding.sm,
                  title: ctrl.tr('PSD 源图层与应用缓存', 'Source PSD & App Cache'),
                  extra: ctrl.engineStatus.sourcePsd.isNotEmpty
                      ? VlBadge(
                          size: VlBadgeSize.xs,
                          tone: ctrl.engineStatus.partsCacheHit
                              ? VlTone.success
                              : VlTone.primary,
                          child: Text(
                            ctrl.engineStatus.partsCacheHit
                                ? ctrl.tr('缓存命中', 'CACHED')
                                : ctrl.tr('PSD 已解包', 'UNPACKED'),
                          ),
                        )
                      : null,
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Text(
                        ctrl.engineStatus.sourcePsd.isNotEmpty
                            ? ctrl.tr(
                                '源 PSD：${ctrl.engineStatus.sourcePsd}',
                                'Source PSD: ${ctrl.engineStatus.sourcePsd}',
                              )
                            : ctrl.tr('当前模型使用独立 PNG 部件', 'Using standalone PNG parts'),
                        style: TextStyle(
                          color: t.textSecondary,
                          fontSize: scale.fontXs,
                          fontFamily: 'Consolas',
                          height: 1.4,
                        ),
                      ),
                      if (ctrl.engineStatus.partsCacheDir.isNotEmpty) ...[
                        const SizedBox(height: 4),
                        Text(
                          ctrl.tr(
                            '应用缓存：${ctrl.engineStatus.partsCacheDir}',
                            'App Cache: ${ctrl.engineStatus.partsCacheDir}',
                          ),
                          style: TextStyle(
                            color: t.textMuted,
                            fontSize: scale.fontXs,
                            fontFamily: 'Consolas',
                            height: 1.4,
                          ),
                        ),
                      ],
                      if (ctrl.engineStatus.vramEstimateMB > 0) ...[
                        const SizedBox(height: 4),
                        Text(
                          ctrl.engineStatus.croppedPartCount > 0
                              ? ctrl.tr(
                                  '估算贴图显存：${ctrl.engineStatus.vramEstimateMB.toStringAsFixed(1)} MB · 已自动裁切 ${ctrl.engineStatus.croppedPartCount} 层（省 ${ctrl.engineStatus.savedVramCropMB.toStringAsFixed(1)} MB）',
                                  'Est. Texture VRAM: ${ctrl.engineStatus.vramEstimateMB.toStringAsFixed(1)} MB · Auto-cropped ${ctrl.engineStatus.croppedPartCount} layers (-${ctrl.engineStatus.savedVramCropMB.toStringAsFixed(1)} MB)',
                                )
                              : ctrl.tr(
                                  '估算贴图显存：${ctrl.engineStatus.vramEstimateMB.toStringAsFixed(1)} MB',
                                  'Est. Texture VRAM: ${ctrl.engineStatus.vramEstimateMB.toStringAsFixed(1)} MB',
                                ),
                          style: TextStyle(
                            color: t.textSecondary,
                            fontSize: scale.fontXs,
                            height: 1.4,
                          ),
                        ),
                      ],
                      const SizedBox(height: 10),
                      VlButton(
                        size: VlButtonSize.sm,
                        variant: VlButtonVariant.neutral,
                        icon: 'refresh',
                        onPressed: () => unawaited(ctrl.rebuildPartsCache()),
                        child: Text(
                          ctrl.tr('重新从 PSD 解包部件缓存', 'Rebuild Parts Cache from PSD'),
                        ),
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 12),

                VlCard(
                  padding: VlCardPadding.sm,
                  surface: VlCardSurface.activity,
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(
                        'QiTide LangRig Native Studio',
                        style: TextStyle(
                          color: t.textPrimary,
                          fontSize: scale.fontSm,
                          fontWeight: FontWeight.w800,
                        ),
                      ),
                      const SizedBox(height: 4),
                      Text(
                        'Flutter + Valance UI 0.5 · C++20 Direct3D 11 · Zero Cubism SDK · Zero WebView2',
                        style: TextStyle(
                          color: t.textMuted,
                          fontSize: scale.fontXs,
                          height: 1.45,
                        ),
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
