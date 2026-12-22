import 'dart:async';

import 'package:langrig_domain/langrig_domain.dart';
import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../state/studio_controller.dart';
import '../export_inochi_dialog.dart';

class ExtensionsPanel extends StatefulWidget {
  const ExtensionsPanel({super.key});

  @override
  State<ExtensionsPanel> createState() => _ExtensionsPanelState();
}

class _ExtensionsPanelState extends State<ExtensionsPanel> {
  bool _scannedOnce = false;

  String _capTypeLabel(StudioController ctrl, String type) => switch (type) {
        'codec.import' => ctrl.tr('格式导入', 'Importer'),
        'codec.export' => ctrl.tr('格式导出', 'Exporter'),
        'tracker' => ctrl.tr('面捕追踪源', 'Tracker'),
        'fx' => ctrl.tr('着色器包', 'Shader FX'),
        'output' => ctrl.tr('推流输出', 'Output'),
        'agent.bridge' => ctrl.tr('Agent 桥接', 'Agent Bridge'),
        _ => type,
      };

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    if (!_scannedOnce) {
      _scannedOnce = true;
      WidgetsBinding.instance.addPostFrameCallback((_) {
        if (mounted) ctrl.refreshExtensions();
      });
    }
    final t = context.vl;
    final scale = context.vlScale;
    final plugins = ctrl.discoveredExtensions;

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        VlPanelHeader(
          title: ctrl.tr('扩展与插件中心', 'Extensions'),
          badge: '${plugins.length}',
          action: VlIconButton(
            icon: 'refresh',
            size: VlIconButtonSize.sm,
            tooltip: ctrl.tr('重新扫描本地 plugin.json 扩展', 'Rescan local plugin.json extensions'),
            onPressed: ctrl.refreshExtensions,
          ),
        ),
        const VlDivider(),
        Expanded(
          child: VlScrollArea(
            padding: EdgeInsets.all(scale.panePad),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                VlCard(
                  padding: VlCardPadding.sm,
                  title: ctrl.tr('统一插件槽位 (plugin.json v1)', 'Unified Slots (plugin.json v1)'),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(
                        ctrl.tr(
                          '进程外隔离托管 5 类扩展：格式编解码、面捕源、Shader 包、推流输出与 Agent 桥接。自动扫描同级目录、extensions/ 与 LANGRIG_EXTENSIONS。',
                          'Process-isolated host for 5 capability slots: Codecs, Trackers, FX Shaders, Outputs, and Agent Bridges. Scans sibling dirs, extensions/, and LANGRIG_EXTENSIONS.',
                        ),
                        style: TextStyle(color: t.textMuted, fontSize: scale.fontXs, height: 1.4),
                      ),
                      const SizedBox(height: 8),
                      Wrap(
                        spacing: 6,
                        runSpacing: 6,
                        children: [
                          for (final slot in const [
                            'codec.import',
                            'codec.export',
                            'tracker',
                            'fx',
                            'output',
                            'agent.bridge',
                          ])
                            VlPillBadge(
                              tone: plugins.any((p) => p.capabilities.any((c) => c.type == slot))
                                  ? VlTone.primary
                                  : VlTone.neutral,
                              label: _capTypeLabel(ctrl, slot),
                            ),
                        ],
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 10),
                if (plugins.isEmpty)
                  VlCard(
                    padding: VlCardPadding.md,
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        Text(
                          ctrl.tr('未发现外部扩展插件', 'No External Extensions Found'),
                          style: TextStyle(
                            color: t.textPrimary,
                            fontSize: scale.fontSm,
                            fontWeight: FontWeight.w700,
                          ),
                        ),
                        const SizedBox(height: 4),
                        Text(
                          ctrl.tr(
                            '将包含 plugin.json 的扩展放在仓库同级目录或 %LOCALAPPDATA%\\QiTideLangRigStudio\\extensions 即可热发现。',
                            'Place a plugin.json folder in a sibling directory or %LOCALAPPDATA%\\QiTideLangRigStudio\\extensions.',
                          ),
                          style: TextStyle(color: t.textMuted, fontSize: scale.fontXs),
                        ),
                      ],
                    ),
                  )
                else
                  for (final ExtensionPluginManifest pl in plugins) ...[
                    VlCard(
                      padding: VlCardPadding.sm,
                      title: ctrl.tr(pl.nameZh, pl.name),
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.stretch,
                        children: [
                          Wrap(
                            spacing: 6,
                            runSpacing: 6,
                            children: [
                              VlPillBadge(
                                tone: pl.anyAvailable ? VlTone.success : VlTone.warning,
                                label: pl.anyAvailable
                                    ? ctrl.tr('就绪', 'Ready')
                                    : ctrl.tr('缺少可执行文件', 'Missing Binary'),
                              ),
                              VlPillBadge(
                                tone: VlTone.neutral,
                                label: pl.isLegacyFormat ? 'legacy' : 'v${pl.version}',
                              ),
                              for (final cap in pl.capabilities)
                                VlPillBadge(
                                  tone: VlTone.primary,
                                  label: _capTypeLabel(ctrl, cap.type),
                                ),
                            ],
                          ),
                          if (pl.description.isNotEmpty || pl.descriptionZh.isNotEmpty) ...[
                            const SizedBox(height: 6),
                            Text(
                              ctrl.tr(pl.descriptionZh, pl.description),
                              style: TextStyle(color: t.textSecondary, fontSize: scale.fontXs, height: 1.35),
                            ),
                          ],
                          if (pl.permissions.isNotEmpty) ...[
                            const SizedBox(height: 6),
                            Text(
                              '${ctrl.tr('声明权限', 'Permissions')}: ${pl.permissions.join(', ')}',
                              style: TextStyle(color: t.textMuted, fontSize: scale.fontXs),
                            ),
                          ],
                          const SizedBox(height: 6),
                          Text(
                            pl.manifestPath,
                            maxLines: 2,
                            overflow: TextOverflow.ellipsis,
                            style: TextStyle(
                              color: t.textMuted,
                              fontSize: 10,
                              fontFamily: 'Consolas',
                            ),
                          ),
                          if (pl.capabilities.any((c) => c.type == 'codec.export')) ...[
                            const SizedBox(height: 8),
                            Row(
                              mainAxisAlignment: MainAxisAlignment.end,
                              children: [
                                VlButton(
                                  size: VlButtonSize.sm,
                                  variant: VlButtonVariant.primary,
                                  icon: 'download',
                                  onPressed: () => unawaited(showExportInochiDialog(context)),
                                  child: Text(ctrl.tr('打开导出面板', 'Open Export')),
                                ),
                              ],
                            ),
                          ],
                        ],
                      ),
                    ),
                    const SizedBox(height: 8),
                  ],
              ],
            ),
          ),
        ),
      ],
    );
  }
}
