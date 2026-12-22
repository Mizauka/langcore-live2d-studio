import 'dart:async';
import 'dart:io';
import 'dart:typed_data';
import 'dart:ui' as ui;

import 'package:flutter/rendering.dart';
import 'package:langrig_domain/langrig_domain.dart';
import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../models/studio_models.dart';
import '../services/langrig_bridge.dart';
import '../services/model_importer_service.dart';
import '../services/studio_control_server.dart';
import '../services/studio_prefs_store.dart';
import '../services/window_bridge.dart';

enum StudioShellMode {
  stage,
  workspace,
  agent;

  String get id => name;

  String label({required bool zh}) => switch (this) {
        StudioShellMode.stage => zh ? '舞台' : 'Stage',
        StudioShellMode.workspace => zh ? '工作台' : 'Workspace',
        StudioShellMode.agent => zh ? '智能体' : 'Agent',
      };
}

class StudioController extends ChangeNotifier implements StudioControlDelegate {
  StudioController({
    LangRigBridge? bridge,
    StudioPrefsStore? prefsStore,
    ModelImporterService? importer,
    this.controlPort = 17355,
    this.autoStartControlServer = true,
  })  : bridge = bridge ?? LangRigBridge(),
        prefsStore = prefsStore ?? StudioPrefsStore(),
        importer = importer ?? ModelImporterService(),
        theme = VlThemeController(
          defaultTheme: VlThemePreference.light,
          defaultPalette: 'monet',
          defaultMonetSeed: '#18B8A8',
          defaultMonetHarmony: MonetHarmonyMode.counterpoint,
        ),
        locale = VlLocaleController(defaultPreference: VlLocalePreference.zhCN),
        toast = VlToastController() {
    theme.onFetchSystemAccent = WindowBridge.getSystemAccentColor;
    theme.addListener(_onThemeChanged);
    toast.addListener(_onToastChanged);
    controlServer = StudioControlServer(
      delegate: this,
      preferredPort: controlPort,
    );
  }

  final LangRigBridge bridge;
  final StudioPrefsStore prefsStore;
  final ModelImporterService importer;
  final int controlPort;
  final bool autoStartControlServer;
  final VlThemeController theme;
  final VlLocaleController locale;
  final VlToastController toast;
  late final StudioControlServer controlServer;
  final GlobalKey uiBoundaryKey = GlobalKey();

  // Workbench & 3-Mode Shell state (Stage / Workspace+Agent / Agent)
  StudioShellMode shellMode = StudioShellMode.workspace;
  String activeLeftSection = 'expressions';
  String activeRightTab = 'physics';
  bool leftVisible = true;
  bool rightVisible = true;
  double leftWidth = 308;
  double rightWidth = 296;

  // Shared Pure-Dart Domain Services (ExtensionHost, AgentOrchestrator, V2 Document Session)
  final AgentOrchestrator agentOrchestrator = AgentOrchestrator();
  List<ExtensionPluginManifest> discoveredExtensions = const [];
  RigDocumentSession? activeV2Session;

  // Native GPU texture & status
  int? textureId;
  bool engineReady = false;
  EngineStatus engineStatus = const EngineStatus();
  VtsStatus vtsStatus = const VtsStatus();
  PerfTelemetry perf = const PerfTelemetry();
  final List<double> perfFpsHistory = <double>[];
  final List<double> perfCpuHistory = <double>[];
  final List<double> perfGpuHistory = <double>[];
  int surfaceWidth = 0;
  int surfaceHeight = 0;
  Map<String, dynamic> vramBreakdown = const {};
  Map<String, dynamic> skeletonStatus = const {};
  MotionStatus motionStatus = const MotionStatus();
  Map<String, dynamic> rigManifest = const {};
  List<ExpressionItem> modelExpressions = const [
    ExpressionItem(id: 'default', name: 'Default', nameZh: '默认'),
  ];
  List<MotionItem> modelMotions = const [];
  String semanticState = 'idle';
  String activeExpression = 'default';
  final Set<String> activeExpressions = <String>{};

  bool get hasSkeleton => skeletonStatus['hasSkeleton'] == true || skeletonStatus['present'] == true;
  bool get isMoc3Runtime => engineStatus.moc3RuntimeActive;

  Set<String> get _declaredModelParamIds {
    final raw = rigManifest['parameters'];
    if (raw is! List || raw.isEmpty) return const {};
    return {
      for (final item in raw)
        if (item is Map && item['id'] is String && (item['id'] as String).isNotEmpty)
          item['id'] as String,
    };
  }

  bool get hasEarControls {
    final ids = _declaredModelParamIds;
    if (ids.isEmpty) return false;
    return ids.contains('ParamEarL') ||
        ids.contains('ParamEarR') ||
        ids.contains('ParamEarLDroop') ||
        ids.contains('ParamEarRDroop');
  }

  bool get hasTailControls {
    final ids = _declaredModelParamIds;
    if (ids.isEmpty) return false;
    return ids.contains('ParamTailSide') ||
        ids.contains('ParamTailPos') ||
        ids.contains('ParamTailSway');
  }

  Map<String, double> createModelDefaultParamsMap() {
    final raw = rigManifest['parameters'];
    if (raw is List && raw.isNotEmpty) {
      final map = <String, double>{};
      for (final item in raw) {
        if (item is! Map) continue;
        final id = (item['id'] ?? '').toString();
        if (id.isEmpty) continue;
        final defV = (item['defaultValue'] as num?)?.toDouble() ?? 0.0;
        map[id] = defV;
      }
      if (map.isNotEmpty) return map;
    }
    return createDefaultParamsMap();
  }

  // Live editable state
  final Map<String, double> params = createDefaultParamsMap();
  List<PartItem> parts = const [];
  final PhysicsSettings physics = PhysicsSettings();
  final ViewSettings view = ViewSettings();
  final PostFxSettings postFx = PostFxSettings();
  final ObsSettings obs = ObsSettings();
  final VtsConfig vtsConfig = VtsConfig();
  final KinematicsSettings kinematics = KinematicsSettings();
  String vtsIpDraft = '';
  int vtsPortDraft = 21412;
  List<String> vtsRecentIps = const [];
  List<RecentModelEntry> recentModels = const [];
  bool importingModel = false;
  bool exportingModel = false;
  String importStatusText = '';
  ModelImportResult? lastImportResult;
  Timer? _prefsSaveDebounce;
  final Stopwatch _gazeStopwatch = Stopwatch()..start();
  int _lastGazeDispatchMs = -100;
  Timer? _gazeTrailingTimer;
  double _pendingGazeX = 0.0;
  double _pendingGazeY = 0.0;
  bool _hasPendingGaze = false;
  double _lastDispatchedGazeNx = 0.0;
  double _lastDispatchedGazeNy = 0.0;
  bool _hasDispatchedGaze = false;
  String _lastUiStatusDigest = '';

  // Native D3D11 Direct-Flip child HWND stage viewport state (0.0% Flutter Raster CPU!)
  final Set<String> _nativeStageSuspendReasons = <String>{};
  int _stageX = 0;
  int _stageY = 0;
  int _stageW = 0;
  int _stageH = 0;
  bool _stageDarkTheme = false;
  bool _stageRectReady = false;
  bool _lastSentStageVisible = false;
  int _lastSentStageX = -1;
  int _lastSentStageY = -1;
  int _lastSentStageW = -1;
  int _lastSentStageH = -1;
  bool _lastSentStageDark = false;

  bool get nativeStageSuspended => _nativeStageSuspendReasons.isNotEmpty;

  void _onThemeChanged() {
    if (engineReady) {
      unawaited(syncViewToEngine());
    }
  }

  void _onToastChanged() {
    if (toast.current != null) {
      unawaited(suspendNativeStage('toast'));
    } else {
      unawaited(resumeNativeStage('toast'));
    }
  }

  Future<void> suspendNativeStage(String reason) async {
    final added = _nativeStageSuspendReasons.add(reason);
    if (added) {
      await _syncNativeStageViewport(force: true);
    }
  }

  Future<void> resumeNativeStage(String reason) async {
    final removed = _nativeStageSuspendReasons.remove(reason);
    if (removed) {
      await _syncNativeStageViewport(force: true);
    }
  }

  Future<void> updateStageViewportRect({
    required int x,
    required int y,
    required int width,
    required int height,
    required bool darkTheme,
  }) async {
    if (!engineReady || width < 64 || height < 64) return;
    _stageX = x;
    _stageY = y;
    _stageW = width;
    _stageH = height;
    _stageDarkTheme = darkTheme;
    _stageRectReady = true;
    await _syncNativeStageViewport();
  }

  Future<void> _syncNativeStageViewport({bool force = false}) async {
    if (!engineReady || !_stageRectReady || _stageW < 64 || _stageH < 64) return;
    final bool wantVisible = _nativeStageSuspendReasons.isEmpty;
    if (!force &&
        wantVisible == _lastSentStageVisible &&
        _stageX == _lastSentStageX &&
        _stageY == _lastSentStageY &&
        _stageW == _lastSentStageW &&
        _stageH == _lastSentStageH &&
        _stageDarkTheme == _lastSentStageDark) {
      return;
    }
    _lastSentStageVisible = wantVisible;
    _lastSentStageX = _stageX;
    _lastSentStageY = _stageY;
    _lastSentStageW = _stageW;
    _lastSentStageH = _stageH;
    _lastSentStageDark = _stageDarkTheme;
    await bridge.setStageViewport(
      x: _stageX,
      y: _stageY,
      width: _stageW,
      height: _stageH,
      visible: wantVisible,
      darkTheme: _stageDarkTheme,
    );
  }

  String get obsBrowserSourceUrl => '${controlServer.baseUrl}/obs';

  // MCP / CLI request log
  final BoundedLogQueue<ControlLogEntry> _controlLogs = BoundedLogQueue(80);
  List<ControlLogEntry> get controlLogs => _controlLogs.items;

  bool get isZh => locale.locale == VlLocale.zhCN || locale.locale == VlLocale.zhTW;

  String tr(String zh, String en) => isZh ? zh : en;

  Future<void> initialize() async {
    bridge.attachListeners(
      onStatus: _handleNativeStatusEvent,
      onHotReload: (payload) {
        _handleNativeStatusEvent(payload);
        unawaited(refreshRigMetadata());
        toast.show(
          tr('已热重载 LangRig 模型配置', 'Hot-reloaded LangRig manifest'),
          tone: VlToastTone.success,
        );
      },
      onVtsHotkey: (hotkey) {
        final exprs = engineStatus.expressions;
        if (hotkey >= 1 && hotkey <= exprs.length) {
          unawaited(setExpressionById(exprs[hotkey - 1]));
        }
      },
    );

    await _loadPrefs();
    discoveredExtensions = importer.discoverAllExtensions();

    if (WindowBridge.isSupported) {
      WindowBridge.ensureInitialized();
      WindowBridge.onFilesDropped = (paths) {
        unawaited(handleDroppedFiles(paths));
      };
    }

    if (autoStartControlServer) {
      await controlServer.start();
    }

    final tid = await bridge.initTexture(width: 900, height: 1080);
    if (tid != null) {
      textureId = tid;
      engineReady = true;
      await syncViewToEngine();
      await bridge.setTargetFps(view.targetFps);
      await bridge.setPhysicsConfig(physics.toJson());
      await bridge.vtsSetConfig(vtsConfig.toJson());
      final status = await bridge.getStatus();
      _applyStatusMap(status);
      await refreshRigMetadata();
    }
    notifyListeners();
  }

