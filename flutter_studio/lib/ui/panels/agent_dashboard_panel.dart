import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../state/studio_controller.dart';

/// Dedicated right-side orchestration deck for `Agent` Mode (and reusable inside `Workspace`).
class AgentDashboardPanel extends StatefulWidget {
  const AgentDashboardPanel({super.key, this.embedded = false});

  final bool embedded;

  @override
  State<AgentDashboardPanel> createState() => _AgentDashboardPanelState();
}

class _AgentDashboardPanelState extends State<AgentDashboardPanel> {
  final TextEditingController _speechCtrl = TextEditingController(
    text: '大家好，我是通过 LangRig v2 驱动的智能体虚拟形象！',
  );
  String _selectedExpr = 'happy';

  static const List<(String, String, String)> _semanticStates = [
    ('idle', '待机', 'Idle'),
    ('listening', '倾听', 'Listening'),
    ('thinking', '思考', 'Thinking'),
    ('speaking', '发言', 'Speaking'),
    ('working', '执行中', 'Working'),
    ('reacting', '互动反应', 'Reacting'),
  ];

  @override
  void dispose() {
    _speechCtrl.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    final t = context.vl;
    final scale = context.vlScale;
    final orch = ctrl.agentOrchestrator;
    final srv = ctrl.controlServer;
    final v2Sess = ctrl.activeV2Session;

    return Container(
      decoration: widget.embedded
          ? null
          : BoxDecoration(
              color: t.bgSurface,
              border: Border(left: BorderSide(color: t.dividerHairline)),
            ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          if (!widget.embedded) ...[
            VlPanelHeader(
              title: ctrl.tr('Agent 智能体表演与编排台', 'Agent Orchestration Deck'),
              badge: ctrl.semanticState.toUpperCase(),
              action: VlPillBadge(
                tone: srv.isRunning ? VlTone.success : VlTone.neutral,
                label: srv.isRunning ? 'MCP :${srv.port}' : 'MCP OFF',
              ),
            ),
            const VlDivider(),
          ],
          Expanded(
            child: VlScrollArea(
              padding: EdgeInsets.all(scale.panePad),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: [
                  // 1. Semantic State Machine
                  VlCard(
                    padding: VlCardPadding.sm,
                    title: ctrl.tr('语义状态机', 'Semantic State Machine'),
                    child: Wrap(
                      spacing: 6,
                      runSpacing: 6,
                      children: [
                        for (final (id, zh, en) in _semanticStates)
                          VlButton(
                            size: VlButtonSize.sm,
                            variant: ctrl.semanticState == id
                                ? VlButtonVariant.primary
                                : VlButtonVariant.secondary,
                            onPressed: () {
                              orch.setSemanticState(id, source: 'user');
                              ctrl.setSemanticState(id);
                            },
                            child: Text(ctrl.tr(zh, en)),
                          ),
                      ],
                    ),
                  ),
                  const SizedBox(height: 10),

                  // 2. Quick Performance & Lip-Sync Simulator
                  VlCard(
                    padding: VlCardPadding.sm,
                    title: ctrl.tr('表演队列与口型模拟器', 'Performance & Lip-Sync Simulator'),
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.stretch,
                      children: [
                        VlInput(
                          controller: _speechCtrl,
                          label: ctrl.tr('台词 / 语音文本', 'Speech Text'),
                          placeholder: ctrl.tr('输入模拟台词…', 'Enter speech text…'),
                        ),
                        const SizedBox(height: 8),
                        Wrap(
                          spacing: 6,
                          runSpacing: 6,
                          children: [
                            for (final expr in ctrl.modelExpressions.take(6))
                              VlButton(
                                size: VlButtonSize.sm,
                                variant: _selectedExpr == expr.id
                                    ? VlButtonVariant.primary
                                    : VlButtonVariant.secondary,
                                onPressed: () => setState(() => _selectedExpr = expr.id),
                                child: Text(ctrl.tr(expr.nameZh, expr.name)),
                              ),
                          ],
                        ),
                        const SizedBox(height: 10),
                        Row(
                          children: [
                            Expanded(
                              child: VlButton(
                                size: VlButtonSize.sm,
                                variant: VlButtonVariant.primary,
                                icon: 'play',
                                onPressed: () => unawaited(
                                  ctrl.simulateAgentSpeech(
                                    _speechCtrl.text,
                                    expression: _selectedExpr,
                                  ),
                                ),
                                child: Text(ctrl.tr('执行表演', 'Perform')),
                              ),
                            ),
                            const SizedBox(width: 8),
                            VlButton(
                              size: VlButtonSize.sm,
                              variant: VlButtonVariant.neutral,
                              onPressed: () {
                                orch.clearQueue();
                                ctrl.setSemanticState('idle');
                                unawaited(ctrl.applyParamsPatch({'ParamMouthOpenY': 0.0}));
                              },
                              child: Text(ctrl.tr('打断复位', 'Interrupt')),
                            ),
                          ],
                        ),
                      ],
                    ),
                  ),
                  const SizedBox(height: 10),

                  // 3. Event & Trigger Routing Rules
                  VlCard(
                    padding: VlCardPadding.sm,
                    title: ctrl.tr('事件触发路由 (弹幕 / LLM / Webhook)', 'Event & Trigger Router'),
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.stretch,
                      children: [
                        for (final rule in orch.triggers) ...[
                          Row(
                            children: [
                              Expanded(
                                child: VlSwitch(
                                  value: rule.enabled,
                                  label: '${rule.eventType} → ${rule.expression ?? '-'}',
                                  onChanged: (v) => ctrl.toggleAgentTrigger(rule.id, v),
                                ),
                              ),
                              VlButton(
                                size: VlButtonSize.sm,
                                variant: VlButtonVariant.secondary,
                                onPressed: rule.enabled
                                    ? () => unawaited(ctrl.triggerAgentEvent(rule.eventType))
                                    : null,
                                child: Text(ctrl.tr('触发', 'Fire')),
                              ),
                            ],
                          ),
                          const SizedBox(height: 6),
                        ],
                      ],
                    ),
                  ),
                  const SizedBox(height: 10),

                  // 4. Workspace V2 Undo/Redo & Pending Agent Proposals (when a .l2rig v2 package is open)
                  if (v2Sess != null) ...[
                    VlCard(
                      padding: VlCardPadding.sm,
                      title: ctrl.tr('文档事务历史与 Agent 提案', 'Document History & Agent Proposals'),
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.stretch,
                        children: [
                          Row(
                            children: [
                              Expanded(
                                child: VlButton(
                                  size: VlButtonSize.sm,
                                  variant: VlButtonVariant.secondary,
                                  onPressed: v2Sess.canUndo ? () => unawaited(ctrl.undoV2Edit()) : null,
                                  child: Text(ctrl.tr('撤销 (${v2Sess.history.length})', 'Undo (${v2Sess.history.length})')),
                                ),
                              ),
                              const SizedBox(width: 8),
                              Expanded(
                                child: VlButton(
                                  size: VlButtonSize.sm,
                                  variant: VlButtonVariant.secondary,
                                  onPressed: v2Sess.canRedo ? () => unawaited(ctrl.redoV2Edit()) : null,
                                  child: Text(ctrl.tr('重做', 'Redo')),
                                ),
                              ),
                            ],
                          ),
                          if (v2Sess.pendingProposals.isNotEmpty) ...[
                            const SizedBox(height: 8),
                            for (final prop in v2Sess.pendingProposals)
                              Padding(
                                padding: const EdgeInsets.only(bottom: 6),
                                child: Row(
                                  children: [
                                    Expanded(
                                      child: Text(
                                        prop.summary,
                                        style: TextStyle(color: t.textPrimary, fontSize: scale.fontXs),
                                      ),
                                    ),
                                    VlButton(
                                      size: VlButtonSize.sm,
                                      variant: VlButtonVariant.primary,
                                      onPressed: () => unawaited(ctrl.approveAgentProposal(prop.id)),
                                      child: Text(ctrl.tr('应用', 'Apply')),
                                    ),
                                    const SizedBox(width: 4),
                                    VlButton(
                                      size: VlButtonSize.sm,
                                      variant: VlButtonVariant.neutral,
                                      onPressed: () => ctrl.rejectAgentProposal(prop.id),
                                      child: Text(ctrl.tr('忽略', 'Reject')),
                                    ),
                                  ],
                                ),
                              ),
                          ],
                        ],
                      ),
                    ),
                    const SizedBox(height: 10),
                  ],

                  // 5. Recent Agent & MCP Activity Stream
                  VlCard(
                    padding: VlCardPadding.sm,
                    title: ctrl.tr('实时控制与活动日志', 'Live Agent & Protocol Feed'),
                    child: orch.activityLog.isEmpty && ctrl.controlLogs.isEmpty
                        ? Text(
                            ctrl.tr('等待 Agent / MCP / 触发器事件…', 'Waiting for Agent / MCP / trigger activity…'),
                            style: TextStyle(color: t.textMuted, fontSize: scale.fontXs),
                          )
                        : Column(
                            crossAxisAlignment: CrossAxisAlignment.stretch,
                            children: [
                              for (final rec in orch.activityLog.take(8))
                                Padding(
                                  padding: const EdgeInsets.only(bottom: 4),
                                  child: Text(
                                    '[${rec.source}] ${rec.summary}',
                                    style: TextStyle(
                                      color: t.textSecondary,
                                      fontSize: 11,
                                      fontFamily: 'Consolas',
                                    ),
                                  ),
                                ),
                              for (final log in ctrl.controlLogs.take(6))
                                Padding(
                                  padding: const EdgeInsets.only(bottom: 4),
                                  child: Text(
                                    '${log.method} ${log.path} -> ${log.statusCode} (${log.summary})',
                                    style: TextStyle(
                                      color: t.textMuted,
                                      fontSize: 11,
                                      fontFamily: 'Consolas',
                                    ),
                                  ),
                                ),
                            ],
                          ),
                  ),
                ],
              ),
            ),
          ),
        ],
      ),
    );
  }
}
