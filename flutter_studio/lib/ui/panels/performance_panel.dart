import 'dart:async';
import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../models/studio_models.dart';
import '../../state/studio_controller.dart';

class PerformancePanel extends StatelessWidget {
  const PerformancePanel({super.key});

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final t = context.vl;
    final scale = context.vlScale;
    final p = ctrl.perf;
    final isTuning = ctrl.perfSubTab == 'tuning';

    final profileBadge = switch (ctrl.view.resourceProfile) {
      'low' => ctrl.tr('低 · 游戏优先', 'LOW · GAME'),
      'high' => ctrl.tr('高 · 零跳过', 'HIGH · 1:1'),
      'custom' => ctrl.tr('自定义', 'CUSTOM'),
      _ => ctrl.tr('均衡', 'BALANCED'),
    };

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        VlPanelHeader(
          title: ctrl.tr('性能与资源调度', 'Performance & QoS'),
          badge: p.presentedFps > 0
              ? '${p.presentedFps.round()} FPS'
              : '${p.fps.round()} FPS',
        ),
        Padding(
          padding: EdgeInsets.fromLTRB(scale.panePad, 6, scale.panePad, 6),
          child: Row(
            children: [
              Expanded(
                child: _SubTabPill(
                  label: ctrl.tr('实时监控', 'Live Monitor'),
                  active: !isTuning,
                  t: t,
                  scale: scale,
                  onTap: () => ctrl.setPerfSubTab('monitor'),
                ),
              ),
              const SizedBox(width: 6),
              Expanded(
                child: _SubTabPill(
                  label: ctrl.tr('资源与优化', 'QoS & Tuning'),
                  active: isTuning,
                  t: t,
                  scale: scale,
                  onTap: () => ctrl.setPerfSubTab('tuning'),
                ),
              ),
            ],
          ),
        ),
        const VlDivider(),
        Expanded(
          child: isTuning
              ? _TuningView(ctrl: ctrl, t: t, scale: scale, profileBadge: profileBadge)
              : _MonitorView(ctrl: ctrl, t: t, scale: scale, profileBadge: profileBadge),
        ),
      ],
    );
  }
}

class _MonitorView extends StatelessWidget {
  const _MonitorView({
    required this.ctrl,
    required this.t,
    required this.scale,
    required this.profileBadge,
  });

  final StudioController ctrl;
  final VlThemeTokens t;
  final VlScaleMetrics scale;
  final String profileBadge;

  @override
  Widget build(BuildContext context) {
    final p = ctrl.perf;
    final eng = ctrl.engineStatus;
    final vram = ctrl.vramBreakdown;

    final fpsCapLabel = ctrl.view.targetFps == 0
        ? ctrl.tr('不限', 'Unlimited')
        : '${ctrl.view.targetFps} FPS';
    final vramRatio = p.vramBudgetMB > 0
        ? (p.vramLocalMB / p.vramBudgetMB).clamp(0.0, 1.0)
        : 0.0;
    final ramRatio = p.sysRamTotalGB > 0
        ? (p.sysRamUsedGB / p.sysRamTotalGB).clamp(0.0, 1.0)
        : (p.sysRamLoadPct / 100.0).clamp(0.0, 1.0);
    final cpuRatio = (p.cpuPct / 100.0).clamp(0.0, 1.0);
    final gpuRatio = (p.gpuUtilPct / 100.0).clamp(0.0, 1.0);

    final partsTexMB = (vram['partsTexturesMB'] as num?)?.toDouble() ?? 0.0;
    final bakedMB = (vram['bakedStacksMB'] as num?)?.toDouble() ?? 0.0;
    final stageMB = (vram['stageSurfacesMB'] as num?)?.toDouble() ?? 0.0;
    final auxCacheMB = ((vram['auxDsvMB'] as num?)?.toDouble() ?? 0.0) +
        ((vram['auxClipMB'] as num?)?.toDouble() ?? 0.0) +
        ((vram['auxBackdropMB'] as num?)?.toDouble() ?? 0.0) +
        ((vram['staticBandCacheMB'] as num?)?.toDouble() ?? 0.0) +
        ((vram['postFxTargetsMB'] as num?)?.toDouble() ?? 0.0);
    final overheadMB =
        (vram['flutterAndDriverOverheadMB'] as num?)?.toDouble() ?? 0.0;

    final ambientSlotLabel = (p.ambientHz == 0 && p.fastPhysicsHz == 0)
        ? ctrl.tr('全量直刷', 'Full')
        : '${p.ambientHz} / ${p.fastPhysicsHz} Hz';

    return VlScrollArea(
      padding: EdgeInsets.all(scale.panePad),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          // Quick Resource Profile Strip
          Container(
            padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 8),
            decoration: BoxDecoration(
              color: t.bgSurface,
              borderRadius: BorderRadius.circular(8),
              border: Border.all(color: t.dividerHairline),
            ),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                Row(
                  children: [
                    Expanded(
                      child: Text(
                        ctrl.tr('资源分配档位', 'Resource Profile'),
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: TextStyle(
                          color: t.textPrimary,
                          fontSize: scale.fontXs,
                          fontWeight: FontWeight.w700,
                        ),
                      ),
                    ),
                    const SizedBox(width: 6),
                    VlBadge(
                      size: VlBadgeSize.xs,
                      tone: ctrl.view.resourceProfile == 'low'
                          ? VlTone.success
                          : (ctrl.view.resourceProfile == 'high'
                              ? VlTone.secondary
                              : VlTone.primary),
                      child: Text(profileBadge),
                    ),
                  ],
                ),
                const SizedBox(height: 6),
                Wrap(
                  spacing: 6,
                  runSpacing: 6,
                  children: [
                    for (final item in [
                      ('low', ctrl.tr('低 · 游戏优先', 'Low'), VlTone.success),
                      ('balanced', ctrl.tr('均衡', 'Balanced'), VlTone.primary),
                      ('high', ctrl.tr('高 · 零跳过', 'High'), VlTone.secondary),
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
                      onTap: () => ctrl.setPerfSubTab('tuning'),
                      child: Text(ctrl.tr('细项 →', 'Tune →')),
                    ),
                  ],
                ),
              ],
            ),
          ),
          const SizedBox(height: 12),