  Future<void> _loadPrefs() async {
    final p = await prefsStore.load();
    vtsIpDraft = p.vtsIp;
    vtsPortDraft = p.vtsPort;
    vtsRecentIps = List<String>.from(p.vtsRecentIps);
    recentModels = List<RecentModelEntry>.from(p.recentModels);
    vtsConfig
      ..mirror = p.vtsMirror
      ..smoothing = p.vtsSmoothing
      ..headSensitivity = p.vtsHeadSensitivity
      ..eyeSensitivity = p.vtsEyeSensitivity
      ..mouthSensitivity = p.vtsMouthSensitivity;
    view.targetFps = p.targetFps;
    view.maxTextureSize = p.maxTextureSize;
    view.resourceProfile = p.resourceProfile;
    view.cpuPriority = p.cpuPriority;
    view.gpuPriority = p.gpuPriority;
    view.deformThreads = p.deformThreads;
    view.trackingOptTier = p.trackingOptTier;
    view.partialDeformTier = p.partialDeformTier;
    view.zeroSubmitSkip = p.zeroSubmitSkip;
    view.bakeCoMovingStacks = p.bakeCoMovingStacks;
    view.staticCacheTier = p.staticCacheTier;
    view.staticCacheEnabled = p.staticCacheTier > 0;
    view.renderScale = p.renderScale;
  }

  StudioPrefs _snapshotPrefs() => StudioPrefs(
        vtsIp: vtsIpDraft.trim(),
        vtsPort: vtsPortDraft.clamp(1, 65535),
        vtsRecentIps: List<String>.unmodifiable(vtsRecentIps),
        recentModels: List<RecentModelEntry>.unmodifiable(recentModels),
        vtsMirror: vtsConfig.mirror,
        vtsSmoothing: vtsConfig.smoothing,
        vtsHeadSensitivity: vtsConfig.headSensitivity,
        vtsEyeSensitivity: vtsConfig.eyeSensitivity,
        vtsMouthSensitivity: vtsConfig.mouthSensitivity,
        targetFps: view.targetFps,
        maxTextureSize: view.maxTextureSize,
        resourceProfile: view.resourceProfile,
        cpuPriority: view.cpuPriority,
        gpuPriority: view.gpuPriority,
        deformThreads: view.deformThreads,
        trackingOptTier: view.trackingOptTier,
        partialDeformTier: view.partialDeformTier,
        zeroSubmitSkip: view.zeroSubmitSkip,
        bakeCoMovingStacks: view.bakeCoMovingStacks,
        staticCacheTier: view.staticCacheTier,
        renderScale: view.renderScale,
      );

  Future<void> _savePrefsNow() async {
    _prefsSaveDebounce?.cancel();
    _prefsSaveDebounce = null;
    await prefsStore.save(_snapshotPrefs());
  }

  void _schedulePrefsSave() {
    _prefsSaveDebounce?.cancel();
    _prefsSaveDebounce = Timer(const Duration(milliseconds: 250), () {
      unawaited(prefsStore.save(_snapshotPrefs()));
    });
  }

  void rememberVtsDraft({String? ip, int? port}) {
    bool changed = false;
    if (ip != null) {
      final clean = ip.trim();
      if (clean != vtsIpDraft) {
        vtsIpDraft = clean;
        changed = true;
      }
    }
    if (port != null && port >= 1 && port <= 65535 && port != vtsPortDraft) {
      vtsPortDraft = port;
      changed = true;
    }
    if (changed) {
      _schedulePrefsSave();
    }
  }

  void _recordRecentVtsIp(String ip) {
    final clean = ip.trim();
    if (clean.isEmpty) return;
    final next = <String>[clean];
    for (final existing in vtsRecentIps) {
      if (existing != clean) {
        next.add(existing);
        if (next.length >= 5) break;
      }
    }
    vtsRecentIps = next;
  }

  Future<void> refreshRigMetadata({bool resetLiveState = false}) async {
    final rig = await bridge.getRigJson();
    if (rig.isEmpty) return;
    rigManifest = rig;
    kinematics.loadFromRigJson(rig);
    final rawParts = rig['parts'];
    if (rawParts is List) {
      parts = rawParts
          .whereType<Map<String, dynamic>>()
          .map(PartItem.fromJson)
          .toList(growable: false);
    }

    // Parse active model's REAL expressions dynamically (zero hardcoded QiTide fallback!)
    final rawExprs = rig['expressions'];
    if (rawExprs is List && rawExprs.isNotEmpty) {
      modelExpressions = rawExprs
          .whereType<Map>()
          .map((e) => ExpressionItem.fromJson(Map<String, dynamic>.from(e)))
          .where((e) => e.id.isNotEmpty)
          .toList(growable: false);
    } else if (engineStatus.expressions.isNotEmpty) {
      modelExpressions = engineStatus.expressions
          .map((id) => ExpressionItem(
                id: id,
                name: id == 'default' ? 'Default' : id,
                nameZh: id == 'default' ? '默认' : id,
              ))
          .toList(growable: false);
    } else {
      modelExpressions = const [
        ExpressionItem(id: 'default', name: 'Default', nameZh: '默认'),
      ];
    }

    // Parse active model's bundled .motion3.json clips dynamically
    final mocRt = rig['moc3Runtime'];
    final rawMotions = (mocRt is Map && mocRt['motions'] is List)
        ? mocRt['motions'] as List
        : (rig['motions'] is List ? rig['motions'] as List : null);
    if (rawMotions != null && rawMotions.isNotEmpty) {
      modelMotions = rawMotions
          .whereType<Map>()
          .map((e) => MotionItem.fromJson(Map<String, dynamic>.from(e)))
          .where((m) => m.id.isNotEmpty)
          .toList(growable: false);
    } else if (motionStatus.motions.isNotEmpty) {
      modelMotions = motionStatus.motions;
    } else {
      modelMotions = const [];
    }

    if (resetLiveState) {
      activeExpression = 'default';
      activeExpressions.clear();
      params
        ..clear()
        ..addAll(createModelDefaultParamsMap());
    }
    syncV2DocumentSession(engineStatus.modelPath);
    notifyListeners();
  }

  void _handleNativeStatusEvent(Map<String, dynamic> payload) {
    _applyStatusMap(payload);
    final eng = engineStatus;
    final bool perfPanelVisible = leftVisible && activeLeftSection == 'perf';
    final bool settingsVisible = leftVisible && activeLeftSection == 'settings';
    final bool trackingVisible = leftVisible && activeLeftSection == 'tracking';
    final bool exprPanelVisible = leftVisible && activeLeftSection == 'expressions';
    final vramLocal = (vramBreakdown['dxgiLocalUsageMB'] as num?)?.round() ?? 0;

    // Only include ticking telemetry (FPS / CPU / GPU / RAM / VRAM / sampling) in the UI rebuild
    // digest when the Performance / Settings / Tracking panel is actually open! On the normal main
    // view, idle status pushes trigger ZERO Flutter widget rebuilds & ZERO Raster frames.
    final digest =
        '${eng.modelLoaded}|${eng.modelName}|${eng.moc3RuntimeActive}|${eng.targetFps}|${eng.hotReloadCount}|'
        '${eng.partCount}|${eng.bakedStackCount}|${eng.expressions.join(",")}|'
        '${eng.activeExpression}|${eng.activeExpressions.join(",")}|'
        '${motionStatus.activeMotion}|${motionStatus.playing}|${motionStatus.paused}|${motionStatus.loop}|${motionStatus.motionCount}|'
        '${motionStatus.idleEnabled}|${motionStatus.idleMotion}|${motionStatus.idlePlaying}|'
        '${exprPanelVisible && motionStatus.playing ? (motionStatus.timeSec * 4).round() : ''}|'
        '${vtsStatus.connected}|${vtsStatus.receiving}|'
        '${obs.spoutActive}|${obs.cleanWindowOpen}|${obs.width}x${obs.height}|'
        '${postFx.active}|${postFx.preset}|${postFx.customShaderName}|'
        '${skeletonStatus['hasSkeleton']}|${skeletonStatus['activeSkin']}|${skeletonStatus['activeClip']}|${skeletonStatus['clipPlaying']}|'
        '${trackingVisible ? '${vtsStatus.pps}/${vtsStatus.parsedPps}/${vtsStatus.filterHz}' : ''}|'
        '${settingsVisible ? '${eng.staticCacheHitBands}/${eng.staticCacheSkippedDraws}/${eng.staticCacheSkippedDeforms}/$vramLocal' : ''}|'
        '${perfPanelVisible ? '${++_perfSampleSeq}/${perf.fps.round()}/${perf.presentedFps.round()}/${(perf.cpuPct * 10).round()}/${(perf.gpuUtilPct * 10).round()}' : ''}';
    if (digest != _lastUiStatusDigest) {
      _lastUiStatusDigest = digest;
      notifyListeners();
    }
  }

  int _perfSampleSeq = 0;

  void _pushHistorySample(List<double> buf, double value) {
    buf.add(value);
    if (buf.length > 40) {
      buf.removeAt(0);
    }
  }

  void _applyStatusMap(Map<String, dynamic> payload) {
    final topTargetFps = (payload['targetFps'] as num?)?.toInt();
    final topRenderMs = (payload['renderMs'] as num?)?.toDouble();
    final sw = (payload['surfaceWidth'] as num?)?.toInt();
    final sh = (payload['surfaceHeight'] as num?)?.toInt();
    if (sw != null && sw > 0) surfaceWidth = sw;
    if (sh != null && sh > 0) surfaceHeight = sh;
    if (payload['vram'] is Map) {
      vramBreakdown = Map<String, dynamic>.from(payload['vram'] as Map);
    }
    if (payload['perf'] is Map) {
      perf = PerfTelemetry.fromJson(
        Map<String, dynamic>.from(payload['perf'] as Map),
      );
      _pushHistorySample(perfFpsHistory, perf.presentedFps > 0 ? perf.presentedFps : perf.fps);
      _pushHistorySample(perfCpuHistory, perf.cpuPct);
      _pushHistorySample(perfGpuHistory, perf.gpuUtilPct);
    }
    if (topTargetFps != null) {
      view.targetFps = topTargetFps;
    }
    final eng = payload['engine'];
    if (eng is Map<String, dynamic>) {
      engineStatus = EngineStatus.fromJson(
        eng,
        targetFpsOverride: topTargetFps ?? view.targetFps,
        renderMsOverride: topRenderMs,
      );
    }
    final vts = payload['vts'];
    if (vts is Map<String, dynamic>) {
      vtsStatus = VtsStatus.fromJson(vts);
      if (vtsIpDraft.isEmpty && vtsStatus.iphoneIp.isNotEmpty) {
        vtsIpDraft = vtsStatus.iphoneIp;
      }
    }
    final obsMap = payload['obs'];
    if (obsMap is Map<String, dynamic>) {
      obs.applyNativeJson(obsMap);
    }
    final postFxMap = payload['postFx'];
    if (postFxMap is Map<String, dynamic>) {
      postFx.applyNativeJson(postFxMap);
    }
    final skMap = payload['skeleton'];
    if (skMap is Map<String, dynamic>) {
      skeletonStatus = Map<String, dynamic>.from(skMap);
    }
    final motionMap = payload['motion'];
    if (motionMap is Map) {
      motionStatus = MotionStatus.fromJson(Map<String, dynamic>.from(motionMap));
      if (motionStatus.motions.isNotEmpty) {
        modelMotions = motionStatus.motions;
      }
    }
    if (eng is Map<String, dynamic>) {
      activeExpression = engineStatus.activeExpression;
      activeExpressions
        ..clear()
        ..addAll(engineStatus.activeExpressions);
    }
  }

