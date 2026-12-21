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

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        VlPanelHeader(
          title: ctrl.tr('性能监控', 'Performance Monitor'),
          badge: p.presentedFps > 0
              ? '${p.presentedFps.round()} FPS'
              : '${p.fps.round()} FPS',
        ),
        const VlDivider(),
        Expanded(
          child: VlScrollArea(
            padding: EdgeInsets.all(scale.panePad),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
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
                                cap == 0
                                    ? ctrl.tr('不限', 'MAX')
                                    : '$cap',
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
                        value: '${p.ambientHz} / ${p.fastPhysicsHz} Hz',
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
                          '逻辑核心：${p.cpuCores} 线程 · 原生 DirectComposition 零 Flutter 栅格化',
                          '${p.cpuCores} logical cores · DirectComposition stage',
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
                        maxCeiling: 30.0,
                      ),
                      if (p.gpuName.isNotEmpty) ...[
                        const SizedBox(height: 4),
                        Text(
                          p.gpuName,
                          maxLines: 1,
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
          ),
        ),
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
