import 'dart:async';
import 'dart:convert';

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../state/studio_controller.dart';

class McpConsolePanel extends StatelessWidget {
  const McpConsolePanel({super.key});

  String _buildMcpConfigSnippet(StudioController ctrl) {
    final config = {
      'mcpServers': {
        'langcore-langrig-studio': {
          'command': 'node',
          'args': ['scripts/agent-mcp-server.mjs'],
          'env': {
            'LANGRIG_STUDIO_URL': ctrl.controlServer.baseUrl,
          },
        },
      },
    };
    return const JsonEncoder.withIndent('  ').convert(config);
  }

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final srv = ctrl.controlServer;
    final t = context.vl;
    final scale = context.vlScale;

    final mcpSnippet = _buildMcpConfigSnippet(ctrl);
    final cliExamples = '''
# 查询在线 Studio 状态
node scripts/l2rig-cli.mjs studio status

# 控制表情、参数与耳尾
node scripts/l2rig-cli.mjs studio expr surprised
node scripts/l2rig-cli.mjs studio params --set ParamAngleZ=20 --set ParamMouthTongueOut=0.8
node scripts/l2rig-cli.mjs studio ear L
node scripts/l2rig-cli.mjs studio tail

# 实时热修补动力学并保存
node scripts/l2rig-cli.mjs studio patch --set kinematics.hair.backGravityRelax=0.82 --save

# 直接调用本地 D3D11 渲染 PNG
node scripts/l2rig-cli.mjs studio render --out ./pose.png --transparent

# 启动 MCP Stdio 服务器
node scripts/l2rig-cli.mjs mcp'''
        .trim();

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        VlPanelHeader(
          title: ctrl.tr('MCP 与 CLI 桥接', 'MCP & CLI Bridge'),
          badge: srv.isRunning ? ':${srv.port}' : 'OFF',
          action: VlButton(
            size: VlButtonSize.sm,
            variant: srv.isRunning
                ? VlButtonVariant.neutral
                : VlButtonVariant.primary,
            onPressed: () => unawaited(ctrl.toggleControlServer()),
            child: Text(srv.isRunning
                ? ctrl.tr('停止', 'Stop')
                : ctrl.tr('启动', 'Start')),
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
                  accentSide: VlCardAccentSide.left,
                  accentTone: srv.isRunning ? VlTone.success : VlTone.warning,
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Row(
                        children: [
                          VlBadge(
                            tone: srv.isRunning ? VlTone.success : VlTone.warning,
                            dot: true,
                            child: Text(
                              srv.isRunning
                                  ? ctrl.tr('本地环回服务运行中', 'Loopback Active')
                                  : ctrl.tr('服务未启动', 'Stopped'),
                            ),
                          ),
                          const Spacer(),
                          VlBadge(
                            tone: VlTone.neutral,
                            child: Text(ctrl.semanticState),
                          ),
                        ],
                      ),
                      const SizedBox(height: 8),
                      SelectableText(
                        srv.baseUrl,
                        style: TextStyle(
                          color: t.primary.text,
                          fontSize: scale.fontSm,
                          fontWeight: FontWeight.w700,
                          fontFamily: 'Consolas',
                        ),
                      ),
                      const SizedBox(height: 4),
                      Text(
                        ctrl.tr(
                          '仅监听 127.0.0.1 本地环回。同时兼容 /api/agent/*（MCP 标准表演接口）与 /api/rig/*、/api/studio/*（LangRig 实时热控接口）。',
                          'Strictly bound to 127.0.0.1 loopback. Exposes both /api/agent/* and /api/rig/* + /api/studio/* live endpoints.',
                        ),
                        style: TextStyle(
                          color: t.textMuted,
                          fontSize: scale.fontXs,
                          height: 1.45,
                        ),
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 12),

                // MCP Config Copy Card
                VlCard(
                  padding: VlCardPadding.sm,
                  title: ctrl.tr('MCP Server 配置 (Claude / Cursor / Codex)', 'MCP Server Config'),
                  extra: VlIconButton(
                    icon: 'copy',
                    size: VlIconButtonSize.sm,
                    tooltip: ctrl.tr('复制 MCP JSON 配置', 'Copy MCP JSON'),
                    onPressed: () {
                      unawaited(Clipboard.setData(ClipboardData(text: mcpSnippet)));
                      ctrl.toast.show(
                        ctrl.tr('已复制 MCP 配置 JSON', 'Copied MCP config JSON'),
                        tone: VlToastTone.success,
                      );
                    },
                  ),
                  child: Container(
                    padding: const EdgeInsets.all(10),
                    color: t.bgActivity,
                    child: SelectableText(
                      mcpSnippet,
                      style: TextStyle(
                        color: t.textPrimary,
                        fontSize: 11,
                        fontFamily: 'Consolas',
                        height: 1.4,
                      ),
                    ),
                  ),
                ),
                const SizedBox(height: 12),

                // CLI Cheatsheet Card
                VlCard(
                  padding: VlCardPadding.sm,
                  title: ctrl.tr('CLI 常用命令', 'CLI Quick Reference'),
                  extra: VlIconButton(
                    icon: 'copy',
                    size: VlIconButtonSize.sm,
                    tooltip: ctrl.tr('复制 CLI 命令', 'Copy CLI commands'),
                    onPressed: () {
                      unawaited(Clipboard.setData(ClipboardData(text: cliExamples)));
                      ctrl.toast.show(
                        ctrl.tr('已复制 CLI 命令示例', 'Copied CLI examples'),
                        tone: VlToastTone.success,
                      );
                    },
                  ),
                  child: Container(
                    padding: const EdgeInsets.all(10),
                    color: t.bgActivity,
                    child: SelectableText(
                      cliExamples,
                      style: TextStyle(
                        color: t.textSecondary,
                        fontSize: 10.5,
                        fontFamily: 'Consolas',
                        height: 1.45,
                      ),
                    ),
                  ),
                ),
                const SizedBox(height: 12),

                // Live Incoming Log Stream
                VlSectionHeader(
                  title: ctrl.tr('实时调用日志', 'Recent Requests'),
                  meta: '${ctrl.controlLogs.length}',
                  action: ctrl.controlLogs.isEmpty
                      ? null
                      : VlButton(
                          size: VlButtonSize.xs,
                          variant: VlButtonVariant.ghost,
                          onPressed: ctrl.clearControlLogs,
                          child: Text(ctrl.tr('清空', 'Clear')),
                        ),
                ),
                const SizedBox(height: 6),
                if (ctrl.controlLogs.isEmpty)
                  VlCard(
                    padding: VlCardPadding.sm,
                    surface: VlCardSurface.activity,
                    child: Text(
                      ctrl.tr(
                        '尚无 MCP / CLI 请求。通过 CLI 或任意 MCP Agent 调用后将在此实时显示。',
                        'No MCP/CLI requests yet. Calls from Agents or l2rig-cli will stream here.',
                      ),
                      style: TextStyle(
                        color: t.textMuted,
                        fontSize: scale.fontXs,
                      ),
                    ),
                  )
                else
                  for (final entry in ctrl.controlLogs.take(20)) ...[
                    Container(
                      margin: const EdgeInsets.only(bottom: 6),
                      padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 7),
                      decoration: BoxDecoration(
                        color: t.bgElevated,
                        border: Border.all(color: t.dividerHairline),
                      ),
                      child: Row(
                        children: [
                          VlBadge(
                            size: VlBadgeSize.xs,
                            tone: entry.statusCode < 300
                                ? VlTone.success
                                : VlTone.danger,
                            child: Text('${entry.statusCode}'),
                          ),
                          const SizedBox(width: 6),
                          Expanded(
                            child: Text(
                              '${entry.method} ${entry.path} · ${entry.summary}',
                              maxLines: 1,
                              overflow: TextOverflow.ellipsis,
                              style: TextStyle(
                                color: t.textPrimary,
                                fontSize: 11,
                                fontFamily: 'Consolas',
                              ),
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
}