  // --- Workbench Layout Controls ---
  void selectLeftSection(String id) {
    if (activeLeftSection == id && leftVisible) {
      leftVisible = false;
    } else {
      activeLeftSection = id;
      leftVisible = true;
    }
    notifyListeners();
  }

  void toggleLeftPanel() {
    leftVisible = !leftVisible;
    notifyListeners();
  }

  void toggleRightPanel() {
    rightVisible = !rightVisible;
    notifyListeners();
  }

  void selectRightTab(String tab) {
    activeRightTab = tab;
    if (!rightVisible) rightVisible = true;
    notifyListeners();
  }

  void setLeftWidth(double w) {
    leftWidth = w.clamp(240.0, 480.0);
    notifyListeners();
  }

  void setRightWidth(double w) {
    rightWidth = w.clamp(240.0, 460.0);
    notifyListeners();
  }

  // --- Viewport & Camera ---
  Future<void> resizeViewport(int physicalWidth, int physicalHeight) async {
    if (!engineReady || physicalWidth < 64 || physicalHeight < 64) return;
    await bridge.resizeTexture(width: physicalWidth, height: physicalHeight);
  }

  Future<void> syncViewToEngine() async {
    final bg = theme.tokens.bgBase;
    final hex =
        '#${(bg.toARGB32() & 0xFFFFFF).toRadixString(16).padLeft(6, '0').toUpperCase()}';
    await bridge.setViewConfig(
      view.toEngineJson(valanceBgHex: hex, pureObsMode: obs.pureObsMode),
    );
  }

  void setBackdrop(BackdropMode mode) {
    view.backdrop = mode;
    unawaited(syncViewToEngine());
    notifyListeners();
  }

  void setZoom(double zoom) {
    view.zoom = zoom.clamp(0.45, 5.0);
    unawaited(syncViewToEngine());
    notifyListeners();
  }

  void panBy(double dxNorm, double dyNorm, {bool liveDrag = false}) {
    view.panX = (view.panX + dxNorm).clamp(-2.5, 2.5);
    view.panY = (view.panY + dyNorm).clamp(-2.5, 2.5);
    unawaited(syncViewToEngine());
    if (!liveDrag || (rightVisible && activeRightTab == 'view')) {
      notifyListeners();
    }
  }

  void finishStageDrag() {
    notifyListeners();
  }

  void setPanX(double x) {
    view.panX = x.clamp(-2.5, 2.5);
    unawaited(syncViewToEngine());
    notifyListeners();
  }

  void setPanY(double y) {
    view.panY = y.clamp(-2.5, 2.5);
    unawaited(syncViewToEngine());
    notifyListeners();
  }

  void resetCamera() {
    view.zoom = 1.02;
    view.panX = 0.0;
    view.panY = 0.0;
    unawaited(syncViewToEngine());
    notifyListeners();
  }

  void setWireframe(bool enabled) {
    view.showMeshWireframe = enabled;
    unawaited(syncViewToEngine());
    notifyListeners();
  }

  void setSkeletonOverlay(bool enabled) {
    view.showSkeletonOverlay = enabled;
    unawaited(syncViewToEngine());
    notifyListeners();
  }

  void setHead9AxisEnabled(bool enabled) {
    view.head9AxisEnabled = enabled;
    unawaited(syncViewToEngine());
    notifyListeners();
  }

  Future<void> setTargetFps(int fps) async {
    final clean = fps <= 0 ? 0 : fps.clamp(15, 360);
    view.targetFps = clean;
    notifyListeners();
    await bridge.setTargetFps(clean);
    await _savePrefsNow();
  }

  Future<void> setBakeCoMovingStacks(bool enabled) async {
    if (view.bakeCoMovingStacks == enabled) return;
    view.bakeCoMovingStacks = enabled;
    view.resourceProfile = 'custom';
    notifyListeners();
    await syncViewToEngine();
    final status = await bridge.getStatus();
    _applyStatusMap(status);
    await _savePrefsNow();
    notifyListeners();
  }

  Future<void> setStaticCacheEnabled(bool enabled) async {
    await setStaticCacheTier(enabled ? (view.staticCacheTier > 0 ? view.staticCacheTier : 1) : 0);
  }

  Future<void> setStaticCacheTier(int tier) async {
    final clean = tier.clamp(0, 2);
    if (view.staticCacheTier == clean && view.staticCacheEnabled == (clean > 0)) return;
    view.staticCacheTier = clean;
    view.staticCacheEnabled = clean > 0;
    view.resourceProfile = 'custom';
    notifyListeners();
    await syncViewToEngine();
    final status = await bridge.getStatus();
    _applyStatusMap(status);
    await _savePrefsNow();
    notifyListeners();
  }

  Future<void> setPartialDeformTier(int tier) async {
    final clean = tier.clamp(0, 2);
    if (view.partialDeformTier == clean) return;
    view.partialDeformTier = clean;
    view.resourceProfile = 'custom';
    notifyListeners();
    await syncViewToEngine();
    await _savePrefsNow();
  }

  Future<void> setTrackingOptTier(int tier) async {
    final clean = tier.clamp(0, 2);
    if (view.trackingOptTier == clean) return;
    view.trackingOptTier = clean;
    view.resourceProfile = 'custom';
    notifyListeners();
    await syncViewToEngine();
    await _savePrefsNow();
  }

  Future<void> setZeroSubmitSkip(bool enabled) async {
    if (view.zeroSubmitSkip == enabled) return;
    view.zeroSubmitSkip = enabled;
    view.resourceProfile = 'custom';
    notifyListeners();
    await syncViewToEngine();
    await _savePrefsNow();
  }

  Future<void> setCpuPriority(int tier) async {
    final clean = tier.clamp(0, 2);
    if (view.cpuPriority == clean) return;
    view.cpuPriority = clean;
    view.resourceProfile = 'custom';
    notifyListeners();
    await syncViewToEngine();
    await _savePrefsNow();
  }

  Future<void> setGpuPriority(int tier) async {
    final clean = tier.clamp(0, 2);
    if (view.gpuPriority == clean) return;
    view.gpuPriority = clean;
    view.resourceProfile = 'custom';
    notifyListeners();
    await syncViewToEngine();
    await _savePrefsNow();
  }

  Future<void> setDeformThreads(int threads) async {
    final clean = threads <= 0 ? 0 : threads.clamp(1, 8);
    if (view.deformThreads == clean) return;
    view.deformThreads = clean;
    view.resourceProfile = 'custom';
    notifyListeners();
    await syncViewToEngine();
    await _savePrefsNow();
  }

  Future<void> setRenderScale(double scale) async {
    final clean = double.parse(scale.clamp(0.5, 1.0).toStringAsFixed(2));
    if ((view.renderScale - clean).abs() < 0.005) return;
    view.renderScale = clean;
    view.resourceProfile = 'custom';
    notifyListeners();
    await syncViewToEngine();
    await _savePrefsNow();
  }

  String perfSubTab = 'monitor'; // monitor | tuning

  void setPerfSubTab(String tab) {
    if (perfSubTab == tab) return;
    perfSubTab = tab;
    notifyListeners();
  }

  Future<void> applyResourceProfile(String profile) async {
    view.applyResourceProfile(profile);
    notifyListeners();
    await bridge.setTargetFps(view.targetFps);
    await syncViewToEngine();
    final status = await bridge.getStatus();
    _applyStatusMap(status);
    await _savePrefsNow();
    final msg = switch (profile) {
      'low' => tr('已切换「低 · 游戏优先」：75% 缩放 + 温和 GPU(0) 兼顾游戏与流畅', 'Switched to Low / Game-Safe: 75% scale + gentle GPU(0)'),
      'high' => tr('已切换「高 · 直播防卡」：MMCSS + GPU(+3) + 全量 1:1 零跳过', 'Switched to High / Anti-Stutter: MMCSS + GPU(+3) + 1:1 zero-skip'),
      _ => tr('已切换「均衡推荐」：GPU(+1) 防游戏饿死 + 自适应局部刷新', 'Switched to Balanced: GPU(+1) anti-starve & adaptive partial deform'),
    };
    toast.show(msg, tone: VlToastTone.info);
    notifyListeners();
  }

  Future<void> setMaxTextureSize(int maxSize) async {
    final clean = maxSize <= 0 ? 0 : maxSize.clamp(256, 16384);
    if (view.maxTextureSize == clean) return;
    view.maxTextureSize = clean;
    notifyListeners();
    await syncViewToEngine();
    final status = await bridge.getStatus();
    _applyStatusMap(status);
    await _savePrefsNow();
    toast.show(
      clean == 0
          ? tr('贴图分辨率上限：原图（无缩放）', 'Max Texture Size: Native (Full)')
          : tr('贴图分辨率上限已设为 ${clean}px', 'Max Texture Size set to ${clean}px'),
      tone: VlToastTone.info,
    );
    notifyListeners();
  }

  Future<void> toggleSpout(bool enabled) async {
    obs.spoutEnabled = enabled;
    notifyListeners();
    final res = await bridge.setSpoutEnabled(
      enabled,
      senderName: obs.spoutSenderName,
    );
    if (res['obs'] is Map<String, dynamic>) {
      obs.applyNativeJson(res['obs'] as Map<String, dynamic>);
    } else {
      obs.spoutActive = enabled;
    }
    toast.show(
      obs.spoutActive
          ? tr('已开启 Spout2 推流 (${obs.spoutSenderName})',
              'Spout2 active (${obs.spoutSenderName})')
          : tr('已关闭 Spout2 推流', 'Spout2 stopped'),
      tone: obs.spoutActive ? VlToastTone.success : VlToastTone.info,
    );
    notifyListeners();
  }

