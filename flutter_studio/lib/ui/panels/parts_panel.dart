import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../models/studio_models.dart';
import '../../state/studio_controller.dart';

class PartsPanel extends StatefulWidget {
  const PartsPanel({super.key});

  @override
  State<PartsPanel> createState() => _PartsPanelState();
}

class _PartsPanelState extends State<PartsPanel> {
  String _query = '';
  String _group = 'all';
  bool _blendedOnly = false;

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final t = context.vl;
    final scale = context.vlScale;

    final groups = <String>{'all'};
    int blendedCount = 0;
    for (final p in ctrl.parts) {
      groups.add(p.group);
      if (p.blendMode != 'normal') blendedCount++;
    }

    final blendOptions = [
      for (final b in kLayerBlendModes)
        VlSelectOption<String>(
          value: b.id,
          label: ctrl.isZh ? '${b.labelZh} (${b.labelEn})' : b.labelEn,
          badge: ctrl.isZh ? b.groupZh : b.groupEn,
        ),
    ];

    final q = _query.trim().toLowerCase();
    final filtered = ctrl.parts.where((p) {
      if (_blendedOnly && p.blendMode == 'normal') return false;
      if (_group != 'all' && p.group != _group) return false;
      if (q.isEmpty) return true;
      final bmSpec = findBlendModeSpec(p.blendMode);
      return p.id.toLowerCase().contains(q) ||
          p.name.toLowerCase().contains(q) ||
          p.nameZh.toLowerCase().contains(q) ||
          p.blendMode.toLowerCase().contains(q) ||
          bmSpec.labelZh.toLowerCase().contains(q);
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
                placeholder: ctrl.tr('搜索部件 ID、名称或混色模式…', 'Search part ID, name or blend…'),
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
                  VlTag(
                    clickable: true,
                    active: _blendedOnly,
                    tone: VlTone.secondary,
                    size: VlTagSize.sm,
                    onTap: () => setState(() => _blendedOnly = !_blendedOnly),
                    child: Text(
                      blendedCount > 0
                          ? ctrl.tr('混色 ($blendedCount)', 'Blended ($blendedCount)')
                          : ctrl.tr('仅混色', 'Blended'),
                    ),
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
                    final isBlended = part.blendMode != 'normal';
                    final bmSpec = findBlendModeSpec(part.blendMode);
                    return VlCard(
                      padding: VlCardPadding.sm,
                      accentSide: isBlended && part.visible
                          ? VlCardAccentSide.left
                          : VlCardAccentSide.none,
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
                                    Row(
                                      children: [
                                        Flexible(
                                          child: Text(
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
                                        ),
                                        if (isBlended) ...[
                                          const SizedBox(width: 6),
                                          VlBadge(
                                            size: VlBadgeSize.xs,
                                            tone: VlTone.secondary,
                                            child: Text(
                                              ctrl.isZh ? bmSpec.labelZh : bmSpec.labelEn,
                                            ),
                                          ),
                                        ],
                                      ],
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
                            const SizedBox(height: 6),
                            Row(
                              crossAxisAlignment: CrossAxisAlignment.end,
                              children: [
                                Expanded(
                                  child: VlSelect<String>(
                                    label: ctrl.tr('混合模式 (PS)', 'Blend Mode'),
                                    value: part.blendMode,
                                    options: blendOptions,
                                    searchable: true,
                                    searchPlaceholder: ctrl.tr(
                                      '搜索正片叠底、发光、柔光…',
                                      'Search Multiply, Glow, Overlay…',
                                    ),
                                    onChanged: (bm) => unawaited(
                                      ctrl.setPartBlendMode(part.id, bm),
                                    ),
                                  ),
                                ),
                                if (isBlended) ...[
                                  const SizedBox(width: 6),
                                  VlIconButton(
                                    icon: 'reset',
                                    size: VlIconButtonSize.sm,
                                    tone: VlIconButtonTone.neutral,
                                    tooltip: ctrl.tr('恢复正常混合', 'Reset to Normal'),
                                    onPressed: () => unawaited(
                                      ctrl.setPartBlendMode(part.id, 'normal'),
                                    ),
                                  ),
                                ],
                              ],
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