          // 1. FPS & Frame Pipeline
          VlCard(
            padding: VlCardPadding.sm,
            title: ctrl.tr('帧率与渲染 (FPS)', 'Frame Rate (FPS)'),
            extra: VlBadge(
              size: VlBadgeSize.xs,
              tone: p.skipPct >= 25.0 ? VlTone.success : VlTone.primary,
              child: Text(
                ctrl.tr(
                  '跳过 ${p.skipPct.round()}%',
                  'Skip ${p.skipPct.round()}%',
                ),
              ),
            ),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                Row(
                  crossAxisAlignment: CrossAxisAlignment.end,
                  children: [
                    Expanded(
                      child: _BigMetric(
                        label: ctrl.tr('实际提交帧率', 'Presented FPS'),
                        value: p.presentedFps.toStringAsFixed(1),
                        unit: 'FPS',
                        accent: t.primary.base,
                        t: t,
                        scale: scale,
                      ),
                    ),
                    Expanded(
                      child: _BigMetric(
                        label: ctrl.tr('循环步进 / 上限', 'Tick / Cap'),
                        value: p.fps.round().toString(),
                        unit: '/ $fpsCapLabel',
                        accent: t.textPrimary,
                        t: t,
                        scale: scale,
                      ),
                    ),
                  ],
                ),
                const SizedBox(height: 8),
                _Sparkline(
                  values: ctrl.perfFpsHistory,
                  color: t.primary.base,
                  gridColor: t.dividerHairline,
                  bgColor: t.bgActivity,
                ),
                const SizedBox(height: 10),
                _KeyValueRow(
                  label: ctrl.tr('单帧 CPU 耗时', 'Frame CPU Time'),
                  value: '${p.renderMs.toStringAsFixed(2)} ms',
                  t: t,
                  scale: scale,
                ),
                _KeyValueRow(
                  label: ctrl.tr('变形/绘制/呈现', 'Deform/Draw/Pres'),
                  value:
                      '${p.deformMs.toStringAsFixed(2)}/${p.drawMs.toStringAsFixed(2)}/${p.presentMs.toStringAsFixed(2)}ms',
                  t: t,
                  scale: scale,
                ),
                _KeyValueRow(
                  label: ctrl.tr('局部刷新', 'Partial Deform'),
                  value:
                      '${p.deformedParts}/${eng.partCount} · ${p.deformedVerts}/${p.totalVertices}V',
                  t: t,
                  scale: scale,
                ),
                const SizedBox(height: 8),
                Wrap(
                  spacing: 6,
                  runSpacing: 6,
                  children: [
                    for (final cap in kTargetFpsPresets)
                      VlTag(
                        clickable: true,
                        active: ctrl.view.targetFps == cap,
                        tone: cap == 0 || cap >= 120
                            ? VlTone.secondary
                            : VlTone.primary,
                        size: VlTagSize.sm,
                        onTap: () => unawaited(ctrl.setTargetFps(cap)),
                        child: Text(
                          cap == 0 ? ctrl.tr('不限', 'MAX') : '$cap',
                        ),
                      ),
                  ],
                ),
              ],
            ),
          ),
          const SizedBox(height: 12),

          // 2. Sampling Rates (VTS + Mouse Gaze + Adaptive Partial Refresh)
          VlCard(
            padding: VlCardPadding.sm,
            title: ctrl.tr('采样与刷新率', 'Sampling Rates'),
            extra: VlBadge(
              size: VlBadgeSize.xs,
              tone: ctrl.vtsStatus.receiving
                  ? VlTone.success
                  : (ctrl.view.gazeFollowCursor
                      ? VlTone.primary
                      : VlTone.neutral),
              child: Text(
                ctrl.vtsStatus.receiving
                    ? 'VTS LIVE'
                    : (ctrl.view.gazeFollowCursor
                        ? ctrl.tr('鼠标跟随', 'GAZE')
                        : ctrl.tr('待机', 'IDLE')),
              ),
            ),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                _KeyValueRow(
                  label: ctrl.tr('面捕 收/解/滤', 'VTS UDP/Parse/Flt'),
                  value:
                      '${p.vtsRawPps}/${p.vtsParsedPps}/${p.vtsFilterHz} Hz',
                  t: t,
                  scale: scale,
                ),
                _KeyValueRow(
                  label: ctrl.tr('鼠标 IPC / 平滑', 'Gaze IPC / Glide'),
                  value:
                      '${p.gazeIpcHz.toStringAsFixed(0)} / ${p.gazeGlideHz.toStringAsFixed(0)} Hz',
                  t: t,
                  scale: scale,
                ),
                _KeyValueRow(
                  label: ctrl.tr('网格变形刷新率', 'Mesh Deform Rate'),
                  value: '${p.deformHz.toStringAsFixed(1)} Hz',
                  t: t,
                  scale: scale,
                ),
                _KeyValueRow(
                  label: ctrl.tr('环境 / 次级物理', 'Ambient / Fast'),
                  value: ambientSlotLabel,
                  t: t,
                  scale: scale,
                ),
              ],
            ),
          ),
          const SizedBox(height: 12),

          // 3. CPU & GPU Utilization
          VlCard(
            padding: VlCardPadding.sm,
            title: ctrl.tr('CPU 与 GPU 占用', 'CPU & GPU Usage'),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                _MeterHeader(
                  title: ctrl.tr('CPU 进程', 'CPU Process'),
                  value:
                      '${p.cpuPct.toStringAsFixed(2)}% (1C ${p.cpuOneCorePct.toStringAsFixed(1)}%)',
                  t: t,
                  scale: scale,
                ),
                const SizedBox(height: 4),
                _MeterBar(
                  ratio: cpuRatio,
                  fillColor: t.primary.base,
                  trackColor: t.bgActivity,
                ),
                const SizedBox(height: 6),
                _Sparkline(
                  values: ctrl.perfCpuHistory,
                  color: t.primary.base,
                  gridColor: t.dividerHairline,
                  bgColor: t.bgActivity,
                  maxCeiling: 20.0,
                ),
                const SizedBox(height: 4),
                Text(
                  ctrl.tr(
                    '逻辑核心：${p.cpuCores} 线程 · ${_cpuPrioShort(ctrl, ctrl.view.cpuPriority)} · ${_gpuPrioShort(ctrl, ctrl.view.gpuPriority)}',
                    '${p.cpuCores} cores · ${_cpuPrioShort(ctrl, ctrl.view.cpuPriority)} · ${_gpuPrioShort(ctrl, ctrl.view.gpuPriority)}',
                  ),
                  style: TextStyle(
                    color: t.textMuted,
                    fontSize: scale.fontXs,
                  ),
                ),
                const SizedBox(height: 12),
                const VlDivider(),
                const SizedBox(height: 10),
                _MeterHeader(
                  title: ctrl.tr('GPU 渲染', 'GPU Render'),
                  value:
                      '${p.gpuUtilPct.toStringAsFixed(1)}% · ${p.gpuFrameMs.toStringAsFixed(2)}ms',
                  t: t,
                  scale: scale,
                ),
                const SizedBox(height: 4),
                _MeterBar(
                  ratio: gpuRatio,
                  fillColor: t.secondary.base,
                  trackColor: t.bgActivity,
                ),
                const SizedBox(height: 6),
                _Sparkline(
                  values: ctrl.perfGpuHistory,
                  color: t.secondary.base,
                  gridColor: t.dividerHairline,
                  bgColor: t.bgActivity,
                  maxCeiling: 20.0,
                ),
                if (p.gpuName.isNotEmpty) ...[
                  const SizedBox(height: 4),
                  Text(
                    p.gpuIdleClockLikely
                        ? ctrl.tr(
                            '${p.gpuName} · 显卡节能低频(P8)，切入高负载/游戏时单帧将降至 ~0.2ms',
                            '${p.gpuName} · Idle P-State clock (drops to ~0.2ms under load)',
                          )
                        : p.gpuName,
                    maxLines: 2,
                    overflow: TextOverflow.ellipsis,
                    style: TextStyle(
                      color: t.textMuted,
                      fontSize: scale.fontXs,
                      fontFamily: 'Consolas',
                    ),
                  ),
                ],
              ],
            ),
          ),
          const SizedBox(height: 12),

          // 4. RAM & VRAM
          VlCard(
            padding: VlCardPadding.sm,
            title: ctrl.tr('内存与显存占用', 'Memory & VRAM'),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                _MeterHeader(
                  title: ctrl.tr('应用内存 (RAM)', 'Process RAM'),
                  value: '${p.ramWorkingSetMB.toStringAsFixed(1)} MB',
                  t: t,
                  scale: scale,
                ),
                const SizedBox(height: 4),
                _MeterBar(
                  ratio: ramRatio,
                  fillColor: t.primary.base,
                  trackColor: t.bgActivity,
                ),
                const SizedBox(height: 6),
                _KeyValueRow(
                  label: ctrl.tr('私有 / 工作集', 'Private / WS'),
                  value:
                      '${p.ramPrivateMB.toStringAsFixed(1)} / ${p.ramWorkingSetMB.toStringAsFixed(1)} MB',
                  t: t,
                  scale: scale,
                ),
                _KeyValueRow(
                  label: ctrl.tr('系统内存', 'System RAM'),
                  value:
                      '${p.sysRamUsedGB.toStringAsFixed(1)}/${p.sysRamTotalGB.toStringAsFixed(1)}GB (${p.sysRamLoadPct}%)',
                  t: t,
                  scale: scale,
                ),
                const SizedBox(height: 10),
                const VlDivider(),
                const SizedBox(height: 10),
                _MeterHeader(
                  title: ctrl.tr('应用显存 (VRAM)', 'Process VRAM'),
                  value: p.vramBudgetMB > 0
                      ? '${p.vramLocalMB.toStringAsFixed(1)} / ${(p.vramBudgetMB / 1024.0).toStringAsFixed(1)} GB'
                      : '${p.vramLocalMB.toStringAsFixed(1)} MB',
                  t: t,
                  scale: scale,
                ),
                const SizedBox(height: 4),
                _MeterBar(
                  ratio: vramRatio,
                  fillColor: t.secondary.base,
                  trackColor: t.bgActivity,
                ),
                const SizedBox(height: 6),
                _KeyValueRow(
                  label: ctrl.tr('共享显存 (Shared)', 'Shared VRAM'),
                  value: '${p.vramSharedMB.toStringAsFixed(1)} MB',
                  t: t,
                  scale: scale,
                ),
                _KeyValueRow(
                  label: ctrl.tr('贴图/烘焙/舞台', 'Tex/Bake/Stage'),
                  value:
                      '${partsTexMB.toStringAsFixed(1)}/${bakedMB.toStringAsFixed(1)}/${stageMB.toStringAsFixed(1)}MB',
                  t: t,
                  scale: scale,
                ),
                _KeyValueRow(
                  label: ctrl.tr('缓存FX / 驱动', 'AuxFX / Driver'),
                  value:
                      '${auxCacheMB.toStringAsFixed(1)} / ${overheadMB.toStringAsFixed(1)} MB',
                  t: t,
                  scale: scale,
                ),
              ],
            ),
          ),
        ],
      ),
    );
  }
}