  Future<void> toggleObsWindow(bool open) async {
    obs.cleanWindowOpen = open;
    notifyListeners();
    final res = open ? await bridge.openObsWindow() : await bridge.closeObsWindow();
    if (res['obs'] is Map<String, dynamic>) {
      obs.applyNativeJson(res['obs'] as Map<String, dynamic>);
    }
    toast.show(
      obs.cleanWindowOpen
          ? tr('已打开 OBS 独立纯净窗口 (${obs.width}×${obs.height})',
              'Opened OBS clean-feed window (${obs.width}x${obs.height})')
          : tr('已关闭 OBS 独立输出窗口', 'Closed OBS clean-feed window'),
      tone: obs.cleanWindowOpen ? VlToastTone.success : VlToastTone.info,
    );
    notifyListeners();
  }

  void togglePureObsMode([bool? enabled]) {
    final next = enabled ?? !obs.pureObsMode;
    if (obs.pureObsMode == next) return;
    obs.pureObsMode = next;
    unawaited(syncViewToEngine());
    if (next) {
      toast.show(
        tr('已进入 OBS 纯净模式，按 F11 或 Esc 恢复界面',
            'Pure OBS mode enabled — press F11 or Esc to restore UI'),
        tone: VlToastTone.info,
        duration: const Duration(milliseconds: 2200),
      );
    }
    notifyListeners();
  }

  void setGazeFollowCursor(bool enabled) {
    view.gazeFollowCursor = enabled;
    if (!enabled) {
      _gazeTrailingTimer?.cancel();
      _gazeTrailingTimer = null;
      _hasPendingGaze = false;
      _hasDispatchedGaze = false;
      unawaited(applyParamsPatch({
        'ParamEyeBallX': 0.0,
        'ParamEyeBallY': 0.0,
        'ParamAngleX': 0.0,
        'ParamAngleY': 0.0,
      }));
    }
    notifyListeners();
  }

  void _dispatchCursorGaze(double nx, double ny) {
    if (!view.gazeFollowCursor || vtsStatus.receiving) return;
    final gx = nx.clamp(-1.0, 1.0);
    final gy = ny.clamp(-1.0, 1.0);
    if (_hasDispatchedGaze &&
        (gx - _lastDispatchedGazeNx).abs() + (gy - _lastDispatchedGazeNy).abs() < 0.004) {
      return;
    }
    _lastGazeDispatchMs = _gazeStopwatch.elapsedMilliseconds;
    _lastDispatchedGazeNx = gx;
    _lastDispatchedGazeNy = gy;
    _hasDispatchedGaze = true;
    final double ex = gx * 0.85;
    final double ey = gy * 0.72;
    final double ax = gx * 14.0;
    final double ay = gy * 10.0;
    params['ParamEyeBallX'] = ex;
    params['ParamEyeBallY'] = ey;
    params['ParamAngleX'] = ax;
    params['ParamAngleY'] = ay;
    unawaited(bridge.setGazeParams(
      angleX: ax,
      angleY: ay,
      eyeBallX: ex,
      eyeBallY: ey,
    ));
  }

  void updateCursorGaze(double nx, double ny) {
    if (!view.gazeFollowCursor || vtsStatus.receiving) return;
    final gx = nx.clamp(-1.0, 1.0);
    final gy = ny.clamp(-1.0, 1.0);
    final int tier = view.trackingOptTier;
    // Respect trackingOptTier: 0=off (60Hz zero deadband), 1=balanced (30Hz), 2=eco (20Hz wider deadband)
    final double deadband = tier == 0 ? 0.0 : (tier == 2 ? 0.009 : 0.004);
    if (deadband > 0.0 &&
        _hasDispatchedGaze &&
        (gx - _lastDispatchedGazeNx).abs() + (gy - _lastDispatchedGazeNy).abs() < deadband) {
      return;
    }
    final int minIntervalMs = tier == 0 ? 16 : (tier == 2 ? 50 : 33);
    final int nowMs = _gazeStopwatch.elapsedMilliseconds;
    final int elapsed = nowMs - _lastGazeDispatchMs;
    if (elapsed >= minIntervalMs) {
      _gazeTrailingTimer?.cancel();
      _gazeTrailingTimer = null;
      _hasPendingGaze = false;
      _dispatchCursorGaze(gx, gy);
      return;
    }
    _pendingGazeX = gx;
    _pendingGazeY = gy;
    _hasPendingGaze = true;
    _gazeTrailingTimer ??= Timer(Duration(milliseconds: minIntervalMs - elapsed), () {
      _gazeTrailingTimer = null;
      if (_hasPendingGaze) {
        _hasPendingGaze = false;
        _dispatchCursorGaze(_pendingGazeX, _pendingGazeY);
      }
    });
  }

  // --- Model / Rig Operations & Multi-Format Importer ---
  Future<void> _recordRecentModel({
    required String name,
    required String rigPath,
    String sourceFormat = 'langrig',
    String sourcePath = '',
    String psdPath = '',
  }) async {
    final cleanPath = rigPath.trim();
    if (cleanPath.isEmpty) return;
    final cleanName = name.trim().isNotEmpty ? name.trim() : deriveDisplayName(cleanPath);
    final updated = <RecentModelEntry>[
      RecentModelEntry(
        name: cleanName,
        rigPath: cleanPath,
        sourceFormat: sourceFormat,
        sourcePath: sourcePath,
        psdPath: psdPath,
      ),
      ...recentModels.where(
        (e) => e.rigPath.toLowerCase() != cleanPath.toLowerCase(),
      ),
    ];
    if (updated.length > 12) updated.removeRange(12, updated.length);
    recentModels = updated;
    await _savePrefsNow();
  }

  Future<void> removeRecentModel(String rigPath) async {
    recentModels = recentModels
        .where((e) => e.rigPath.toLowerCase() != rigPath.toLowerCase())
        .toList();
    notifyListeners();
    await _savePrefsNow();
  }

  Future<String?> pickModelFile({String? title}) async {
    final res = await bridge.pickModelFile(title: title);
    if (res['ok'] == true && res['path'] is String) {
      final p = (res['path'] as String).trim();
      if (p.isNotEmpty) return p;
    }
    return null;
  }

  Future<String?> pickDirectory({String? title}) async {
    final res = await bridge.pickDirectory(title: title);
    if (res['ok'] == true && res['path'] is String) {
      final p = (res['path'] as String).trim();
      if (p.isNotEmpty) return p;
    }
    return null;
  }

  Future<void> openPathInExplorer(String targetPath) async {
    if (targetPath.trim().isEmpty) return;
    await bridge.openInExplorer(targetPath);
  }

  Future<void> handleDroppedFiles(List<String> paths) async {
    if (paths.isEmpty) return;
    // Prefer .l2rig.json, .model3.json, .moc3, Spine .json, .atlas, or .psd
    String? chosen;
    for (final p in paths) {
      final fmt = detectModelFormat(p);
      if (fmt != ModelSourceFormat.unknown) {
        chosen = p;
        break;
      }
    }
    if (chosen == null) {
      toast.show(
        tr(
          '不支持拖入的文件格式（支持 .l2rig.json / .inx / .inp / .moc3 / Spine .json / .atlas / .psd）',
          'Unsupported dropped file (supports .l2rig.json / .inx / .inp / .moc3 / Spine / .psd)',
        ),
        tone: VlToastTone.warning,
      );
      return;
    }
    await openOrImportFile(chosen);
  }

  Future<Map<String, dynamic>> openOrImportFile(
    String filePath, {
    String? outDir,
    String? id,
    String? name,
    int height = 1328,
    bool nativeCanvas = false,
    bool includeHidden = false,
    String backend = 'auto',
    String? cubismCorePath,
    String? atlasPath,
    String? imagesDir,
    bool loadAfterImport = true,
  }) async {
    final fmt = detectModelFormat(filePath);
    if (fmt == ModelSourceFormat.langRig) {
      final res = await _loadLangRigFileDirect(filePath);
      if (res['ok'] == true) {
        await _recordRecentModel(
          name: engineStatus.modelName,
          rigPath: filePath,
          sourceFormat: 'langrig',
          psdPath: engineStatus.sourcePsd,
        );
        toast.show(
          tr('已加载模型：${engineStatus.modelName}', 'Loaded: ${engineStatus.modelName}'),
          tone: VlToastTone.success,
        );
      } else {
        toast.show(
          tr('模型加载失败：${res['error']}', 'Load failed: ${res['error']}'),
          tone: VlToastTone.error,
        );
      }
      notifyListeners();
      return res;
    }

    if (fmt == ModelSourceFormat.unknown) {
      final err = tr(
        '不支持的文件格式：$filePath（支持 .l2rig.json / .inx / .inp / .moc3 / Spine .json / .atlas / .psd）',
        'Unsupported format: $filePath',
      );
      toast.show(err, tone: VlToastTone.error);
      return {'ok': false, 'error': err};
    }

    if (importingModel) {
      return {'ok': false, 'error': 'IMPORT_IN_PROGRESS'};
    }

    importingModel = true;
    final fmtLabel = fmt.label(zh: isZh);
    importStatusText = tr('正在导入 $fmtLabel…', 'Importing $fmtLabel…');
    notifyListeners();
    toast.show(
      importStatusText,
      tone: VlToastTone.info,
      duration: const Duration(milliseconds: 2800),
    );

    try {
      final result = await importer.importModel(
        ModelImportRequest(
          inputPath: filePath,
          outDir: outDir,
          id: id,
          name: name,
          height: height,
          nativeCanvas: nativeCanvas,
          includeHidden: includeHidden,
          backend: backend,
          cubismCorePath: cubismCorePath,
          atlasPath: atlasPath,
          imagesDir: imagesDir,
        ),
      );
      lastImportResult = result;
      if (!result.ok) {
        toast.show(
          tr('导入失败：${result.error}', 'Import failed: ${result.error}'),
          tone: VlToastTone.error,
          duration: const Duration(milliseconds: 4500),
        );
        return result.toJson();
      }

      Map<String, dynamic>? loadRes;
      if (loadAfterImport) {
        loadRes = await _loadLangRigFileDirect(result.rigPath);
        if (loadRes['ok'] != true) {
          toast.show(
            tr('导入成功但加载失败：${loadRes['error']}', 'Imported but load failed: ${loadRes['error']}'),
            tone: VlToastTone.error,
          );
          return {
            ...result.toJson(),
            'loaded': false,
            'loadError': loadRes['error'],
          };
        }
      }

      await _recordRecentModel(
        name: result.modelName.isNotEmpty ? result.modelName : engineStatus.modelName,
        rigPath: result.rigPath,
        sourceFormat: result.format.id,
        sourcePath: filePath,
        psdPath: result.psdPath,
      );

      final partCnt = result.summary['finalLangRigParts'] ?? engineStatus.partCount;
      final folderCnt = result.summary['psdFolderGroups'];
      final extra = folderCnt is num && folderCnt > 0
          ? tr(' · $folderCnt 个 PSD 图层组', ' · $folderCnt PSD folders')
          : '';
      toast.show(
        tr(
          '已导入并加载 ${result.modelName}（$partCnt 部件$extra）',
          'Imported & loaded ${result.modelName} ($partCnt parts$extra)',
        ),
        tone: VlToastTone.success,
        duration: const Duration(milliseconds: 3800),
      );

      return {
        ...result.toJson(),
        'loaded': loadAfterImport,
        if (loadRes != null && loadRes['status'] != null) 'status': loadRes['status'],
      };
    } finally {
      importingModel = false;
      importStatusText = '';
      notifyListeners();
    }
  }

