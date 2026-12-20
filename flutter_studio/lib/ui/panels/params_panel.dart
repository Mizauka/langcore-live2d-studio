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
    final filtered = kStudioParamSpecs.where((s) {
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