class _TuningView extends StatelessWidget {
  const _TuningView({
    required this.ctrl,
    required this.t,
    required this.scale,
    required this.profileBadge,
  });

  final StudioController ctrl;
  final VlThemeTokens t;
  final VlScaleMetrics scale;
  final String profileBadge;

  @override
  Widget build(BuildContext context) {
    final p = ctrl.perf;
    final v = ctrl.view;

    final profileHint = switch (v.resourceProfile) {
      'low' => ctrl.tr(
          '游戏省资源档：75% 硬件缩放 + 单线程变形 + 省电采样 + 正常 GPU(0) 防饿死，兼顾游戏帧率与模型流畅。',
          'Low / Game-Safe: 75% DComp scale + 1T deform + eco tracking + Normal GPU(0) to avoid game starvation.',
        ),
      'high' => ctrl.tr(
          '高响应直播防卡档：高优先级 CPU (MMCSS) + 高优先级 GPU (+3)，99% 显卡占用游戏下依然丝滑且全量 1:1 零跳过。',
          'High / Anti-Stutter: Above-Normal CPU (MMCSS) + DXGI GPU (+3) stays smooth under 99%-GPU games with 1:1 zero-skip.',
        ),
      'custom' => ctrl.tr(
          '自定义组合：已按下方独立开关与分档生效，所有设置自动持久化记住。',
          'Custom mix: active per-optimization switches & QoS settings below are persisted automatically.',
        ),
      _ => ctrl.tr(
          '均衡防卡推荐：正常 CPU + 防饿死 GPU (+1) + 禁用 Win11 后台降频，自适应采样与 14 域局部刷新兼顾流畅与低占用。',
          'Balanced: Normal CPU + anti-starve GPU (+1) + Win11 background anti-throttle, adaptive sampling & 14-domain deform.',
        ),
    };

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        // Pinned compact live telemetry strip so user sees immediate impact of every toggle!
        Container(
          padding: EdgeInsets.symmetric(horizontal: scale.panePad, vertical: 6),
          color: t.bgActivity,
          child: FittedBox(
            fit: BoxFit.scaleDown,
            alignment: Alignment.centerLeft,
            child: Text(
              '${p.presentedFps.toStringAsFixed(0)} FPS  ·  CPU ${p.cpuPct.toStringAsFixed(2)}%  ·  GPU ${p.gpuUtilPct.toStringAsFixed(1)}% (${p.gpuFrameMs.toStringAsFixed(2)}ms)  ·  VRAM ${p.vramLocalMB.toStringAsFixed(0)}MB',
              style: TextStyle(
                color: t.textSecondary,
                fontSize: scale.fontXs,
                fontFamily: 'Consolas',
                fontWeight: FontWeight.w600,
              ),
            ),
          ),
        ),
        const VlDivider(),
        Expanded(
          child: VlScrollArea(
            padding: EdgeInsets.all(scale.panePad),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                // Card 1: Resource Allocation Profile (Low / Balanced / High / Custom)
                VlCard(
                  padding: VlCardPadding.sm,
                  title: ctrl.tr('资源分配档位', 'Resource Allocation'),
                  extra: VlBadge(
                    size: VlBadgeSize.xs,
                    tone: v.resourceProfile == 'low'
                        ? VlTone.success
                        : (v.resourceProfile == 'high'
                            ? VlTone.secondary
                            : VlTone.primary),
                    child: Text(profileBadge),
                  ),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Wrap(
                        spacing: 6,
                        runSpacing: 6,
                        children: [
                          for (final item in [
                            ('low', ctrl.tr('低 · 游戏优先', 'Low · Game-Safe'), VlTone.success),
                            ('balanced', ctrl.tr('中 · 均衡推荐', 'Balanced'), VlTone.primary),
                            ('high', ctrl.tr('高 · 零跳过', 'High · Zero-Skip'), VlTone.secondary),
                          ])
                            VlTag(
                              clickable: true,
                              active: v.resourceProfile == item.$1,
                              tone: item.$3,
                              size: VlTagSize.sm,
                              onTap: () => unawaited(ctrl.applyResourceProfile(item.$1)),
                              child: Text(item.$2),
                            ),
                        ],
                      ),
                      const SizedBox(height: 8),
                      Text(
                        profileHint,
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

                // Card 2: OS CPU / GPU / Thread Scheduling (Anti-Contention)
                VlCard(
                  padding: VlCardPadding.sm,
                  title: ctrl.tr('进程调度与防抢占', 'OS Process QoS'),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      _OptionGroup(
                        title: ctrl.tr('CPU 线程优先级', 'CPU Thread Priority'),
                        hint: ctrl.tr(
                          '已自动禁用 Win11 后台降频；高档启用 MMCSS 防止游戏+录屏抢占导致卡顿',
                          'Win11 background throttle disabled; High uses MMCSS against game/OBS stutters',
                        ),
                        t: t,
                        scale: scale,
                        tags: [
                          (0, ctrl.tr('低 (节能)', 'Low'), VlTone.success),
                          (1, ctrl.tr('正常', 'Normal'), VlTone.primary),
                          (2, ctrl.tr('高 (MMCSS防卡)', 'High (MMCSS)'), VlTone.secondary),
                        ],
                        selected: v.cpuPriority,
                        onSelect: (val) => unawaited(ctrl.setCpuPriority(val)),
                      ),
                      const SizedBox(height: 10),
                      _OptionGroup(
                        title: ctrl.tr('GPU 渲染队列优先级', 'GPU Queue Priority'),
                        hint: ctrl.tr(
                          '模型满频仅占 ~1% GPU，设为 +1/+3 可防止 99% 显卡占用的 3D 游戏饿死 Live2D',
                          '+1/+3 prevents 99%-GPU 3D games from starving our ~1% GPU Live2D frames',
                        ),
                        t: t,
                        scale: scale,
                        tags: [
                          (0, ctrl.tr('温和 (0)', 'Gentle (0)'), VlTone.success),
                          (1, ctrl.tr('均衡 (+1防卡)', 'Balanced (+1)'), VlTone.primary),
                          (2, ctrl.tr('高 (+3直播优先)', 'High (+3)'), VlTone.secondary),
                        ],
                        selected: v.gpuPriority,
                        onSelect: (val) => unawaited(ctrl.setGpuPriority(val)),
                      ),
                      const SizedBox(height: 10),
                      _OptionGroup(
                        title: ctrl.tr('网格变形并发线程', 'Deform Worker Threads'),
                        hint: ctrl.tr(
                          '单线程零唤醒不抢游戏核心；超多图层可按需开多线程',
                          '1 thread avoids waking extra cores alongside games',
                        ),
                        t: t,
                        scale: scale,
                        tags: [
                          (1, ctrl.tr('单线程', '1T'), VlTone.success),
                          (2, ctrl.tr('2 线程', '2T'), VlTone.primary),
                          (4, ctrl.tr('4 线程', '4T'), VlTone.primary),
                          (0, ctrl.tr('自动', 'Auto'), VlTone.secondary),
                        ],
                        selected: v.deformThreads,
                        onSelect: (val) => unawaited(ctrl.setDeformThreads(val)),
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 12),

                // Card 3: Tracking & Deformation Optimizations (Individually Toggleable & Tiered!)
                VlCard(
                  padding: VlCardPadding.sm,
                  title: ctrl.tr('采样与变形优化', 'Tracking & Deform Opts'),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      _OptionGroup(
                        title: ctrl.tr('面捕 / 鼠标采样优化', 'VTS & Gaze Sampling'),
                        hint: ctrl.tr(
                          '关闭时 100% 全包 1:1 解析且不做静息死区跳过',
                          'Off = 100% 1:1 packet parse & zero deadband skipping',
                        ),
                        t: t,
                        scale: scale,
                        tags: [
                          (0, ctrl.tr('关闭 · 1:1全量', 'Off (1:1)'), VlTone.secondary),
                          (1, ctrl.tr('均衡自适应', 'Balanced'), VlTone.primary),
                          (2, ctrl.tr('省电强滤', 'Eco'), VlTone.success),
                        ],
                        selected: v.trackingOptTier,
                        onSelect: (val) => unawaited(ctrl.setTrackingOptTier(val)),
                      ),
                      const SizedBox(height: 10),
                      _OptionGroup(
                        title: ctrl.tr('14 域局部变形刷新', '14-Domain Partial Deform'),
                        hint: ctrl.tr(
                          '关闭时每帧全量计算全部部件；开启后仅刷新变化部位',
                          'Off = deform all parts every frame; Balanced/Eco skips idle domains',
                        ),
                        t: t,
                        scale: scale,
                        tags: [
                          (0, ctrl.tr('关闭 · 全量', 'Off (Full)'), VlTone.secondary),
                          (1, ctrl.tr('均衡局部', 'Balanced'), VlTone.primary),
                          (2, ctrl.tr('省电积极', 'Eco'), VlTone.success),
                        ],
                        selected: v.partialDeformTier,
                        onSelect: (val) => unawaited(ctrl.setPartialDeformTier(val)),
                      ),
                      const SizedBox(height: 10),
                      VlSwitch(
                        value: v.zeroSubmitSkip,
                        label: ctrl.tr(
                          '零变动帧跳过提交（静止时跳过 GPU 绘制）',
                          'Zero-Submit Skip (skip GPU draw when identical)',
                        ),
                        onChanged: (val) => unawaited(ctrl.setZeroSubmitSkip(val)),
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 12),

                // Card 4: GPU Caching, Texture Cap & FPS Cap
                VlCard(
                  padding: VlCardPadding.sm,
                  title: ctrl.tr('GPU 缓存与画质上限', 'GPU Cache & Caps'),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      VlSwitch(
                        value: v.bakeCoMovingStacks,
                        label: ctrl.tr(
                          '同动图层栈 GPU 烘焙（降 DrawCall 省显存）',
                          'Co-Moving Stack GPU Baking',
                        ),
                        onChanged: (val) => unawaited(ctrl.setBakeCoMovingStacks(val)),
                      ),
                      const SizedBox(height: 10),
                      _OptionGroup(
                        title: ctrl.tr('准静态分层缓存', 'Quasi-Static Band Cache'),
                        hint: ctrl.tr(
                          '关闭=单通道直绘零重建突发；均衡=抗抖动防闪烁；积极=适合 4K 超多图层',
                          'Off = direct single-pass; Balanced = anti-thrash; Aggressive = 4K heavy PSD',
                        ),
                        t: t,
                        scale: scale,
                        tags: [
                          (0, ctrl.tr('关闭 · 直绘', 'Off'), VlTone.secondary),
                          (1, ctrl.tr('均衡抗抖', 'Balanced'), VlTone.primary),
                          (2, ctrl.tr('积极 · 4K', 'Aggressive'), VlTone.success),
                        ],
                        selected: v.staticCacheTier,
                        onSelect: (val) => unawaited(ctrl.setStaticCacheTier(val)),
                      ),
                      const SizedBox(height: 10),
                      _OptionGroup(
                        title: ctrl.tr('舞台内部渲染缩放 (降 GPU 负载)', 'Stage Render Scale (GPU Load)'),
                        hint: ctrl.tr(
                          'DirectComposition 硬件无额外着色器缩放；75% 可降低 44% GPU 像素填充率',
                          'Hardware DComp scaling; 75% cuts GPU pixel fillrate by 44%',
                        ),
                        t: t,
                        scale: scale,
                        tags: [
                          (75, '75%', VlTone.success),
                          (85, '85%', VlTone.primary),
                          (100, ctrl.tr('100% 原生', '100%'), VlTone.secondary),
                        ],
                        selected: (v.renderScale * 100).round(),
                        onSelect: (val) => unawaited(ctrl.setRenderScale(val / 100.0)),
                      ),
                      const SizedBox(height: 10),
                      _OptionGroup(
                        title: ctrl.tr('贴图分辨率上限', 'Max Texture Size'),
                        t: t,
                        scale: scale,
                        tags: [
                          for (final sz in kMaxTextureSizePresets)
                            (
                              sz,
                              sz == 0 ? ctrl.tr('原图', 'Native') : '${sz}px',
                              sz == 0 ? VlTone.primary : VlTone.secondary,
                            ),
                        ],
                        selected: v.maxTextureSize,
                        onSelect: (val) => unawaited(ctrl.setMaxTextureSize(val)),
                      ),
                      const SizedBox(height: 10),
                      _OptionGroup(
                        title: ctrl.tr('帧率上限 (FPS)', 'Target FPS Cap'),
                        t: t,
                        scale: scale,
                        tags: [
                          for (final cap in kTargetFpsPresets)
                            (
                              cap,
                              cap == 0 ? ctrl.tr('不限', 'MAX') : '$cap',
                              cap == 0 || cap >= 120 ? VlTone.secondary : VlTone.primary,
                            ),
                        ],
                        selected: v.targetFps,
                        onSelect: (val) => unawaited(ctrl.setTargetFps(val)),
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

String _cpuPrioShort(StudioController ctrl, int tier) => switch (tier) {
      0 => ctrl.tr('CPU 低', 'CPU Low'),
      2 => ctrl.tr('CPU 高(MMCSS)', 'CPU MMCSS'),
      _ => ctrl.tr('CPU 正常', 'CPU Normal'),
    };

String _gpuPrioShort(StudioController ctrl, int tier) => switch (tier) {
      0 => ctrl.tr('GPU 温和(0)', 'GPU 0'),
      2 => ctrl.tr('GPU 直播优先(+3)', 'GPU +3'),
      _ => ctrl.tr('GPU 防卡(+1)', 'GPU +1'),
    };

class _SubTabPill extends StatelessWidget {
  const _SubTabPill({
    required this.label,
    required this.active,
    required this.t,
    required this.scale,
    required this.onTap,
  });

  final String label;
  final bool active;
  final VlThemeTokens t;
  final VlScaleMetrics scale;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    return GestureDetector(
      onTap: onTap,
      child: MouseRegion(
        cursor: SystemMouseCursors.click,
        child: Container(
          padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 6),
          decoration: BoxDecoration(
            color: active ? t.primary.soft : t.bgActivity,
            borderRadius: BorderRadius.circular(6),
            border: Border.all(
              color: active ? t.primary.base : t.dividerHairline,
            ),
          ),
          alignment: Alignment.center,
          child: Text(
            label,
            maxLines: 1,
            overflow: TextOverflow.ellipsis,
            style: TextStyle(
              color: active ? t.primary.text : t.textSecondary,
              fontSize: scale.fontXs,
              fontWeight: active ? FontWeight.w700 : FontWeight.w500,
            ),
          ),
        ),
      ),
    );
  }
}

class _OptionGroup extends StatelessWidget {
  const _OptionGroup({
    required this.title,
    required this.t,
    required this.scale,
    required this.tags,
    required this.selected,
    required this.onSelect,
    this.hint,
  });

  final String title;
  final String? hint;
  final VlThemeTokens t;
  final VlScaleMetrics scale;
  final List<(int, String, VlTone)> tags;
  final int selected;
  final ValueChanged<int> onSelect;

  @override
  Widget build(BuildContext context) {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Text(
          title,
          style: TextStyle(
            color: t.textPrimary,
            fontSize: scale.fontXs,
            fontWeight: FontWeight.w700,
          ),
        ),
        const SizedBox(height: 5),
        Wrap(
          spacing: 6,
          runSpacing: 6,
          children: [
            for (final item in tags)
              VlTag(
                clickable: true,
                active: selected == item.$1,
                tone: item.$3,
                size: VlTagSize.sm,
                onTap: () => onSelect(item.$1),
                child: Text(item.$2),
              ),
          ],
        ),
        if (hint != null) ...[
          const SizedBox(height: 4),
          Text(
            hint!,
            style: TextStyle(
              color: t.textMuted,
              fontSize: scale.fontXs,
              height: 1.35,
            ),
          ),
        ],
      ],
    );
  }
}

class _BigMetric extends StatelessWidget {
  const _BigMetric({
    required this.label,
    required this.value,
    required this.unit,
    required this.accent,
    required this.t,
    required this.scale,
  });

  final String label;
  final String value;
  final String unit;
  final Color accent;
  final VlThemeTokens t;
  final VlScaleMetrics scale;

  @override
  Widget build(BuildContext context) {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Text(
          label,
          maxLines: 1,
          overflow: TextOverflow.ellipsis,
          style: TextStyle(color: t.textMuted, fontSize: scale.fontXs),
        ),
        const SizedBox(height: 2),
        FittedBox(
          fit: BoxFit.scaleDown,
          alignment: Alignment.centerLeft,
          child: Row(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.baseline,
            textBaseline: TextBaseline.alphabetic,
            children: [
              Text(
                value,
                style: TextStyle(
                  color: accent,
                  fontSize: 19,
                  fontWeight: FontWeight.w800,
                  fontFamily: 'Consolas',
                ),
              ),
              const SizedBox(width: 4),
              Text(
                unit,
                style: TextStyle(
                  color: t.textSecondary,
                  fontSize: scale.fontXs,
                  fontFamily: 'Consolas',
                ),
              ),
            ],
          ),
        ),
      ],
    );
  }
}

class _MeterHeader extends StatelessWidget {
  const _MeterHeader({
    required this.title,
    required this.value,
    required this.t,
    required this.scale,
  });

  final String title;
  final String value;
  final VlThemeTokens t;
  final VlScaleMetrics scale;

  @override
  Widget build(BuildContext context) {
    return Row(
      children: [
        Expanded(
          child: Text(
            title,
            maxLines: 1,
            overflow: TextOverflow.ellipsis,
            style: TextStyle(
              color: t.textPrimary,
              fontSize: scale.fontXs,
              fontWeight: FontWeight.w700,
            ),
          ),
        ),
        const SizedBox(width: 6),
        Flexible(
          flex: 0,
          child: Text(
            value,
            maxLines: 1,
            overflow: TextOverflow.ellipsis,
            style: TextStyle(
              color: t.textSecondary,
              fontSize: scale.fontXs,
              fontFamily: 'Consolas',
            ),
          ),
        ),
      ],
    );
  }
}

class _KeyValueRow extends StatelessWidget {
  const _KeyValueRow({
    required this.label,
    required this.value,
    required this.t,
    required this.scale,
  });

  final String label;
  final String value;
  final VlThemeTokens t;
  final VlScaleMetrics scale;

  @override
  Widget build(BuildContext context) {
    return Padding(
      padding: const EdgeInsets.symmetric(vertical: 2),
      child: Row(
        children: [
          Expanded(
            child: Text(
              label,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: TextStyle(color: t.textMuted, fontSize: scale.fontXs),
            ),
          ),
          const SizedBox(width: 6),
          Flexible(
            flex: 0,
            child: Text(
              value,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: TextStyle(
                color: t.textPrimary,
                fontSize: scale.fontXs,
                fontFamily: 'Consolas',
                fontWeight: FontWeight.w600,
              ),
            ),
          ),
        ],
      ),
    );
  }
}

class _MeterBar extends StatelessWidget {
  const _MeterBar({
    required this.ratio,
    required this.fillColor,
    required this.trackColor,
  });

  final double ratio;
  final Color fillColor;
  final Color trackColor;

  @override
  Widget build(BuildContext context) {
    return ClipRRect(
      borderRadius: BorderRadius.circular(4),
      child: SizedBox(
        height: 6,
        child: Stack(
          fit: StackFit.expand,
          children: [
            ColoredBox(color: trackColor),
            FractionallySizedBox(
              alignment: Alignment.centerLeft,
              widthFactor: ratio.clamp(0.0, 1.0),
              child: ColoredBox(color: fillColor),
            ),
          ],
        ),
      ),
    );
  }
}

class _Sparkline extends StatelessWidget {
  const _Sparkline({
    required this.values,
    required this.color,
    required this.gridColor,
    required this.bgColor,
    this.maxCeiling,
  });

  final List<double> values;
  final Color color;
  final Color gridColor;
  final Color bgColor;
  final double? maxCeiling;

  @override
  Widget build(BuildContext context) {
    return ClipRRect(
      borderRadius: BorderRadius.circular(6),
      child: Container(
        height: 36,
        color: bgColor,
        child: CustomPaint(
          painter: _SparklinePainter(
            values: values,
            color: color,
            gridColor: gridColor,
            maxCeiling: maxCeiling,
          ),
        ),
      ),
    );
  }
}

class _SparklinePainter extends CustomPainter {
  const _SparklinePainter({
    required this.values,
    required this.color,
    required this.gridColor,
    this.maxCeiling,
  });

  final List<double> values;
  final Color color;
  final Color gridColor;
  final double? maxCeiling;

  @override
  void paint(Canvas canvas, Size size) {
    final gridPaint = Paint()
      ..color = gridColor
      ..strokeWidth = 1.0;
    canvas.drawLine(
      Offset(0, size.height * 0.5),
      Offset(size.width, size.height * 0.5),
      gridPaint,
    );
    if (values.length < 2) return;

    double hi = maxCeiling ?? 10.0;
    for (final v in values) {
      if (v > hi) hi = v;
    }
    hi = math.max(1.0, hi * 1.15);

    final path = Path();
    final fillPath = Path();
    final n = values.length;
    for (int i = 0; i < n; i++) {
      final x = (i / (n - 1)) * size.width;
      final norm = (values[i] / hi).clamp(0.0, 1.0);
      final y = size.height - 3.0 - norm * (size.height - 6.0);
      if (i == 0) {
        path.moveTo(x, y);
        fillPath.moveTo(x, size.height);
        fillPath.lineTo(x, y);
      } else {
        path.lineTo(x, y);
        fillPath.lineTo(x, y);
      }
    }
    fillPath.lineTo(size.width, size.height);
    fillPath.close();

    final fillPaint = Paint()
      ..color = color.withValues(alpha: 0.16)
      ..style = PaintingStyle.fill;
    final linePaint = Paint()
      ..color = color
      ..strokeWidth = 1.6
      ..style = PaintingStyle.stroke
      ..strokeJoin = StrokeJoin.round;

    canvas.drawPath(fillPath, fillPaint);
    canvas.drawPath(path, linePaint);
  }

  @override
  bool shouldRepaint(covariant _SparklinePainter oldDelegate) => true;
}