  Future<Map<String, dynamic>> _loadLangRigFileDirect(String path) async {
    final res = await bridge.loadModel(path);
    if (res['ok'] == true) {
      if (res['status'] is Map<String, dynamic>) {
        _applyStatusMap(res['status'] as Map<String, dynamic>);
      }
      await refreshRigMetadata(resetLiveState: true);
    }
    notifyListeners();
    return res;
  }

  Future<void> openModelDialog() async {
    final pickedPath = await pickModelFile(
      title: tr(
        '打开或导入模型 (.l2rig.json / .inx / .inp / .moc3 / Spine / .psd)',
        'Open or Import Model (.l2rig.json / .inx / .inp / .moc3 / Spine / .psd)',
      ),
    );
    if (pickedPath == null) return;
    await openOrImportFile(pickedPath);
  }

  Future<void> captureSnapshotToTemp() async {
    final res = await renderPosePng({'transparent': view.backdrop == BackdropMode.transparent});
    if (res['ok'] == true) {
      toast.show(
        tr('已渲染 D3D11 快照：${res['path']}', 'Saved D3D11 snapshot: ${res['path']}'),
        tone: VlToastTone.success,
        duration: const Duration(milliseconds: 3500),
      );
    } else {
      toast.show(
        tr('快照渲染失败：${res['error']}', 'Snapshot failed: ${res['error']}'),
        tone: VlToastTone.error,
      );
    }
  }

  // --- Parameters, Expressions, Ears & Tail ---
  Future<void> setParam(String id, double value) async {
    params[id] = value;
    notifyListeners();
    await bridge.setParams({id: value});
  }

  Future<void> resetAllParams() async {
    _hasDispatchedGaze = false;
    final defaults = createModelDefaultParamsMap();
    params
      ..clear()
      ..addAll(defaults);
    activeExpression = 'default';
    activeExpressions.clear();
    notifyListeners();
    await bridge.setExpression('default');
    await bridge.setParams(defaults, resetOthers: true);
  }

  Future<void> resetParamGroup(String group) async {
    final patch = <String, double>{};
    final defaults = createModelDefaultParamsMap();
    final rawParams = rigManifest['parameters'];
    if (rawParams is List && rawParams.isNotEmpty) {
      for (final item in rawParams) {
        if (item is! Map) continue;
        final id = (item['id'] ?? '').toString();
        final g = (item['group'] ?? 'custom').toString();
        if (id.isNotEmpty && (group == 'all' || g == group)) {
          final defV = defaults[id] ?? 0.0;
          params[id] = defV;
          patch[id] = defV;
        }
      }
    } else {
      for (final s in kStudioParamSpecs) {
        if (s.group == group) {
          params[s.id] = s.defaultValue;
          patch[s.id] = s.defaultValue;
        }
      }
    }
    notifyListeners();
    if (patch.isNotEmpty) {
      await bridge.setParams(patch);
    }
  }

  // --- Parts ---
  Future<void> setPartVisibility(String id, bool visible) async {
    for (final p in parts) {
      if (p.id == id) {
        p.visible = visible;
        break;
      }
    }
    notifyListeners();
    await bridge.setParts({
      id: {'visible': visible},
    });
  }

  Future<void> setPartOpacity(String id, double opacity) async {
    for (final p in parts) {
      if (p.id == id) {
        p.opacity = opacity;
        break;
      }
    }
    notifyListeners();
    await bridge.setParts({
      id: {'opacity': opacity},
    });
  }

  Future<void> setPartBlendMode(String id, String blendMode) async {
    for (final p in parts) {
      if (p.id == id) {
        p.blendMode = blendMode;
        break;
      }
    }
    notifyListeners();
    await bridge.setParts({
      id: {'blendMode': blendMode},
    });
  }

  // --- Kinematics live patch ---
  Future<void> updateKinematicKnob(
    String dotPath,
    Object value, {
    bool save = false,
  }) async {
    switch (dotPath) {
      case 'kinematics.neck.rollFollow':
        kinematics.neckRollFollow = (value as num).toDouble();
      case 'kinematics.neck.overTabRoll':
        kinematics.neckOverTabRoll = (value as num).toDouble();
      case 'kinematics.neck.followX':
        kinematics.neckFollowX = (value as num).toDouble();
      case 'kinematics.neck.uprightOnBodyRoll':
        kinematics.neckUprightOnBodyRoll = (value as num).toDouble();
      case 'kinematics.neck.pitchLengthScale':
        kinematics.neckPitchLengthScale = (value as num).toDouble();
      case 'kinematics.neck.collarPinned':
        kinematics.neckCollarPinned = value == true;
      case 'kinematics.head.rollScale':
        kinematics.headRollScale = (value as num).toDouble();
      case 'kinematics.head.noseProfileShadow':
        kinematics.headNoseProfileShadow = value == true;
      case 'kinematics.head.faceTurnPlaneShade':
        kinematics.headFaceTurnPlaneShade = value == true;
      case 'kinematics.hair.backGravityRelax':
        kinematics.hairBackGravityRelax = (value as num).toDouble();
      case 'kinematics.hair.sideGravityRelax':
        kinematics.hairSideGravityRelax = (value as num).toDouble();
      case 'kinematics.hair.chestDarkConstantWidth':
        kinematics.hairChestDarkConstantWidth = value == true;
      case 'kinematics.mouth.tongueOutMinOpen':
        kinematics.mouthTongueOutMinOpen = (value as num).toDouble();
      case 'kinematics.mouth.noTeeth':
        kinematics.mouthNoTeeth = value == true;
      case 'kinematics.eyes.overBangsLashAlpha':
        kinematics.eyesOverBangsLashAlpha = (value as num).toDouble();
      case 'kinematics.eyes.overBangsBrowAlpha':
        kinematics.eyesOverBangsBrowAlpha = (value as num).toDouble();
    }
    notifyListeners();
    await patchRigDotPath(dotPath, value, save: save);
  }

  // --- VTS ---
  Future<void> connectVts(String ip, int port) async {
    vtsIpDraft = ip.trim();
    vtsPortDraft = port.clamp(1, 65535);
    _recordRecentVtsIp(vtsIpDraft);
    await _savePrefsNow();
    final res = await bridge.vtsConnect(vtsIpDraft, vtsPortDraft);
    if (res['vts'] is Map<String, dynamic>) {
      vtsStatus = VtsStatus.fromJson(res['vts'] as Map<String, dynamic>);
    }
    if (res['ok'] == true) {
      toast.show(
        tr('已连接 VTS iPhone ($vtsIpDraft:$vtsPortDraft) 并记住该地址',
            'Connected & saved VTS ($vtsIpDraft:$vtsPortDraft)'),
        tone: VlToastTone.success,
      );
    } else {
      toast.show(
        tr('VTS 连接失败：${res['error']}', 'VTS connect failed: ${res['error']}'),
        tone: VlToastTone.error,
      );
    }
    notifyListeners();
  }

  Future<void> disconnectVts() async {
    final res = await bridge.vtsDisconnect();
    if (res['vts'] is Map<String, dynamic>) {
      vtsStatus = VtsStatus.fromJson(res['vts'] as Map<String, dynamic>);
    }
    toast.show(tr('已断开 VTS 面捕', 'Disconnected VTS'), tone: VlToastTone.info);
    notifyListeners();
  }

  Future<void> calibrateVts() async {
    await bridge.vtsCalibrate();
    toast.show(tr('已校准 VTS 中性姿态', 'Calibrated VTS neutral pose'),
        tone: VlToastTone.success);
  }

  Future<void> updateVtsConfig() async {
    await bridge.vtsSetConfig(vtsConfig.toJson());
    _schedulePrefsSave();
    notifyListeners();
  }

  Future<void> toggleControlServer() async {
    if (controlServer.isRunning) {
      await controlServer.stop();
      toast.show(tr('已停止 MCP/CLI 本地控制服务', 'Stopped MCP/CLI control server'));
    } else {
      final ok = await controlServer.start();
      toast.show(
        ok
            ? tr('已启动 MCP/CLI 控制服务 (${controlServer.baseUrl})',
                'Started control server (${controlServer.baseUrl})')
            : tr('控制服务启动失败：${controlServer.lastError}',
                'Control server failed: ${controlServer.lastError}'),
        tone: ok ? VlToastTone.success : VlToastTone.error,
      );
    }
    notifyListeners();
  }

  void clearControlLogs() {
    _controlLogs.clear();
    notifyListeners();
  }

  // --- StudioControlDelegate Implementation (MCP & CLI API) ---
  @override
  Map<String, dynamic> getControlStatusSnapshot() {
    final propIds = parts
        .where((p) => p.group == 'prop' || p.group == 'accessory')
        .map((p) => p.id)
        .toList();
    return {
      'studio': 'QiTide Flutter Studio (Valance UI + C++20 D3D11)',
      'engineReady': engineReady,
      'shellMode': shellMode.id,
      'extensionCount': discoveredExtensions.length,
      'v2SessionOpen': activeV2Session != null,
      'semanticState': semanticState,
      'activeExpression': activeExpression,
      'engine': engineStatus.toJson(),
      'surfaceWidth': surfaceWidth,
      'surfaceHeight': surfaceHeight,
      'vram': vramBreakdown,
      'perf': perf.toJson(),
      'vts': vtsStatus.toJson(),
      'view': view.toStatusJson(),
      'postFx': postFx.toStatusJson(),
      'skeleton': skeletonStatus,
      'motion': motionStatus.toJson(),
      'obs': obs.toStatusJson(browserSourceUrl: obsBrowserSourceUrl),
      'physics': physics.toJson(),
      'capabilities': {
        'characterId': (rigManifest['meta'] is Map && rigManifest['meta']['id'] is String)
            ? rigManifest['meta']['id']
            : engineStatus.modelName,
        'expressions': engineStatus.expressions,
        'motions': modelMotions.map((m) => m.id).toList(growable: false),
        'props': propIds,
        'partCount': parts.length,
        'parameterCount': engineStatus.parameterCount,
        'nativeD3D11': true,
        'langRigV1': true,
        'langRigV2': true,
        'threeModeShell': true,
        'unifiedPluginHost': true,
        'spineSkeleton': true,
        'postFx': true,
        'customHlslShaders': true,
        'layerBlendModes': true,
        'spout2': true,
        'obsCleanWindow': true,
        'obsBrowserSource': true,
      },
    };
  }

  @override
  Future<Map<String, dynamic>> getRigManifest() => bridge.getRigJson();

  @override
  Future<Map<String, dynamic>> patchRigDotPath(
    String path,
    Object? value, {
    bool save = false,
  }) async {
    final res = await bridge.patchRig(path: path, value: value, save: save);
    if (res['ok'] == true) {
      if (res['status'] is Map<String, dynamic>) {
        _applyStatusMap(res['status'] as Map<String, dynamic>);
      }
      await refreshRigMetadata();
    }
    notifyListeners();
    return res;
  }

