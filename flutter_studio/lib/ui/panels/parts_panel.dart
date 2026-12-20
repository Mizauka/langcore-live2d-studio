import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../state/studio_controller.dart';

class PartsPanel extends StatefulWidget {
  const PartsPanel({super.key});

  @override
  State<PartsPanel> createState() => _PartsPanelState();
}

class _PartsPanelState extends State<PartsPanel> {
  String _query = '';
  String _group = 'all';

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final t = context.vl;
    final scale = context.vlScale;

    final groups = <String>{'all'};
    for (final p in ctrl.parts) {
      groups.add(p.group);
    }

    final q = _query.trim().toLowerCase();
    final filtered = ctrl.parts.where((p) {
      if (_group != 'all' && p.group != _group) return false;
      if (q.isEmpty) return true;
      return p.id.toLowerCase().contains(q) ||
          p.name.toLowerCase().contains(q) ||
          p.nameZh.toLowerCase().contains(q);
    }).toList(growable: false);

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        VlPanelHeader(
          title: ctrl.tr('部件图层', 'Parts & Layers'),
          badge: '${filtered.length}/${ctrl.parts.length}',
          action: VlIconButton(
            icon: 'refresh',
            size: VlIconButtonSize.sm,
            tone: VlIconButtonTone.neutral,
            tooltip: ctrl.tr('刷新部件列表', 'Refresh parts'),
            onPressed: () => unawaited(ctrl.refreshRigMetadata()),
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
                placeholder: ctrl.tr('搜索部件 ID 或名称…', 'Search part ID or name…'),
                onChanged: (v) => setState(() => _query = v),
                onClear: () => setState(() => _query = ''),
              ),
              const SizedBox(height: 8),
              Wrap(
                spacing: 6,
                runSpacing: 6,
                children: [
                  for (final g in groups)
                    VlTag(
                      clickable: true,
                      active: _group == g,
                      size: VlTagSize.sm,
                      onTap: () => setState(() => _group = g),
                      child: Text(g == 'all' ? ctrl.tr('全部', 'All') : g),
                    ),
                ],
              ),
            ],
          ),
        ),
        const VlDivider(),
        Expanded(
          child: filtered.isEmpty
              ? Center(
                  child: VlEmptyState(
                    icon: 'layers',
                    title: ctrl.tr('没有匹配的部件', 'No matching parts'),
                  ),
                )
              : ListView.separated(
                  padding: EdgeInsets.all(scale.panePad),
                  itemCount: filtered.length,
                  separatorBuilder: (_, _) => const SizedBox(height: 8),
                  itemBuilder: (context, index) {
                    final part = filtered[index];
                    return VlCard(
                      padding: VlCardPadding.sm,
                      surface: part.visible
                          ? VlCardSurface.surface
                          : VlCardSurface.activity,
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.stretch,
                        children: [
                          Row(
                            children: [
                              Expanded(
                                child: Column(
                                  crossAxisAlignment: CrossAxisAlignment.start,
                                  children: [
                                    Text(
                                      ctrl.isZh ? part.nameZh : part.name,
                                      maxLines: 1,
                                      overflow: TextOverflow.ellipsis,
                                      style: TextStyle(
                                        color: part.visible
                                            ? t.textPrimary
                                            : t.textMuted,
                                        fontSize: scale.fontSm,
                                        fontWeight: FontWeight.w700,
                                      ),
                                    ),
                                    Text(
                                      '${part.id} · z=${part.zIndex.toStringAsFixed(0)}',
                                      maxLines: 1,
                                      overflow: TextOverflow.ellipsis,
                                      style: TextStyle(
                                        color: t.textMuted,
                                        fontSize: 10,
                                        fontFamily: 'Consolas',
                                      ),
                                    ),
                                  ],
                                ),
                              ),
                              VlSwitch(
                                value: part.visible,
                                onChanged: (v) =>
                                    unawaited(ctrl.setPartVisibility(part.id, v)),
                              ),
                            ],
                          ),
                          if (part.visible) ...[
                            const SizedBox(height: 6),
                            VlSlider(
                              label: ctrl.tr('不透明度', 'Opacity'),
                              value: part.opacity,
                              min: 0.0,
                              max: 1.0,
                              step: 0.05,
                              onChanged: (v) =>
                                  unawaited(ctrl.setPartOpacity(part.id, v)),
                            ),
                          ],
                        ],
                      ),
                    );
                  },
                ),
        ),
      ],
    );
  }
}
