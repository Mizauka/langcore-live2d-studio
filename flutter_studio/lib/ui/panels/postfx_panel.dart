import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../state/studio_controller.dart';

class _FxPresetSpec {
  const _FxPresetSpec(this.id, this.labelZh, this.labelEn, this.descZh, this.descEn);
  final String id;
  final String labelZh;
  final String labelEn;
  final String descZh;
  final String descEn;
}

const List<_FxPresetSpec> _kBuiltinPresets = [
  _FxPresetSpec('none', '关闭 (直通)', 'Off (Bypass)', '零显存零额外 Pass', 'Zero VRAM & zero GPU pass'),
  _FxPresetSpec('anime_bloom', '二次元柔光', 'Anime Bloom', '柔光辉光 + 角色青蓝气场', 'Soft bloom + cyan aura'),
  _FxPresetSpec('cyber_neon', '赛博霓虹', 'Cyber Neon', '高光辉光 + 色差 + 扫描线', 'Neon bloom + RGB split'),
  _FxPresetSpec('crt_retro', '复古 CRT', 'CRT Retro', '扫描线 + 胶片噪点 + 暗角', 'Scanlines + grain + vignette'),
  _FxPresetSpec('manga_ink', '漫画网点', 'Manga Ink', '45° 半调网点 + 角色描边', 'Halftone dots + ink outline'),
  _FxPresetSpec('dreamy_pastel', '梦幻粉彩', 'Dreamy Pastel', '柔焦暖调 + 粉光描边', 'Warm pastel glow + pink rim'),
];

class _OutlineSwatch {
  const _OutlineSwatch(this.hex, this.color, this.labelZh, this.labelEn);
  final String hex;
  final Color color;
  final String labelZh;
  final String labelEn;
}

const List<_OutlineSwatch> _kOutlineSwatches = [
  _OutlineSwatch('#24DCE6', Color(0xFF24DCE6), '青蓝', 'Cyan'),
  _OutlineSwatch('#FF85B3', Color(0xFFFF85B3), '粉红', 'Pink'),
  _OutlineSwatch('#FFD166', Color(0xFFFFD166), '鎏金', 'Gold'),
  _OutlineSwatch('#171A21', Color(0xFF171A21), '墨黑', 'Ink'),
  _OutlineSwatch('#FFFFFF', Color(0xFFFFFFFF), '纯白', 'White'),
];

class PostFxPanel extends StatelessWidget {
  const PostFxPanel({super.key});

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final fx = ctrl.postFx;
    final t = context.vl;
    final scale = context.vlScale;

    void patch(Map<String, dynamic> body) {
      unawaited(ctrl.applyPostFxPatch(body));
    }