  @override
  Future<Map<String, dynamic>> reloadRig() async {
    final res = await bridge.reloadModel();
    if (res['ok'] == true) {
      if (res['status'] is Map<String, dynamic>) {
        _applyStatusMap(res['status'] as Map<String, dynamic>);
      }
      await refreshRigMetadata();
      toast.show(tr('已重新加载模型', 'Reloaded LangRig model'),
          tone: VlToastTone.success);
    }
    notifyListeners();
    return res;
  }

  Future<Map<String, dynamic>> rebuildPartsCache() async {
    final res = await bridge.rebuildPartsCache();
    if (res['ok'] == true) {
      if (res['status'] is Map<String, dynamic>) {
        _applyStatusMap(res['status'] as Map<String, dynamic>);
      }
      await refreshRigMetadata();
      toast.show(
        tr('已从源 PSD 重新解包部件缓存', 'Rebuilt parts cache from source PSD'),
        tone: VlToastTone.success,
      );
    } else {
      toast.show(
        tr('重新解包失败：${res['error']}', 'Rebuild cache failed: ${res['error']}'),
        tone: VlToastTone.error,
      );
    }
    notifyListeners();
    return res;
  }

  @override
  Future<Map<String, dynamic>> loadRigPath(String path) async {
    final fmt = detectModelFormat(path);
    if (fmt != ModelSourceFormat.langRig && fmt != ModelSourceFormat.unknown) {
      return openOrImportFile(path, loadAfterImport: true);
    }
    final res = await _loadLangRigFileDirect(path);
    if (res['ok'] == true) {
      await _recordRecentModel(
        name: engineStatus.modelName,
        rigPath: path,
        sourceFormat: 'langrig',
        psdPath: engineStatus.sourcePsd,
      );
    }
    return res;
  }

  @override
  Future<Map<String, dynamic>> importExternalModel(Map<String, dynamic> body) async {
    final rawPath = (body['path'] ?? body['inputPath'] ?? '').toString().trim();
    if (rawPath.isEmpty) {
      return {'ok': false, 'error': 'MISSING_PATH'};
    }
    return openOrImportFile(
      rawPath,
      outDir: body['outDir']?.toString(),
      id: body['id']?.toString(),
      name: body['name']?.toString(),
      height: (body['height'] as num?)?.toInt() ?? 1328,
      nativeCanvas: body['nativeCanvas'] == true,
      includeHidden: body['includeHidden'] == true,
      backend: (body['backend'] ?? 'auto').toString(),
      cubismCorePath: body['cubismCorePath']?.toString(),
      atlasPath: body['atlasPath']?.toString(),
      imagesDir: body['imagesDir']?.toString(),
      loadAfterImport: body['load'] != false,
    );
  }

  Future<void> openInExplorer(String targetPath) async {
    await bridge.openInExplorer(targetPath);
  }

  @override
  Future<Map<String, dynamic>> exportToL2Rig(Map<String, dynamic> body) async {
    if (exportingModel) {
      return {'ok': false, 'error': 'EXPORT_ALREADY_IN_PROGRESS'};
    }
    final modelPath = engineStatus.modelPath.trim();
    if (modelPath.isEmpty || !File(modelPath).existsSync()) {
      return {'ok': false, 'error': 'NO_ACTIVE_LANGRIG_MODEL'};
    }
    final meta = rigManifest['meta'];
    final defaultId = (meta is Map && meta['id'] is String && (meta['id'] as String).isNotEmpty)
        ? meta['id'] as String
        : deriveCleanModelId(modelPath);
    final asDir = body['asDirectory'] == true;
    final rawOut = (body['outPath'] ?? body['outDir'] ?? body['out'] ?? '').toString().trim();
    final String outPath;
    if (rawOut.isNotEmpty) {
      if (!asDir && !rawOut.toLowerCase().endsWith('.l2rig') && Directory(rawOut).existsSync()) {
        outPath = '$rawOut${Platform.pathSeparator}$defaultId.l2rig';
      } else {
        outPath = rawOut;
      }
    } else {
      final exportRoot =
          '${Directory(ModelImporterService.resolveDefaultImportRoot()).parent.path}${Platform.pathSeparator}exported_l2rig';
      outPath = asDir
          ? '$exportRoot${Platform.pathSeparator}$defaultId'
          : '$exportRoot${Platform.pathSeparator}$defaultId.l2rig';
    }

    exportingModel = true;
    notifyListeners();
    try {
      final res = await importer.exportL2RigPackage(
        inputPath: modelPath,
        outPath: outPath,
        asDirectory: asDir,
      );
      if (res['ok'] == true) {
        toast.show(
          tr('已打包 LangRig v2：${res['outPath'] ?? outPath}',
              'Packaged LangRig v2: ${res['outPath'] ?? outPath}'),
          tone: VlToastTone.success,
        );
      } else {
        toast.show(
          tr('打包 LangRig v2 失败：${res['error'] ?? ''}',
              'LangRig v2 packaging failed: ${res['error'] ?? ''}'),
          tone: VlToastTone.error,
        );
      }
      return res;
    } finally {
      exportingModel = false;
      notifyListeners();
    }
  }

  List<ExternalExporterPlugin> discoverExternalExporters() {
    return importer.discoverExternalExporters();
  }

  void setShellMode(StudioShellMode next) {
    if (shellMode == next) return;
    shellMode = next;
    if (next == StudioShellMode.workspace) {
      refreshExtensions();
    } else if (next == StudioShellMode.agent) {
      refreshExtensions();
    }
    notifyListeners();
  }

  void refreshExtensions() {
    discoveredExtensions = importer.discoverAllExtensions();
    notifyListeners();
  }

  void syncV2DocumentSession(String modelPath) {
    final trimmed = modelPath.trim();
    if (trimmed.isEmpty) {
      activeV2Session = null;
      return;
    }
    try {
      final lower = trimmed.toLowerCase();
      if (lower.endsWith('.l2rig') ||
          lower.endsWith('manifest.json') ||
          FileSystemEntity.isDirectorySync(trimmed)) {
        activeV2Session = RigDocumentSession.open(trimmed);
      } else {
        activeV2Session = null;
      }
    } catch (_) {
      activeV2Session = null;
    }
  }

  Future<void> triggerAgentEvent(String eventType) async {
    final matches = agentOrchestrator.matchEvent(eventType);
    if (matches.isEmpty) {
      toast.show(
        tr('没有启用的触发规则匹配事件：$eventType', 'No active trigger matched: $eventType'),
        tone: VlToastTone.info,
      );
      return;
    }
    for (final rule in matches) {
      agentOrchestrator.recordActivity(
        source: 'trigger',
        kind: 'perform',
        summary: 'Fired rule "${rule.id}" ($eventType)',
      );
      if (rule.expression != null && rule.expression!.isNotEmpty) {
        await setExpressionById(rule.expression!);
      }
      if (rule.speechTemplate.isNotEmpty) {
        await simulateAgentSpeech(rule.speechTemplate, expression: rule.expression);
      }
    }
    notifyListeners();
  }

  Future<void> simulateAgentSpeech(String text, {String? expression}) async {
    final clean = text.trim();
    if (clean.isEmpty && (expression == null || expression.isEmpty)) return;
    agentOrchestrator.setSemanticState(clean.isNotEmpty ? 'speaking' : 'working', source: 'workspace');
    semanticState = agentOrchestrator.semanticState;
    if (expression != null && expression.isNotEmpty) {
      await setExpressionById(expression);
    }
    // Brief local lip-sync animation pulse when triggered directly in UI
    if (clean.isNotEmpty) {
      unawaited(Future<void>(() async {
        for (int i = 0; i < 10; i++) {
          final amp = (i % 2 == 0) ? 0.72 : 0.24;
          await applyParamsPatch({'ParamMouthOpenY': amp, 'ParamMouthForm': 0.3});
          await Future<void>.delayed(const Duration(milliseconds: 110));
        }
        await applyParamsPatch({'ParamMouthOpenY': 0.0});
        agentOrchestrator.setSemanticState('idle', source: 'workspace');
        semanticState = 'idle';
        notifyListeners();
      }));
    }
    notifyListeners();
  }

  Future<void> undoV2Edit() async {
    final sess = activeV2Session;
    if (sess == null || !sess.canUndo) return;
    final tx = sess.undo();
    if (tx != null) {
      agentOrchestrator.recordActivity(
        source: 'workspace',
        kind: 'undo',
        summary: 'Undo: ${tx.label}',
      );
      toast.show(tr('已撤销：${tx.label}', 'Undone: ${tx.label}'), tone: VlToastTone.info);
      notifyListeners();
    }
  }

  Future<void> redoV2Edit() async {
    final sess = activeV2Session;
    if (sess == null || !sess.canRedo) return;
    final tx = sess.redo();
    if (tx != null) {
      agentOrchestrator.recordActivity(
        source: 'workspace',
        kind: 'undo',
        summary: 'Redo: ${tx.label}',
      );
      toast.show(tr('已重做：${tx.label}', 'Redone: ${tx.label}'), tone: VlToastTone.info);
      notifyListeners();
    }
  }

  Future<void> approveAgentProposal(String proposalId) async {
    final sess = activeV2Session;
    if (sess == null) return;
    final tx = sess.approveProposal(proposalId);
    if (tx != null) {
      agentOrchestrator.recordActivity(
        source: 'agent',
        kind: 'proposal',
        summary: 'Approved proposal: ${tx.label}',
      );
      toast.show(tr('已采纳 Agent 修改：${tx.label}', 'Approved Agent edit: ${tx.label}'), tone: VlToastTone.success);
      notifyListeners();
    }
  }

  void rejectAgentProposal(String proposalId) {
    final sess = activeV2Session;
    if (sess == null) return;
    if (sess.rejectProposal(proposalId)) {
      agentOrchestrator.recordActivity(
        source: 'workspace',
        kind: 'proposal',
        summary: 'Rejected proposal $proposalId',
      );
      notifyListeners();
    }
  }

  void toggleAgentTrigger(String id, bool enabled) {
    agentOrchestrator.toggleTrigger(id, enabled);
    notifyListeners();
  }

  @override
  Future<List<Map<String, dynamic>>> listExternalExporters() async {
    return importer.discoverExternalExporters().map((e) => e.toJson()).toList();
  }

