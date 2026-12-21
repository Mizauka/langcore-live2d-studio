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
  bool _showReadOnlyPhysics = false;

  static String _normalizeGroup(String id, String? rawGroup, ParamSpec? std) {
    if (std != null) return std.group;
    final g = (rawGroup ?? '').toLowerCase();
    if (g == 'head' || g == 'eyes' || g == 'mouth' || g == 'ears_tail' || g == 'body') {
      return g;
    }
    if (g == 'brows' || g == 'face') return 'eyes';
    if (g == 'physics') return 'body';
    final low = id.toLowerCase();
    if (low.contains('ear') || low.contains('tail')) return 'ears_tail';
    if (low.contains('angle') || low.contains('head') || low.contains('position')) return 'head';
    if (low.contains('eye') || low.contains('brow') || low.contains('cheek')) return 'eyes';
    if (low.contains('mouth') || low.contains('lip') || low.contains('tongue')) return 'mouth';
    if (low.contains('body') || low.contains('breath') || low.contains('arm') || low.contains('bust')) {
      return 'body';
    }
    return 'custom';
  }

  List<ParamSpec> _buildActiveModelSpecs(StudioController ctrl) {
    final stdById = {for (final s in kStudioParamSpecs) s.id: s};
    final rawParams = ctrl.rigManifest['parameters'];
    if (rawParams is List && rawParams.isNotEmpty) {
      final out = <ParamSpec>[];
      final seen = <String>{};
      for (final item in rawParams) {
        if (item is! Map) continue;
        final id = (item['id'] ?? '').toString();
        if (id.isEmpty || !seen.add(id)) continue;
        final std = stdById[id];
        final minV = (item['min'] as num?)?.toDouble() ?? std?.min ?? -1.0;
        final rawMax = (item['max'] as num?)?.toDouble() ?? std?.max ?? 1.0;
        final maxV = rawMax > minV ? rawMax : minV + 1.0;
        final defV = ((item['defaultValue'] as num?)?.toDouble() ?? std?.defaultValue ?? 0.0)
            .clamp(minV, maxV);
        final stepV = (item['step'] as num?)?.toDouble() ??
            std?.step ??
            ((maxV - minV).abs() >= 20 ? 0.5 : 0.01);
        final labelEn = (item['label'] ?? std?.labelEn ?? id).toString();
        final labelZh = (item['labelZh'] ?? std?.labelZh ?? labelEn).toString();
        final grp = _normalizeGroup(id, item['group']?.toString(), std);
        final roPhys = item['readOnlyPhysics'] == true;
        out.add(ParamSpec(
          id: id,
          labelZh: labelZh,
          labelEn: labelEn,
          group: grp,
          min: minV,
          max: maxV,
          defaultValue: defV,
          step: stepV,
          readOnlyPhysics: roPhys,
        ));
      }
      if (out.isNotEmpty) return out;
    }
    return kStudioParamSpecs;
  }

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final t = context.vl;
    final scale = context.vlScale;

    final q = _query.trim().toLowerCase();
    final rawSpecs = _buildActiveModelSpecs(ctrl);
    final int readOnlyPhysicsCount = rawSpecs.where((s) => s.readOnlyPhysics).length;
    final allSpecs = (_showReadOnlyPhysics || q.isNotEmpty)
        ? rawSpecs
        : rawSpecs.where((s) => !s.readOnlyPhysics).toList(growable: false);
    final availableGroups = {for (final s in allSpecs) s.group};
    final activeGroup =
        (_group == 'all' || availableGroups.contains(_group)) ? _group : 'all';

    final filtered = allSpecs.where((s) {
      if (activeGroup != 'all' && s.group != activeGroup) return false;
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
              if (activeGroup == 'all') {
                unawaited(ctrl.resetAllParams());
              } else {
                unawaited(ctrl.resetParamGroup(activeGroup));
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
                  _groupTag(activeGroup, 'all', ctrl.tr('全部', 'All')),
                  if (availableGroups.contains('head'))
                    _groupTag(activeGroup, 'head', ctrl.tr('头身', 'Head')),
                  if (availableGroups.contains('eyes'))
                    _groupTag(activeGroup, 'eyes', ctrl.tr('眼眉', 'Eyes')),
                  if (availableGroups.contains('mouth'))
                    _groupTag(activeGroup, 'mouth', ctrl.tr('嘴舌', 'Mouth')),
                  if (availableGroups.contains('ears_tail'))
                    _groupTag(activeGroup, 'ears_tail', ctrl.tr('耳尾', 'Ears/Tail')),
                  if (availableGroups.contains('body'))
                    _groupTag(activeGroup, 'body', ctrl.tr('发衣', 'Secondary')),
                  if (availableGroups.contains('custom'))
                    _groupTag(activeGroup, 'custom', ctrl.tr('模型专属', 'Custom')),
                  if (readOnlyPhysicsCount > 0)
                    VlTag(
                      clickable: true,
                      active: _showReadOnlyPhysics,
                      size: VlTagSize.sm,
                      onTap: () => setState(() => _showReadOnlyPhysics = !_showReadOnlyPhysics),
                      child: Text(ctrl.tr('物理输出 ($readOnlyPhysicsCount)', 'Physics Out ($readOnlyPhysicsCount)')),
                    ),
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
                          value: (ctrl.params[spec.id] ?? spec.defaultValue)
                              .clamp(spec.min, spec.max),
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
                          spec.readOnlyPhysics
                              ? '${spec.id} · ${ctrl.tr('物理输出', 'physics out')}'
                              : spec.id,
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

  Widget _groupTag(String activeGroup, String id, String label) {
    return VlTag(
      clickable: true,
      active: activeGroup == id,
      size: VlTagSize.sm,
      onTap: () => setState(() => _group = id),
      child: Text(label),
    );
  }
}
