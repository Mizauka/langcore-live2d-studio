import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../models/studio_models.dart';
import '../../state/studio_controller.dart';

class ParamsPanel extends StatefulWidget {
  const ParamsPanel({super.key});

  @override
  State<ParamsPanel> createState() => _ParamsPanelState();
}

class _ParamsPanelState extends State<ParamsPanel> {
  String _group = 'all';
  String _query = '';

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final t = context.vl;
    final scale = context.vlScale;

    final q = _query.trim().toLowerCase();
    final List<ParamSpec> allSpecs = [...kStudioParamSpecs];
    final knownIds = {for (final s in kStudioParamSpecs) s.id};
    final rawParams = ctrl.rigManifest['parameters'];
    bool hasCustomParams = false;
    if (rawParams is List) {
      for (final item in rawParams) {
        if (item is! Map) continue;
        final id = (item['id'] ?? '').toString();
        if (id.isEmpty || knownIds.contains(id)) continue;
        knownIds.add(id);
        hasCustomParams = true;
        final minV = (item['min'] as num?)?.toDouble() ?? -1.0;
        final maxV = (item['max'] as num?)?.toDouble() ?? 1.0;
        final defV = (item['defaultValue'] as num?)?.toDouble() ?? 0.0;
        final stepV = (item['step'] as num?)?.toDouble() ??
            ((maxV - minV).abs() >= 20 ? 0.5 : 0.01);
        final labelEn = (item['label'] ?? id).toString();
        final labelZh = (item['labelZh'] ?? labelEn).toString();
        allSpecs.add(ParamSpec(
          id: id,
          labelZh: labelZh,
          labelEn: labelEn,
          group: 'custom',
          min: minV,
          max: maxV > minV ? maxV : minV + 1.0,
          defaultValue: defV.clamp(minV, maxV > minV ? maxV : minV + 1.0),
          step: stepV,
        ));
      }
    }

    final filtered = allSpecs.where((s) {
      if (_group != 'all' && s.group != _group) return false;
      if (q.isEmpty) return true;
      return s.id.toLowerCase().contains(q) ||
          s.labelZh.toLowerCase().contains(q) ||
          s.labelEn.toLowerCase().contains(q);
    }).toList(growable: false);

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        VlPanelHeader(
          title: ctrl.tr('参数调试', 'Parameters'),
          badge: '${filtered.length}',
          action: VlButton(
            size: VlButtonSize.sm,
            variant: VlButtonVariant.neutral,
            icon: 'reset',
            onPressed: () {
              if (_group == 'all') {
                unawaited(ctrl.resetAllParams());
              } else {
                unawaited(ctrl.resetParamGroup(_group));
              }
            },
            child: Text(ctrl.tr('归零', 'Reset')),
          ),
        ),
        const VlDivider(),
        Padding(
          padding: EdgeInsets.fromLTRB(scale.panePad, 10, scale.panePad, 8),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              VlInput(
                shape: VlInputShape.pill,
                prefixIcon: 'search',
                clearable: true,
                placeholder: ctrl.tr('筛选参数名称或 ID…', 'Filter parameter…'),
                onChanged: (v) => setState(() => _query = v),
                onClear: () => setState(() => _query = ''),
              ),
              const SizedBox(height: 8),
              Wrap(
                spacing: 6,
                runSpacing: 6,
                children: [
                  _groupTag(ctrl, 'all', ctrl.tr('全部', 'All')),
                  _groupTag(ctrl, 'head', ctrl.tr('头身', 'Head')),
                  _groupTag(ctrl, 'eyes', ctrl.tr('眼眉', 'Eyes')),
                  _groupTag(ctrl, 'mouth', ctrl.tr('嘴舌', 'Mouth')),
                  _groupTag(ctrl, 'ears_tail', ctrl.tr('耳尾', 'Ears/Tail')),
                  _groupTag(ctrl, 'body', ctrl.tr('发衣', 'Secondary')),
                  if (hasCustomParams)
                    _groupTag(ctrl, 'custom', ctrl.tr('模型专属', 'Custom')),
                ],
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
                for (final spec in filtered) ...[
                  Padding(
                    padding: const EdgeInsets.only(bottom: 12),
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.stretch,
                      children: [
                        VlSlider(
                          label: ctrl.isZh ? spec.labelZh : spec.labelEn,
                          value: ctrl.params[spec.id] ?? spec.defaultValue,
                          min: spec.min,
                          max: spec.max,
                          step: spec.step,
                          tone: spec.group == 'mouth' || spec.group == 'ears_tail'
                              ? VlTone.secondary
                              : VlTone.primary,
                          onChanged: (v) => unawaited(ctrl.setParam(spec.id, v)),
                        ),
                        const SizedBox(height: 2),
                        Text(
                          spec.id,
                          style: TextStyle(
                            color: t.textMuted,
                            fontSize: 10,
                            fontFamily: 'Consolas',
                          ),
                        ),
                      ],
                    ),
                  ),
                ],
              ],
            ),
          ),
        ),
      ],
    );
  }

  Widget _groupTag(StudioController ctrl, String id, String label) {
    return VlTag(
      clickable: true,
      active: _group == id,
      size: VlTagSize.sm,
      onTap: () => setState(() => _group = id),
      child: Text(label),
    );
  }
}