  @override
  Future<Map<String, dynamic>> exportToExternal(Map<String, dynamic> body) async {
    if (exportingModel) {
      return {'ok': false, 'error': 'EXPORT_ALREADY_IN_PROGRESS'};
    }
    final pluginId = (body['pluginId'] ?? body['plugin'] ?? '').toString().trim();
    if (pluginId.isEmpty) {
      return {'ok': false, 'error': 'MISSING_PLUGIN_ID'};
    }
    final modelPath = (body['inputPath']?.toString().trim().isNotEmpty == true)
        ? body['inputPath'].toString().trim()
        : engineStatus.modelPath.trim();
    if (modelPath.isEmpty || !File(modelPath).existsSync()) {
      return {'ok': false, 'error': 'NO_ACTIVE_LANGRIG_MODEL'};
    }

    final meta = rigManifest['meta'];
    final defaultId = (meta is Map && meta['id'] is String && (meta['id'] as String).isNotEmpty)
        ? meta['id'] as String
        : deriveCleanModelId(modelPath);
    final rawOut = (body['outPath'] ?? body['outDir'] ?? body['out'] ?? '').toString().trim();
    final outPath = rawOut.isNotEmpty
        ? rawOut
        : '${Directory(ModelImporterService.resolveDefaultImportRoot()).parent.path}${Platform.pathSeparator}exported_$pluginId${Platform.pathSeparator}$defaultId';

    final options = body['options'] is Map
        ? Map<String, dynamic>.from(body['options'] as Map)
        : const <String, dynamic>{};

    exportingModel = true;
    notifyListeners();
    try {
      final res = await importer.runExternalExporter(
        pluginId: pluginId,
        inputPath: modelPath,
        outPath: outPath,
        id: body['id']?.toString(),
        name: body['name']?.toString(),
        options: options,
      );
      if (res['ok'] == true) {
        toast.show(
          tr('外部插件 ($pluginId) 导出成功：${res['outPath'] ?? outPath}',
              'External exporter ($pluginId) succeeded: ${res['outPath'] ?? outPath}'),
          tone: VlToastTone.success,
        );
      } else {
        toast.show(
          tr('外部插件 ($pluginId) 导出失败：${res['error'] ?? ''}',
              'External exporter ($pluginId) failed: ${res['error'] ?? ''}'),
          tone: VlToastTone.error,
        );
      }
      return res;
    } finally {
      exportingModel = false;
      notifyListeners();
    }
  }

  @override
  Future<Map<String, dynamic>> saveRig() async {
    final res = await bridge.saveRig();
    if (res['ok'] == true) {
      toast.show(tr('已保存修改到 .l2rig.json', 'Saved rig to disk'),
          tone: VlToastTone.success);
    } else {
      toast.show(tr('保存失败：${res['error']}', 'Save failed: ${res['error']}'),
          tone: VlToastTone.error);
    }
    return res;
  }

  @override
  Future<void> applyParamsPatch(
    Map<String, double> patch, {
    bool resetOthers = false,
  }) async {
    if (resetOthers) {
      params
        ..clear()
        ..addAll(createModelDefaultParamsMap());
    }
    params.addAll(patch);
    notifyListeners();
    await bridge.setParams(patch, resetOthers: resetOthers);
  }

  @override
  Future<void> setExpressionById(String id) async {
    activeExpression = id;
    activeExpressions.clear();
    if (id.isNotEmpty && id != 'default') {
      activeExpressions.add(id);
    }
    notifyListeners();
    await bridge.setExpression(id);
  }

  @override
  Future<void> toggleExpressionById(String id) async {
    if (id.isEmpty || id == 'default') {
      await setExpressionById('default');
      return;
    }
    if (!isMoc3Runtime) {
      await setExpressionById(activeExpression == id ? 'default' : id);
      return;
    }
    if (activeExpressions.contains(id)) {
      activeExpressions.remove(id);
    } else {
      activeExpressions.add(id);
    }
    activeExpression = activeExpressions.isEmpty ? 'default' : activeExpressions.last;
    notifyListeners();
    final res = await bridge.toggleExpression(id);
    if (res.isNotEmpty) {
      _applyStatusMap(res);
      notifyListeners();
    }
  }

  @override
  Future<Map<String, dynamic>> controlMotion(Map<String, dynamic> body) async {
    final res = await bridge.controlMotion(body);
    if (res['motion'] is Map) {
      motionStatus = MotionStatus.fromJson(Map<String, dynamic>.from(res['motion'] as Map));
      if (motionStatus.motions.isNotEmpty) {
        modelMotions = motionStatus.motions;
      }
    }
    notifyListeners();
    return res;
  }

  @override
  Future<void> triggerEarTwitch(String side, {double strength = 1.0}) async {
    await bridge.triggerEarTwitch(side, strength: strength);
  }

  @override
  Future<void> triggerTailWag({double strength = 1.0}) async {
    await bridge.triggerTailWag(strength: strength);
  }

  @override
  Future<void> applyPartsPatch(Map<String, Map<String, dynamic>> patch) async {
    for (final p in parts) {
      final upd = patch[p.id];
      if (upd != null) {
        if (upd['visible'] is bool) p.visible = upd['visible'] as bool;
        if (upd['opacity'] is num) p.opacity = (upd['opacity'] as num).toDouble();
        if (upd['blendMode'] is String) p.blendMode = upd['blendMode'] as String;
      }
    }
    notifyListeners();
    await bridge.setParts(patch);
  }

  @override
  Future<Map<String, dynamic>> getSkeletonStatus() async {
    final res = await bridge.getSkeleton();
    if (res.isNotEmpty) {
      skeletonStatus = Map<String, dynamic>.from(res);
    }
    return skeletonStatus;
  }

  @override
  Future<Map<String, dynamic>> applySkeletonPatch(Map<String, dynamic> body) async {
    final res = await bridge.patchSkeleton(body);
    if (res['skeleton'] is Map<String, dynamic>) {
      skeletonStatus = Map<String, dynamic>.from(res['skeleton'] as Map<String, dynamic>);
    }
    notifyListeners();
    return res;
  }

  @override
  Future<Map<String, dynamic>> controlSkeletonClip(Map<String, dynamic> body) async {
    final res = await bridge.controlClip(body);
    if (res['skeleton'] is Map<String, dynamic>) {
      skeletonStatus = Map<String, dynamic>.from(res['skeleton'] as Map<String, dynamic>);
    }
    notifyListeners();
    return res;
  }

  @override
  Future<void> applyPhysicsPatch(
    Map<String, dynamic> patch, {
    bool reset = false,
  }) async {
    if (reset) {
      await bridge.resetPhysics();
      notifyListeners();
      return;
    }
    physics.applyPatch(patch);
    notifyListeners();
    await bridge.setPhysicsConfig(physics.toJson());
  }

  @override
  Future<void> applyViewPatch(Map<String, dynamic> patch) async {
    if (patch['zoom'] is num) view.zoom = (patch['zoom'] as num).toDouble().clamp(0.45, 5.0);
    if (patch['panX'] is num) view.panX = (patch['panX'] as num).toDouble().clamp(-2.5, 2.5);
    if (patch['panY'] is num) view.panY = (patch['panY'] as num).toDouble().clamp(-2.5, 2.5);
    if (patch['showMeshWireframe'] is bool) {
      view.showMeshWireframe = patch['showMeshWireframe'] as bool;
    }
    if (patch['showSkeletonOverlay'] is bool) {
      view.showSkeletonOverlay = patch['showSkeletonOverlay'] as bool;
    }
    if (patch['head9AxisEnabled'] is bool) {
      view.head9AxisEnabled = patch['head9AxisEnabled'] as bool;
    }
    if (patch['gazeFollowCursor'] is bool) {
      view.gazeFollowCursor = patch['gazeFollowCursor'] as bool;
    }
    if (patch['renderPaused'] is bool) {
      view.renderPaused = patch['renderPaused'] as bool;
    }
    bool customOverride = false;
    if (patch['resourceProfile'] is String) {
      final rp = (patch['resourceProfile'] as String).trim();
      if (rp == 'low' || rp == 'balanced' || rp == 'high') {
        view.applyResourceProfile(rp);
      } else if (rp == 'custom') {
        view.resourceProfile = 'custom';
      }
    }
    if (patch['bakeCoMovingStacks'] is bool) {
      view.bakeCoMovingStacks = patch['bakeCoMovingStacks'] as bool;
      customOverride = true;
    }
    if (patch['staticCacheTier'] is num) {
      view.staticCacheTier = (patch['staticCacheTier'] as num).toInt().clamp(0, 2);
      view.staticCacheEnabled = view.staticCacheTier > 0;
      customOverride = true;
    } else if (patch['staticCacheEnabled'] is bool) {
      view.staticCacheEnabled = patch['staticCacheEnabled'] as bool;
      view.staticCacheTier = view.staticCacheEnabled
          ? (view.staticCacheTier > 0 ? view.staticCacheTier : 1)
          : 0;
      customOverride = true;
    }
    if (patch['partialDeformTier'] is num) {
      view.partialDeformTier = (patch['partialDeformTier'] as num).toInt().clamp(0, 2);
      customOverride = true;
    }
    if (patch['trackingOptTier'] is num) {
      view.trackingOptTier = (patch['trackingOptTier'] as num).toInt().clamp(0, 2);
      customOverride = true;
    }
    if (patch['zeroSubmitSkip'] is bool) {
      view.zeroSubmitSkip = patch['zeroSubmitSkip'] as bool;
      customOverride = true;
    }
    if (patch['cpuPriority'] is num) {
      view.cpuPriority = (patch['cpuPriority'] as num).toInt().clamp(0, 2);
      customOverride = true;
    }
    if (patch['gpuPriority'] is num) {
      view.gpuPriority = (patch['gpuPriority'] as num).toInt().clamp(0, 2);
      customOverride = true;
    }
    if (patch['deformThreads'] is num) {
      final dt = (patch['deformThreads'] as num).toInt();
      view.deformThreads = dt <= 0 ? 0 : dt.clamp(1, 8);
      customOverride = true;
    }
    if (patch['renderScale'] is num) {
      view.renderScale = (patch['renderScale'] as num).toDouble().clamp(0.5, 1.0);
      customOverride = true;
    }
    if (customOverride && patch.containsKey('resourceProfile') && patch['resourceProfile'] != 'custom') {
      view.resourceProfile = 'custom';
    }
    if (patch['perfSubTab'] is String) {
      final st = (patch['perfSubTab'] as String).trim();
      if (st == 'monitor' || st == 'tuning') perfSubTab = st;
    }
    final fpsRaw = patch['targetFps'] ?? patch['fps'];
    if (fpsRaw is num) {
      final f = fpsRaw.toInt();
      view.targetFps = f <= 0 ? 0 : f.clamp(15, 360);
    }
    if (patch['maxTextureSize'] is num) {
      final m = (patch['maxTextureSize'] as num).toInt();
      view.maxTextureSize = m <= 0 ? 0 : m.clamp(256, 16384);
    }
    final bgStr = (patch['backdrop'] ?? patch['backgroundStyle'])?.toString();
    if (bgStr != null) {
      for (final m in BackdropMode.values) {
        if (m.name == bgStr) {
          view.backdrop = m;
          break;
        }
      }
    }
    if (patch['theme'] is String) {
      switch (patch['theme'] as String) {
        case 'light':
          theme.setThemePreference(VlThemePreference.light);
        case 'dark':
          theme.setThemePreference(VlThemePreference.dark);
        case 'system':
          theme.setThemePreference(VlThemePreference.system);
      }
    }
    if (patch['palette'] is String) {
      theme.setPalette(patch['palette'] as String);
    }
    if (patch['leftSection'] is String) {
      final sec = (patch['leftSection'] as String).trim();
      if (sec.isNotEmpty) {
        activeLeftSection = sec;
        leftVisible = true;
      }
    }
    if (patch['rightTab'] is String) {
      final tab = (patch['rightTab'] as String).trim();
      if (tab.isNotEmpty) {
        activeRightTab = tab;
        rightVisible = true;
      }
    }
    final modeRaw = (patch['shellMode'] ?? patch['mode'])?.toString().trim().toLowerCase();
    if (modeRaw != null && modeRaw.isNotEmpty) {
      for (final m in StudioShellMode.values) {
        if (m.name == modeRaw) {
          shellMode = m;
          if (m != StudioShellMode.stage) {
            discoveredExtensions = importer.discoverAllExtensions();
          }
          break;
        }
      }
    }
    await syncViewToEngine();
    if (patch.containsKey('maxTextureSize')) {
      final status = await bridge.getStatus();
      _applyStatusMap(status);
    }
    notifyListeners();
  }

