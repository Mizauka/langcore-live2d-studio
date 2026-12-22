import 'dart:collection';

class AgentTriggerRule {
  const AgentTriggerRule({
    required this.id,
    required this.eventType,
    this.expression,
    this.motionId,
    this.speechTemplate = '',
    this.enabled = true,
  });

  final String id;
  final String eventType; // e.g. chat_mention | tts_start | gift | webhook | hotkey
  final String? expression;
  final String? motionId;
  final String speechTemplate;
  final bool enabled;

  Map<String, dynamic> toJson() => {
        'id': id,
        'eventType': eventType,
        'expression': ?expression,
        'motionId': ?motionId,
        'speechTemplate': speechTemplate,
        'enabled': enabled,
      };
}

class AgentActivityRecord {
  const AgentActivityRecord({
    required this.timestamp,
    required this.source,
    required this.kind,
    required this.summary,
  });

  final DateTime timestamp;
  final String source; // mcp | http | trigger | workspace
  final String kind;   // state | perform | proposal | undo | plugin
  final String summary;

  Map<String, dynamic> toJson() => {
        'timestamp': timestamp.toIso8601String(),
        'source': source,
        'kind': kind,
        'summary': summary,
      };
}

/// Shell-side Agent Orchestrator (semantic state machine, trigger routing, activity log).
/// Strictly kept OUT of `langrig-core` so Core remains a lean real-time rendering daemon.
class AgentOrchestrator {
  String _semanticState = 'idle';
  final Queue<Map<String, dynamic>> _pendingClips = Queue();
  final List<AgentTriggerRule> _triggers = [
    const AgentTriggerRule(
      id: 'greet_mention',
      eventType: 'chat_mention',
      expression: 'happy',
      speechTemplate: '你好呀！收到消息啦~',
    ),
    const AgentTriggerRule(
      id: 'thinking_query',
      eventType: 'llm_thinking',
      expression: 'shy',
    ),
    const AgentTriggerRule(
      id: 'celebrate_gift',
      eventType: 'stream_gift',
      expression: 'starry',
      speechTemplate: '谢谢投喂！',
    ),
  ];
  final List<AgentActivityRecord> _activityLog = [];

  String get semanticState => _semanticState;
  List<Map<String, dynamic>> get queuedClips => List.unmodifiable(_pendingClips);
  List<AgentTriggerRule> get triggers => List.unmodifiable(_triggers);
  List<AgentActivityRecord> get activityLog => List.unmodifiable(_activityLog);

  void setSemanticState(String next, {String source = 'mcp'}) {
    _semanticState = next.trim().isEmpty ? 'idle' : next.trim();
    recordActivity(source: source, kind: 'state', summary: 'State -> $_semanticState');
  }

  void enqueueClip(Map<String, dynamic> clip, {String source = 'mcp'}) {
    _pendingClips.addLast(clip);
    recordActivity(
      source: source,
      kind: 'perform',
      summary: 'Enqueued clip: ${clip['expression'] ?? clip['requestId'] ?? 'unnamed'}',
    );
  }

  Map<String, dynamic>? popNextClip() {
    if (_pendingClips.isEmpty) return null;
    return _pendingClips.removeFirst();
  }

  void clearQueue({String source = 'user'}) {
    _pendingClips.clear();
    _semanticState = 'idle';
    recordActivity(source: source, kind: 'perform', summary: 'Interrupted queue & reset to idle');
  }

  void addTrigger(AgentTriggerRule rule) {
    _triggers.removeWhere((t) => t.id == rule.id);
    _triggers.add(rule);
  }

  void toggleTrigger(String id, bool enabled) {
    final idx = _triggers.indexWhere((t) => t.id == id);
    if (idx < 0) return;
    final cur = _triggers[idx];
    _triggers[idx] = AgentTriggerRule(
      id: cur.id,
      eventType: cur.eventType,
      expression: cur.expression,
      motionId: cur.motionId,
      speechTemplate: cur.speechTemplate,
      enabled: enabled,
    );
  }

  List<AgentTriggerRule> matchEvent(String eventType) {
    return _triggers.where((t) => t.enabled && t.eventType == eventType).toList();
  }

  void recordActivity({
    required String source,
    required String kind,
    required String summary,
  }) {
    _activityLog.insert(
      0,
      AgentActivityRecord(
        timestamp: DateTime.now(),
        source: source,
        kind: kind,
        summary: summary,
      ),
    );
    if (_activityLog.length > 100) {
      _activityLog.removeRange(100, _activityLog.length);
    }
  }
}