    final bool hasCustom = fx.customShaderPath.isNotEmpty;
    final String headerBadge = !fx.active
        ? 'OFF'
        : (fx.isCustomShaderActive ? 'HLSL' : fx.preset.toUpperCase());

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        VlPanelHeader(
          title: ctrl.tr('后处理与着色器', 'Post-FX & Shaders'),
          badge: headerBadge,
          action: VlButton(
            size: VlButtonSize.sm,
            variant: VlButtonVariant.neutral,
            icon: 'reset',
            onPressed: () => unawaited(ctrl.setPostFxPreset('none')),
            child: Text(ctrl.tr('关闭', 'Off')),
          ),
        ),
        const VlDivider(),
        Expanded(
          child: VlScrollArea(
            padding: EdgeInsets.all(scale.panePad),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                // 1. Master Toggle & OBS Passthrough
                VlCard(
                  padding: VlCardPadding.sm,
                  accentSide: fx.active ? VlCardAccentSide.left : VlCardAccentSide.none,
                  title: ctrl.tr('轻量 D3D11 后处理管线', 'Lightweight D3D11 Post-FX'),
                  extra: VlBadge(
                    size: VlBadgeSize.xs,
                    tone: fx.active ? VlTone.success : VlTone.neutral,
                    dot: true,
                    child: Text(
                      fx.active
                          ? (fx.isCustomShaderActive
                              ? ctrl.tr('自定义着色器', 'CUSTOM HLSL')
                              : ctrl.tr('运行中', 'ACTIVE'))
                          : ctrl.tr('零开销直通', 'BYPASS'),
                    ),
                  ),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      VlSwitch(
                        value: fx.enabled,
                        label: ctrl.tr('启用后处理 / 着色器管线', 'Enable Post-FX Pipeline'),
                        onChanged: (v) {
                          if (v && !fx.isCustomShaderActive && fx.preset == 'none') {
                            unawaited(ctrl.setPostFxPreset('anime_bloom'));
                          } else {
                            patch({'enabled': v});
                          }
                        },
                      ),
                      const SizedBox(height: 8),
                      VlSwitch(
                        value: fx.applyToObs,
                        label: ctrl.tr('同步输出到 OBS (Spout2 / 纯净窗)', 'Apply to OBS Output'),
                        onChanged: (v) => patch({'applyToObs': v}),
                      ),
                      const SizedBox(height: 8),
                      Text(
                        ctrl.tr(
                          '关闭时完全跳过离屏 Pass 并释放中间显存；开启时全程保持透明 Alpha 通道，支持 OBS 透明推流。',
                          'Zero intermediate VRAM or extra GPU passes when OFF. Preserves premultiplied alpha for OBS transparency when ON.',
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

                // 2. Built-in Zero-Compilation Presets
                VlCard(
                  padding: VlCardPadding.sm,
                  title: ctrl.tr('内置轻量预设', 'Built-in Lightweight Presets'),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Wrap(
                        spacing: 6,
                        runSpacing: 6,
                        children: [
                          for (final p in _kBuiltinPresets)
                            VlTag(
                              clickable: true,
                              active: !hasCustom &&
                                  ((p.id == 'none' && !fx.enabled) ||
                                      (fx.enabled && fx.preset == p.id)),
                              tone: p.id == 'none' ? VlTone.neutral : VlTone.primary,
                              size: VlTagSize.sm,
                              onTap: () => unawaited(ctrl.setPostFxPreset(p.id)),
                              child: Text(ctrl.isZh ? p.labelZh : p.labelEn),
                            ),
                        ],
                      ),
                      if (!hasCustom && fx.enabled) ...[
                        const SizedBox(height: 8),
                        Text(
                          _describePreset(ctrl, fx.preset),
                          style: TextStyle(
                            color: t.textMuted,
                            fontSize: scale.fontXs,
                          ),
                        ),
                      ],
                    ],
                  ),
                ),
                const SizedBox(height: 12),

                // 3. Bundled & Custom Hot-Reloadable HLSL Shaders
                VlCard(
                  padding: VlCardPadding.sm,
                  accentSide: fx.isCustomShaderActive
                      ? VlCardAccentSide.left
                      : VlCardAccentSide.none,
                  title: ctrl.tr('HLSL 着色器示例与热重载', 'HLSL Shader Samples & Custom'),
                  extra: fx.customShaderReloadCount > 0
                      ? VlBadge(
                          size: VlBadgeSize.xs,
                          tone: VlTone.secondary,
                          child: Text('#${fx.customShaderReloadCount}'),
                        )
                      : null,
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      if (fx.samples.isEmpty)
                        Text(
                          ctrl.tr(
                            '未发现内置示例（请确保 shaders/samples/*.hlsl 位于程序目录）。',
                            'No bundled samples found under shaders/samples/*.hlsl.',
                          ),
                          style: TextStyle(
                            color: t.textMuted,
                            fontSize: scale.fontXs,
                          ),
                        )
                      else ...[
                        for (final sample in fx.samples) ...[
                          _ShaderSampleTile(
                            name: sample.name,
                            description: sample.description,
                            active: fx.enabled &&
                                fx.customShaderPath.isNotEmpty &&
                                (fx.customShaderPath.endsWith('${sample.id}.hlsl') ||
                                    fx.customShaderName == sample.name),
                            onTap: () => unawaited(ctrl.selectShaderSample(sample.id)),
                          ),
                          const SizedBox(height: 6),
                        ],
                      ],
                      const SizedBox(height: 6),
                      Row(
                        children: [
                          Expanded(
                            child: VlButton(
                              size: VlButtonSize.sm,
                              variant: VlButtonVariant.secondary,
                              icon: 'folder-open',
                              onPressed: () => unawaited(ctrl.openCustomShaderDialog()),
                              child: Text(ctrl.tr('加载 .hlsl…', 'Open .hlsl…')),
                            ),
                          ),
                          if (hasCustom) ...[
                            const SizedBox(width: 6),
                            VlButton(
                              size: VlButtonSize.sm,
                              variant: VlButtonVariant.neutral,
                              icon: 'refresh',
                              onPressed: () => unawaited(ctrl.reloadCustomShader()),
                              child: Text(ctrl.tr('重编译', 'Reload')),
                            ),
                          ],
                        ],
                      ),
                      if (hasCustom) ...[
                        const SizedBox(height: 8),
                        Container(
                          padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 6),
                          decoration: BoxDecoration(
                            color: t.bgElevated,
                            border: Border.all(color: t.dividerHairline),
                          ),
                          child: Text(
                            fx.customShaderPath,
                            maxLines: 2,
                            overflow: TextOverflow.ellipsis,
                            style: TextStyle(
                              color: t.textMuted,
                              fontSize: 10,
                              fontFamily: 'Consolas',
                            ),
                          ),
                        ),
                      ],
                      if (fx.customShaderError.isNotEmpty) ...[
                        const SizedBox(height: 8),
                        Container(
                          padding: const EdgeInsets.all(8),
                          decoration: BoxDecoration(
                            color: const Color(0x22FF4D6D),
                            border: Border.all(color: const Color(0xAAFF4D6D)),
                          ),
                          child: Text(
                            fx.customShaderError,
                            style: const TextStyle(
                              color: Color(0xFFFF6B81),
                              fontSize: 11,
                              fontFamily: 'Consolas',
                              height: 1.35,
                            ),
                          ),
                        ),
                      ],
                      const SizedBox(height: 6),
                      Text(
                        ctrl.tr(
                          '修改磁盘上的 .hlsl 文件后会自动热编译生效（无需重启）。',
                          'Editing the active .hlsl file on disk automatically hot-reloads in real time.',
                        ),
                        style: TextStyle(
                          color: t.textMuted,
                          fontSize: scale.fontXs,
                        ),
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 12),

                // 4. Live Parameter Controls
                VlCard(
                  padding: VlCardPadding.sm,
                  title: hasCustom
                      ? ctrl.tr('自定义着色器参数', 'Custom Shader Uniforms')
                      : ctrl.tr('实时后处理微调', 'Live Post-FX Tuning'),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      VlSlider(
                        label: ctrl.tr('总混合强度', 'Master Intensity'),
                        value: fx.intensity,
                        min: 0.0,
                        max: 1.0,
                        step: 0.02,
                        tone: VlTone.primary,
                        onChanged: (v) => patch({'enabled': true, 'intensity': v}),
                      ),
                      const SizedBox(height: 10),
                      if (hasCustom) ...[
                        for (int i = 0; i < 4; ++i) ...[
                          VlSlider(
                            label: fx.customParamLabels[i],
                            value: fx.customParams[i],
                            min: 0.0,
                            max: 1.0,
                            step: 0.02,
                            tone: VlTone.secondary,
                            onChanged: (v) {
                              final next = List<double>.from(fx.customParams);
                              next[i] = v;
                              patch({'enabled': true, 'customParams': next});
                            },
                          ),
                          const SizedBox(height: 10),
                        ],
                        const VlDivider(),
                        const SizedBox(height: 10),
                        VlSlider(
                          label: ctrl.tr('叠加 1/4 辉光 (u_bloom)', 'Optional 1/4 Bloom'),
                          value: fx.bloomIntensity,
                          min: 0.0,
                          max: 2.0,
                          step: 0.05,
                          tone: VlTone.primary,
                          onChanged: (v) => patch({'enabled': true, 'bloomIntensity': v}),
                        ),
                      ] else ...[
                        VlSlider(
                          label: ctrl.tr('辉光强度 (Bloom)', 'Bloom Intensity'),
                          value: fx.bloomIntensity,
                          min: 0.0,
                          max: 2.0,
                          step: 0.05,
                          tone: VlTone.primary,
                          onChanged: (v) => patch({'enabled': true, 'bloomIntensity': v}),
                        ),
                        if (fx.bloomIntensity > 0.005) ...[
                          const SizedBox(height: 8),
                          VlSlider(
                            label: ctrl.tr('辉光阈值', 'Bloom Threshold'),
                            value: fx.bloomThreshold,
                            min: 0.25,
                            max: 0.98,
                            step: 0.02,
                            onChanged: (v) => patch({'enabled': true, 'bloomThreshold': v}),
                          ),
                          const SizedBox(height: 8),
                          VlSlider(
                            label: ctrl.tr('辉光扩散半径', 'Bloom Radius'),
                            value: fx.bloomRadius,
                            min: 0.5,
                            max: 3.0,
                            step: 0.05,
                            onChanged: (v) => patch({'enabled': true, 'bloomRadius': v}),
                          ),
                        ],
                        const SizedBox(height: 10),
                        VlSlider(
                          label: ctrl.tr('角色描边 / 气场宽度', 'Character Outline / Aura'),
                          value: fx.outlineWidth,
                          min: 0.0,
                          max: 8.0,
                          step: 0.2,
                          tone: VlTone.secondary,
                          onChanged: (v) => patch({'enabled': true, 'outlineWidth': v}),
                        ),
                        if (fx.outlineWidth > 0.05) ...[
                          const SizedBox(height: 8),
                          VlSegmentedControl<int>(
                            size: VlSegmentSize.sm,
                            fullWidth: true,
                            value: fx.outlineGlow >= 0.5 ? 1 : 0,
                            options: [
                              VlSegmentOption(value: 0, label: ctrl.tr('实线描边', 'Solid Line')),
                              VlSegmentOption(value: 1, label: ctrl.tr('柔光气场', 'Glow Aura')),
                            ],
                            onChanged: (m) => patch({'enabled': true, 'outlineGlow': m.toDouble()}),
                          ),
                          const SizedBox(height: 8),
                          Wrap(
                            spacing: 6,
                            runSpacing: 6,
                            children: [
                              for (final sw in _kOutlineSwatches)
                                VlTag(
                                  clickable: true,
                                  active: fx.outlineHex.toUpperCase() == sw.hex,
                                  size: VlTagSize.sm,
                                  onTap: () => patch({'enabled': true, 'outlineHex': sw.hex}),
                                  child: Row(
                                    mainAxisSize: MainAxisSize.min,
                                    children: [
                                      Container(
                                        width: 9,
                                        height: 9,
                                        decoration: BoxDecoration(
                                          color: sw.color,
                                          border: Border.all(color: t.dividerHairline),
                                        ),
                                      ),
                                      const SizedBox(width: 5),
                                      Text(ctrl.isZh ? sw.labelZh : sw.labelEn),
                                    ],
                                  ),
                                ),
                            ],
                          ),
                        ],
                        const SizedBox(height: 10),
                        VlSlider(
                          label: ctrl.tr('色差分离 (RGB Split)', 'Chromatic Aberration'),
                          value: fx.chromaticAberration,
                          min: 0.0,
                          max: 8.0,
                          step: 0.2,
                          onChanged: (v) => patch({'enabled': true, 'chromaticAberration': v}),
                        ),
                        const SizedBox(height: 10),
                        VlSlider(
                          label: ctrl.tr('扫描线 (Scanlines)', 'Scanlines'),
                          value: fx.scanlineIntensity,
                          min: 0.0,
                          max: 1.0,
                          step: 0.02,
                          onChanged: (v) => patch({'enabled': true, 'scanlineIntensity': v}),
                        ),
                        const SizedBox(height: 10),
                        VlSlider(
                          label: ctrl.tr('漫画网点 (Halftone)', 'Manga Halftone'),
                          value: fx.halftone,
                          min: 0.0,
                          max: 1.0,
                          step: 0.02,
                          onChanged: (v) => patch({'enabled': true, 'halftone': v}),
                        ),
                        const SizedBox(height: 10),
                        VlSlider(
                          label: ctrl.tr('暗角 (Vignette)', 'Vignette'),
                          value: fx.vignette,
                          min: 0.0,
                          max: 1.0,
                          step: 0.02,
                          onChanged: (v) => patch({'enabled': true, 'vignette': v}),
                        ),
                        const SizedBox(height: 10),
                        VlSlider(
                          label: ctrl.tr('饱和度 (Saturation)', 'Saturation'),
                          value: fx.saturation,
                          min: 0.0,
                          max: 2.0,
                          step: 0.02,
                          onChanged: (v) => patch({'enabled': true, 'saturation': v}),
                        ),
                        const SizedBox(height: 10),
                        VlSlider(
                          label: ctrl.tr('对比度 (Contrast)', 'Contrast'),
                          value: fx.contrast,
                          min: 0.5,
                          max: 1.8,
                          step: 0.02,
                          onChanged: (v) => patch({'enabled': true, 'contrast': v}),
                        ),
                        const SizedBox(height: 10),
                        VlSlider(
                          label: ctrl.tr('冷暖色温 (Temp)', 'Color Temperature'),
                          value: fx.temperature,
                          min: -1.0,
                          max: 1.0,
                          step: 0.04,
                          onChanged: (v) => patch({'enabled': true, 'temperature': v}),
                        ),
                        const SizedBox(height: 10),
                        VlSlider(
                          label: ctrl.tr('胶片颗粒 (Grain)', 'Film Grain'),
                          value: fx.grain,
                          min: 0.0,
                          max: 0.3,
                          step: 0.01,
                          onChanged: (v) => patch({'enabled': true, 'grain': v}),
                        ),
                      ],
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

  String _describePreset(StudioController ctrl, String id) {
    for (final p in _kBuiltinPresets) {
      if (p.id == id) return ctrl.isZh ? p.descZh : p.descEn;
    }
    return ctrl.tr('自定义微调参数', 'Custom post-processing parameters');
  }
}

class _ShaderSampleTile extends StatelessWidget {
  const _ShaderSampleTile({
    required this.name,
    required this.description,
    required this.active,
    required this.onTap,
  });

  final String name;
  final String description;
  final bool active;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    final t = context.vl;
    final scale = context.vlScale;

    return GestureDetector(
      onTap: onTap,
      child: MouseRegion(
        cursor: SystemMouseCursors.click,
        child: Container(
          padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 8),
          decoration: BoxDecoration(
            color: active ? t.primary.text.withValues(alpha: 0.14) : t.bgElevated,
            border: Border.all(
              color: active ? t.primary.text : t.dividerHairline,
            ),
          ),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              Row(
                children: [
                  Expanded(
                    child: Text(
                      name,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(
                        color: active ? t.primary.text : t.textPrimary,
                        fontSize: scale.fontSm,
                        fontWeight: FontWeight.w700,
                      ),
                    ),
                  ),
                  if (active)
                    VlBadge(
                      size: VlBadgeSize.xs,
                      tone: VlTone.primary,
                      dot: true,
                      child: const Text('ON'),
                    ),
                ],
              ),
              if (description.isNotEmpty) ...[
                const SizedBox(height: 3),
                Text(
                  description,
                  maxLines: 2,
                  overflow: TextOverflow.ellipsis,
                  style: TextStyle(
                    color: t.textMuted,
                    fontSize: scale.fontXs,
                    height: 1.35,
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