  @override
  Map<String, dynamic> getPostFxStatusSnapshot() => postFx.toStatusJson();

  @override
  Future<Map<String, dynamic>> applyPostFxPatch(Map<String, dynamic> body) async {
    final res = await bridge.setPostFxConfig(body);
    if (res['postFx'] is Map<String, dynamic>) {
      postFx.applyNativeJson(res['postFx'] as Map<String, dynamic>);
    } else {
      postFx.applyNativeJson(body);
    }
    notifyListeners();
    return {
      'ok': res['ok'] != false,
      if (res['error'] != null && res['error'].toString().isNotEmpty)
        'error': res['error'].toString(),
      'postFx': postFx.toStatusJson(),
    };
  }

  Future<void> setPostFxPreset(String preset) async {
    final res = await applyPostFxPatch({'preset': preset});
    if (res['ok'] == true) {
      toast.show(
        preset == 'none'
            ? tr('已关闭后处理特效（零开销直通）', 'Post-FX disabled (zero-overhead bypass)')
            : tr('已应用特效预设：$preset', 'Applied Post-FX preset: $preset'),
        tone: VlToastTone.info,
      );
    }
  }

  Future<void> selectShaderSample(String sampleId) async {
    final res = await applyPostFxPatch({'sample': sampleId});
    if (res['ok'] == true) {
      toast.show(
        tr('已加载着色器：${postFx.customShaderName.isNotEmpty ? postFx.customShaderName : sampleId}',
            'Loaded shader: ${postFx.customShaderName.isNotEmpty ? postFx.customShaderName : sampleId}'),
        tone: VlToastTone.success,
      );
    } else {
      toast.show(
        tr('着色器编译失败：${res['error'] ?? 'UNKNOWN'}',
            'Shader compile failed: ${res['error'] ?? 'UNKNOWN'}'),
        tone: VlToastTone.error,
      );
    }
  }

  Future<void> openCustomShaderDialog() async {
    final res = await bridge.openShaderDialog();
    if (res['cancelled'] == true) return;
    if (res['postFx'] is Map<String, dynamic>) {
      postFx.applyNativeJson(res['postFx'] as Map<String, dynamic>);
    }
    notifyListeners();
    if (res['ok'] == true) {
      toast.show(
        tr('已编译自定义 HLSL 着色器', 'Compiled custom HLSL shader'),
        tone: VlToastTone.success,
      );
    } else {
      toast.show(
        tr('HLSL 编译失败：${res['error'] ?? 'UNKNOWN'}',
            'HLSL compile failed: ${res['error'] ?? 'UNKNOWN'}'),
        tone: VlToastTone.error,
      );
    }
  }

  Future<void> reloadCustomShader() async {
    final res = await applyPostFxPatch({'reloadShader': true});
    toast.show(
      res['ok'] == true
          ? tr('已重新编译当前 HLSL 着色器', 'Recompiled custom HLSL shader')
          : tr('HLSL 编译失败：${res['error'] ?? 'UNKNOWN'}',
              'HLSL compile failed: ${res['error'] ?? 'UNKNOWN'}'),
      tone: res['ok'] == true ? VlToastTone.success : VlToastTone.error,
    );
  }

  @override
  Map<String, dynamic> getObsStatusSnapshot() =>
      obs.toStatusJson(browserSourceUrl: obsBrowserSourceUrl);

  @override
  Future<Map<String, dynamic>> applyObsPatch(Map<String, dynamic> body) async {
    obs.applyPatch(body);
    final res = await bridge.setObsConfig(obs.toEngineJson());
    if (res['obs'] is Map<String, dynamic>) {
      obs.applyNativeJson(res['obs'] as Map<String, dynamic>);
    }
    notifyListeners();
    return {
      'ok': true,
      'obs': getObsStatusSnapshot(),
    };
  }

  @override
  Future<Uint8List?> captureObsFramePng({
    int? width,
    int? height,
    String? backdrop,
  }) =>
      bridge.captureObsFramePng(
        width: width,
        height: height,
        backdrop: backdrop,
      );

  @override
  Future<Map<String, dynamic>> handleVtsAction(Map<String, dynamic> body) async {
    final action = (body['action'] ?? 'config').toString();
    if (action == 'connect') {
      final ip = (body['ip'] ?? vtsIpDraft).toString();
      final port = (body['port'] as num?)?.toInt() ?? 21412;
      await connectVts(ip, port);
      return {'ok': vtsStatus.connected, 'vts': vtsStatus.toJson()};
    }
    if (action == 'disconnect') {
      await disconnectVts();
      return {'ok': true, 'vts': vtsStatus.toJson()};
    }
    if (action == 'calibrate') {
      await calibrateVts();
      return {'ok': true};
    }
    if (body['mirror'] is bool) vtsConfig.mirror = body['mirror'] as bool;
    if (body['smoothing'] is num) vtsConfig.smoothing = (body['smoothing'] as num).toDouble();
    if (body['headSensitivity'] is num) {
      vtsConfig.headSensitivity = (body['headSensitivity'] as num).toDouble();
    }
    if (body['eyeSensitivity'] is num) {
      vtsConfig.eyeSensitivity = (body['eyeSensitivity'] as num).toDouble();
    }
    if (body['mouthSensitivity'] is num) {
      vtsConfig.mouthSensitivity = (body['mouthSensitivity'] as num).toDouble();
    }
    await updateVtsConfig();
    return {'ok': true, 'config': vtsConfig.toJson()};
  }

  @override
  Future<Map<String, dynamic>> renderPosePng(Map<String, dynamic> body) async {
    final poseParams = <String, dynamic>{};
    if (body['expression'] is String) {
      poseParams['expression'] = body['expression'];
    }
    if (body['params'] is Map) {
      poseParams.addAll(Map<String, dynamic>.from(body['params'] as Map));
    } else if (poseParams.isEmpty) {
      poseParams['expression'] = activeExpression;
      for (final e in params.entries) {
        poseParams[e.key] = e.value;
      }
    }
    return bridge.renderPoseToPng(
      params: poseParams,
      width: (body['width'] as num?)?.toInt() ?? 960,
      height: (body['height'] as num?)?.toInt() ?? 1200,
      zoom: (body['zoom'] as num?)?.toDouble() ?? view.zoom,
      panX: (body['panX'] as num?)?.toDouble() ?? view.panX,
      panY: (body['panY'] as num?)?.toDouble() ?? view.panY,
      bgHex: body['bgHex']?.toString(),
      transparent: body['transparent'] == true,
      showSkeletonOverlay: body['showSkeletonOverlay'] is bool
          ? body['showSkeletonOverlay'] as bool
          : null,
      showMeshWireframe: body['showMeshWireframe'] is bool
          ? body['showMeshWireframe'] as bool
          : null,
      outPath: body['outPath']?.toString(),
    );
  }

  @override
  Future<Map<String, dynamic>> captureUiScreenshot(
      Map<String, dynamic> body) async {
    final ro = uiBoundaryKey.currentContext?.findRenderObject();
    if (ro is! RenderRepaintBoundary) {
      return {'ok': false, 'error': 'REPAINT_BOUNDARY_NOT_READY'};
    }
    // Temporarily fall back from native child HWND to Flutter Texture so RepaintBoundary.toImage
    // captures the live avatar seamlessly inside the full studio UI screenshot.
    await suspendNativeStage('screenshot');
    try {
      await Future<void>.delayed(const Duration(milliseconds: 55));
      final double pixelRatio =
          ((body['pixelRatio'] as num?)?.toDouble() ?? 1.25).clamp(0.5, 3.0);
      final image = await ro.toImage(pixelRatio: pixelRatio);
      try {
        final byteData = await image.toByteData(format: ui.ImageByteFormat.png);
        if (byteData == null) {
          return {'ok': false, 'error': 'PNG_ENCODE_FAILED'};
        }
        final String outPath = (body['outPath']?.toString().trim().isNotEmpty == true)
            ? body['outPath'].toString()
            : '${Directory.systemTemp.path}${Platform.pathSeparator}qitide_ui_${DateTime.now().millisecondsSinceEpoch}.png';
        final file = File(outPath);
        await file.parent.create(recursive: true);
        await file.writeAsBytes(byteData.buffer.asUint8List(), flush: true);
        return {
          'ok': true,
          'path': file.absolute.path,
          'width': image.width,
          'height': image.height,
        };
      } finally {
        image.dispose();
      }
    } finally {
      unawaited(resumeNativeStage('screenshot'));
    }
  }

  @override
  void setSemanticState(String state) {
    semanticState = state;
    notifyListeners();
  }

  @override
  void recordControlLog(ControlLogEntry entry) {
    _controlLogs.add(entry);
    notifyListeners();
  }

  @override
  void dispose() {
    theme.removeListener(_onThemeChanged);
    toast.removeListener(_onToastChanged);
    _prefsSaveDebounce?.cancel();
    _gazeTrailingTimer?.cancel();
    unawaited(controlServer.stop());
    theme.dispose();
    locale.dispose();
    toast.dispose();
    super.dispose();
  }
}

class StudioScope extends InheritedNotifier<StudioController> {
  const StudioScope({
    super.key,
    required StudioController controller,
    required super.child,
  }) : super(notifier: controller);

  static StudioController of(BuildContext context) {
    final scope = context.dependOnInheritedWidgetOfExactType<StudioScope>();
    assert(scope != null, 'StudioScope not found in widget tree');
    return scope!.notifier!;
  }
}

int resolveInitialControlPort(List<String> args) {
  for (final arg in args) {
    if (arg.startsWith('--control-port=')) {
      final parsed = int.tryParse(arg.substring('--control-port='.length));
      if (parsed != null && parsed >= 0 && parsed <= 65535) return parsed;
    }
  }
  final env = Platform.environment['LANGRIG_CONTROL_PORT'];
  if (env != null) {
    final parsed = int.tryParse(env);
    if (parsed != null && parsed >= 0 && parsed <= 65535) return parsed;
  }
  return 17355;
}
