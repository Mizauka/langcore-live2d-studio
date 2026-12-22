import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../state/studio_controller.dart';

/// Ultra-lightweight docked broadcast bar displayed exclusively in `Stage` mode.
/// Sits below the Native D3D11 Direct-Flip stage viewport (never obscured by the
/// native child HWND) while giving 1-click access to expressions, VTS tracking
/// calibration, Spout2 OBS output, and Pure OBS Mode (F11).
class StageControlBar extends StatelessWidget {
  const StageControlBar({super.key});

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final t = context.vl;
    final scale = context.vlScale;

    return Container(
      padding: EdgeInsets.symmetric(horizontal: scale.panePad, vertical: 8),
      decoration: BoxDecoration(
        color: t.bgSurface,
        border: Border(top: BorderSide(color: t.dividerHairline)),
      ),
      child: Center(
        heightFactor: 1.0,
        child: SingleChildScrollView(
          scrollDirection: Axis.horizontal,
          child: Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              // Quick Expressions
              for (final expr in ctrl.modelExpressions.take(6)) ...[
                VlButton(
                  size: VlButtonSize.sm,
                  variant: (ctrl.activeExpression == expr.id ||
                          ctrl.activeExpressions.contains(expr.id))
                      ? VlButtonVariant.primary
                      : VlButtonVariant.secondary,
                  onPressed: () => unawaited(ctrl.toggleExpressionById(expr.id)),
                  child: Text(ctrl.tr(expr.nameZh, expr.name)),
                ),
                const SizedBox(width: 6),
              ],
              Container(
                width: 1,
                height: 22,
                margin: const EdgeInsets.symmetric(horizontal: 6),
                color: t.dividerHairline,
              ),
              // Spout2 OBS Toggle
              VlButton(
                size: VlButtonSize.sm,
                variant: ctrl.obs.spoutActive
                    ? VlButtonVariant.primary
                    : VlButtonVariant.secondary,
                icon: 'rss',
                onPressed: () => unawaited(ctrl.toggleSpout(!ctrl.obs.spoutEnabled)),
                child: Text(
                  ctrl.obs.spoutActive
                      ? ctrl.tr('Spout2 推流中', 'Spout2 LIVE')
                      : ctrl.tr('开启 Spout2', 'Start Spout2'),
                ),
              ),
              const SizedBox(width: 6),
              // VTS Face Tracking Calibrate
              if (ctrl.vtsStatus.connected) ...[
                VlButton(
                  size: VlButtonSize.sm,
                  variant: VlButtonVariant.secondary,
                  icon: 'smartphone',
                  onPressed: () => unawaited(ctrl.calibrateVts()),
                  child: Text(ctrl.tr('校准面捕', 'Calibrate VTS')),
                ),
                const SizedBox(width: 6),
              ],
              // Pure OBS Stage Mode (F11)
              VlButton(
                size: VlButtonSize.sm,
                variant: VlButtonVariant.neutral,
                icon: 'maximize',
                onPressed: () => ctrl.togglePureObsMode(true),
                child: Text(
                  ctrl.tr('纯净舞台 (F11)', 'Pure Stage (F11)'),
                  style: TextStyle(fontSize: scale.fontXs),
                ),
              ),
            ],
          ),
        ),
      ),
    );
  }
}
