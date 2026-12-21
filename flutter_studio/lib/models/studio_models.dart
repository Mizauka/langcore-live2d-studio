import 'dart:collection';

enum BackdropMode {
  valance,
  studio,
  dark,
  chroma,
  transparent,
}

class ParamSpec {
  const ParamSpec({
    required this.id,
    required this.labelZh,
    required this.labelEn,
    required this.group,
    required this.min,
    required this.max,
    this.defaultValue = 0.0,
    this.step = 0.01,
    this.readOnlyPhysics = false,
  });

  final String id;
  final String labelZh;
  final String labelEn;
  final String group;
  final double min;
  final double max;
  final double defaultValue;
  final double step;
  final bool readOnlyPhysics;
}

const List<ParamSpec> kStudioParamSpecs = [
  // Head & Body
  ParamSpec(id: 'ParamAngleX', labelZh: '头部左右转 (Yaw)', labelEn: 'Head Yaw X', group: 'head', min: -30, max: 30, step: 0.5),
  ParamSpec(id: 'ParamAngleY', labelZh: '头部上下抬低 (Pitch)', labelEn: 'Head Pitch Y', group: 'head', min: -30, max: 30, step: 0.5),
  ParamSpec(id: 'ParamAngleZ', labelZh: '头部歪头 (Roll)', labelEn: 'Head Roll Z', group: 'head', min: -30, max: 30, step: 0.5),
  ParamSpec(id: 'ParamBodyAngleX', labelZh: '身体左右转', labelEn: 'Body Angle X', group: 'head', min: -10, max: 10, step: 0.2),
  ParamSpec(id: 'ParamBodyAngleY', labelZh: '身体前后倾', labelEn: 'Body Angle Y', group: 'head', min: -10, max: 10, step: 0.2),
  ParamSpec(id: 'ParamBodyAngleZ', labelZh: '身体左右倾', labelEn: 'Body Angle Z', group: 'head', min: -10, max: 10, step: 0.2),
  ParamSpec(id: 'ParamBodyPosX', labelZh: '身体横向位移', labelEn: 'Body Pos X', group: 'head', min: -1, max: 1),
  ParamSpec(id: 'ParamBodyPosY', labelZh: '身体纵向位移', labelEn: 'Body Pos Y', group: 'head', min: -1, max: 1),
  ParamSpec(id: 'ParamBodyPosZ', labelZh: '身体前后景深', labelEn: 'Body Pos Z', group: 'head', min: -1, max: 1),
  ParamSpec(id: 'ParamBreath', labelZh: '呼吸', labelEn: 'Breath', group: 'head', min: 0, max: 1, defaultValue: 0.5),

  // Eyes & Brows
  ParamSpec(id: 'ParamEyeLOpen', labelZh: '左眼开合', labelEn: 'Eye L Open', group: 'eyes', min: 0, max: 1.25, defaultValue: 1.0),
  ParamSpec(id: 'ParamEyeROpen', labelZh: '右眼开合', labelEn: 'Eye R Open', group: 'eyes', min: 0, max: 1.25, defaultValue: 1.0),
  ParamSpec(id: 'ParamEyeLSmile', labelZh: '左眼笑眼', labelEn: 'Eye L Smile', group: 'eyes', min: 0, max: 1),
  ParamSpec(id: 'ParamEyeRSmile', labelZh: '右眼笑眼', labelEn: 'Eye R Smile', group: 'eyes', min: 0, max: 1),
  ParamSpec(id: 'ParamEyeBallX', labelZh: '视线左右', labelEn: 'Eye Gaze X', group: 'eyes', min: -1, max: 1),
  ParamSpec(id: 'ParamEyeBallY', labelZh: '视线上下', labelEn: 'Eye Gaze Y', group: 'eyes', min: -1, max: 1),
  ParamSpec(id: 'ParamEyeStarry', labelZh: '星星眼高光', labelEn: 'Starry Eyes', group: 'eyes', min: 0, max: 1),
  ParamSpec(id: 'ParamBrowLY', labelZh: '左眉上下', labelEn: 'Brow L Y', group: 'eyes', min: -1, max: 1),
  ParamSpec(id: 'ParamBrowRY', labelZh: '右眉上下', labelEn: 'Brow R Y', group: 'eyes', min: -1, max: 1),
  ParamSpec(id: 'ParamBrowLAngle', labelZh: '左眉角度', labelEn: 'Brow L Angle', group: 'eyes', min: -1, max: 1),
  ParamSpec(id: 'ParamBrowRAngle', labelZh: '右眉角度', labelEn: 'Brow R Angle', group: 'eyes', min: -1, max: 1),
  ParamSpec(id: 'ParamCheek', labelZh: '脸红腮红', labelEn: 'Cheek Blush', group: 'eyes', min: 0, max: 1),

  // Mouth & Tongue (VBridger)
  ParamSpec(id: 'ParamMouthOpenY', labelZh: '张嘴程度', labelEn: 'Mouth Open Y', group: 'mouth', min: 0, max: 1),
  ParamSpec(id: 'ParamMouthForm', labelZh: '嘴角笑/撇', labelEn: 'Mouth Form', group: 'mouth', min: -1, max: 1, defaultValue: 0.25),
  ParamSpec(id: 'ParamMouthFunnel', labelZh: '圆嘴 O/U', labelEn: 'Mouth Funnel', group: 'mouth', min: 0, max: 1),
  ParamSpec(id: 'ParamMouthPucker', labelZh: '嘟嘴收拢', labelEn: 'Mouth Pucker', group: 'mouth', min: 0, max: 1),
  ParamSpec(id: 'ParamMouthX', labelZh: '嘴巴左右偏移', labelEn: 'Mouth Shift X', group: 'mouth', min: -1, max: 1),
  ParamSpec(id: 'ParamMouthTongueOut', labelZh: '吐舌头', labelEn: 'Tongue Out', group: 'mouth', min: 0, max: 1),
  ParamSpec(id: 'ParamMouthPress', labelZh: '抿嘴紧闭', labelEn: 'Mouth Press', group: 'mouth', min: 0, max: 1),
  ParamSpec(id: 'ParamMouthShrug', labelZh: '嘴唇耸起', labelEn: 'Mouth Shrug', group: 'mouth', min: 0, max: 1),
  ParamSpec(id: 'ParamMouthUpperUp', labelZh: '上唇上扬', labelEn: 'Upper Lip Up', group: 'mouth', min: 0, max: 1),
  ParamSpec(id: 'ParamMouthLowerDown', labelZh: '下唇下压', labelEn: 'Lower Lip Down', group: 'mouth', min: 0, max: 1),
  ParamSpec(id: 'ParamCheekPuff', labelZh: '鼓腮帮', labelEn: 'Cheek Puff', group: 'mouth', min: 0, max: 1),
  ParamSpec(id: 'ParamNoseSneer', labelZh: '皱鼻', labelEn: 'Nose Sneer', group: 'mouth', min: 0, max: 1),

  // Independent Ears & Tail
  ParamSpec(id: 'ParamEarL', labelZh: '左耳立起/耷拉', labelEn: 'Left Ear Pose', group: 'ears_tail', min: -1, max: 1),
  ParamSpec(id: 'ParamEarR', labelZh: '右耳立起/耷拉', labelEn: 'Right Ear Pose', group: 'ears_tail', min: -1, max: 1),
  ParamSpec(id: 'ParamTailSide', labelZh: '尾巴朝向 (左↔右)', labelEn: 'Tail Side (L↔R)', group: 'ears_tail', min: -1, max: 1, defaultValue: 1.0),
  ParamSpec(id: 'ParamTailPos', labelZh: '尾巴水平位置', labelEn: 'Tail Pos', group: 'ears_tail', min: -1, max: 1),
  ParamSpec(id: 'ParamTailHeight', labelZh: '尾巴抬高/垂下', labelEn: 'Tail Height', group: 'ears_tail', min: -1, max: 1),
  ParamSpec(id: 'ParamTailSway', labelZh: '尾巴摆动', labelEn: 'Tail Sway', group: 'ears_tail', min: -1, max: 1),

  // Arms & Secondary
  ParamSpec(id: 'ParamArmL', labelZh: '左臂摆动', labelEn: 'Arm L', group: 'body', min: -1, max: 1),
  ParamSpec(id: 'ParamArmR', labelZh: '右臂摆动', labelEn: 'Arm R', group: 'body', min: -1, max: 1),
  ParamSpec(id: 'ParamBustY', labelZh: '胸部纵向晃动', labelEn: 'Bust Y', group: 'body', min: -1, max: 1),
  ParamSpec(id: 'ParamBustX', labelZh: '胸部横向晃动', labelEn: 'Bust X', group: 'body', min: -1, max: 1),
  ParamSpec(id: 'ParamHairFront', labelZh: '前发摆动', labelEn: 'Hair Front', group: 'body', min: -1, max: 1),
  ParamSpec(id: 'ParamHairSide1', labelZh: '侧发主段', labelEn: 'Hair Side 1', group: 'body', min: -1, max: 1),
  ParamSpec(id: 'ParamHairBack1', labelZh: '后发主段', labelEn: 'Hair Back 1', group: 'body', min: -1, max: 1),
  ParamSpec(id: 'ParamAhoge', labelZh: '呆毛晃动', labelEn: 'Ahoge', group: 'body', min: -1, max: 1),
];

Map<String, double> createDefaultParamsMap() {
  final map = <String, double>{};
  for (final s in kStudioParamSpecs) {
    map[s.id] = s.defaultValue;
  }
  return map;
}

class ExpressionItem {
  const ExpressionItem({
    required this.id,
    required this.name,
    required this.nameZh,
    this.description = '',
    this.accent = '',
  });

  final String id;
  final String name;
  final String nameZh;
  final String description;
  final String accent;

  factory ExpressionItem.fromJson(Map<String, dynamic> j) {
    final id = (j['id'] ?? '').toString();
    final name = (j['name'] ?? id).toString();
    final nameZh = (j['nameZh'] ?? name).toString();
    return ExpressionItem(
      id: id,
      name: name,
      nameZh: nameZh,
      description: (j['description'] ?? '').toString(),
      accent: (j['accent'] ?? '').toString(),
    );
  }
}

class MotionItem {
  const MotionItem({
    required this.id,
    required this.name,
    this.group = 'Animations',
    this.file = '',
    this.duration = 0.0,
    this.fps = 30.0,
    this.loop = false,
  });

  final String id;
  final String name;
  final String group;
  final String file;
  final double duration;
  final double fps;
  final bool loop;

  factory MotionItem.fromJson(Map<String, dynamic> j) {
    final id = (j['id'] ?? '').toString();
    return MotionItem(
      id: id,
      name: (j['name'] ?? id).toString(),
      group: (j['group'] ?? 'Animations').toString(),
      file: (j['file'] ?? '').toString(),
      duration: (j['duration'] as num?)?.toDouble() ?? 0.0,
      fps: (j['fps'] as num?)?.toDouble() ?? 30.0,
      loop: j['loop'] == true,
    );
  }

  Map<String, dynamic> toJson() => {
    'id': id,
    'name': name,
    'group': group,
    'file': file,
    'duration': duration,
    'fps': fps,
    'loop': loop,
  };
}

class MotionStatus {
  const MotionStatus({
    this.hasMotions = false,
    this.motionCount = 0,
    this.activeMotion = '',
    this.activeMotionName = '',
    this.playing = false,
    this.paused = false,
    this.loop = false,
    this.timeSec = 0.0,
    this.duration = 0.0,
    this.speed = 1.0,
    this.idleEnabled = true,
    this.idleMotion = '',
    this.idleMotionName = '',
    this.idlePlaying = false,
    this.motions = const [],
  });

  final bool hasMotions;
  final int motionCount;
  final String activeMotion;
  final String activeMotionName;
  final bool playing;
  final bool paused;
  final bool loop;
  final double timeSec;
  final double duration;
  final double speed;
  final bool idleEnabled;
  final String idleMotion;
  final String idleMotionName;
  final bool idlePlaying;
  final List<MotionItem> motions;

  factory MotionStatus.fromJson(Map<String, dynamic> j) {
    final rawList = j['motions'];
    final items = rawList is List
        ? rawList.whereType<Map>().map((e) => MotionItem.fromJson(Map<String, dynamic>.from(e))).toList(growable: false)
        : const <MotionItem>[];
    return MotionStatus(
      hasMotions: j['hasMotions'] == true || items.isNotEmpty,
      motionCount: (j['motionCount'] as num?)?.toInt() ?? items.length,
      activeMotion: (j['activeMotion'] ?? '').toString(),
      activeMotionName: (j['activeMotionName'] ?? '').toString(),
      playing: j['playing'] == true,
      paused: j['paused'] == true,
      loop: j['loop'] == true,
      timeSec: (j['timeSec'] as num?)?.toDouble() ?? 0.0,
      duration: (j['duration'] as num?)?.toDouble() ?? 0.0,
      speed: (j['speed'] as num?)?.toDouble() ?? 1.0,
      idleEnabled: j['idleEnabled'] != false,
      idleMotion: (j['idleMotion'] ?? '').toString(),
      idleMotionName: (j['idleMotionName'] ?? '').toString(),
      idlePlaying: j['idlePlaying'] == true,
      motions: items,
    );
  }

  Map<String, dynamic> toJson() => {
    'hasMotions': hasMotions,
    'motionCount': motionCount,
    'activeMotion': activeMotion,
    'activeMotionName': activeMotionName,
    'playing': playing,
    'paused': paused,
    'loop': loop,
    'timeSec': timeSec,
    'duration': duration,
    'speed': speed,
    'idleEnabled': idleEnabled,
    'idleMotion': idleMotion,
    'idleMotionName': idleMotionName,
    'idlePlaying': idlePlaying,
    'motions': motions.map((m) => m.toJson()).toList(growable: false),
  };
}

class EngineStatus {
  const EngineStatus({
    this.engine = 'LangRig v1',
    this.format = 'langcore-rig',
    this.renderer = 'LangRig Native (C++20 / Direct3D 11)',
    this.rigVersion = '',
    this.modelLoaded = false,
    this.modelName = '',
    this.modelPath = '',
    this.sourcePsd = '',
    this.partsCacheDir = '',
    this.partsCacheHit = false,
    this.moc3RuntimeActive = false,
    this.moc3Version = 0,
    this.moc3PhysicsGroups = 0,
    this.moc3MotionCount = 0,
    this.activeExpression = 'default',
    this.activeExpressions = const [],
    this.partCount = 0,
    this.parameterCount = 68,
    this.expressions = const ['default'],
    this.fps = 60.0,
    this.targetFps = 60,
    this.renderMs = 0.0,
    this.maxTextureSize = 0,
    this.vramEstimateMB = 0.0,
    this.croppedPartCount = 0,
    this.savedVramCropMB = 0.0,
    this.bakedStackCount = 0,
    this.bakedPartCount = 0,
    this.savedVramBakeMB = 0.0,
    this.staticCacheHitBands = 0,
    this.staticCacheSkippedDraws = 0,
    this.staticCacheSkippedDeforms = 0,
    this.staticCacheVramMB = 0.0,
    this.dualOutputShared = false,
    this.hotReloadCount = 0,
    this.message = '',
  });

  final String engine;
  final String format;
  final String renderer;
  final String rigVersion;
  final bool modelLoaded;
  final String modelName;
  final String modelPath;
  final String sourcePsd;
  final String partsCacheDir;
  final bool partsCacheHit;
  final bool moc3RuntimeActive;
  final int moc3Version;
  final int moc3PhysicsGroups;
  final int moc3MotionCount;
  final String activeExpression;
  final List<String> activeExpressions;
  final int partCount;
  final int parameterCount;
  final List<String> expressions;
  final double fps;
  final int targetFps;
  final double renderMs;
  final int maxTextureSize;
  final double vramEstimateMB;
  final int croppedPartCount;
  final double savedVramCropMB;
  final int bakedStackCount;
  final int bakedPartCount;
  final double savedVramBakeMB;
  final int staticCacheHitBands;
  final int staticCacheSkippedDraws;
  final int staticCacheSkippedDeforms;
  final double staticCacheVramMB;
  final bool dualOutputShared;
  final int hotReloadCount;
  final String message;

  factory EngineStatus.fromJson(
    Map<String, dynamic> j, {
    int? targetFpsOverride,
    double? renderMsOverride,
  }) {
    final exprRaw = j['expressions'];
    final exprs = exprRaw is List
        ? exprRaw.map((e) => e.toString()).toList(growable: false)
        : const <String>['default'];
    final activeExprsRaw = j['activeExpressions'];
    final activeExprs = activeExprsRaw is List
        ? activeExprsRaw.map((e) => e.toString()).toList(growable: false)
        : const <String>[];
    return EngineStatus(
      engine: (j['engine'] ?? 'LangRig v1').toString(),
      format: (j['format'] ?? 'langcore-rig').toString(),
      renderer: (j['renderer'] ?? 'LangRig Native (C++20 / Direct3D 11)')
          .toString(),
      rigVersion: (j['rigVersion'] ?? '').toString(),
      modelLoaded: j['modelLoaded'] == true,
      modelName: (j['modelName'] ?? '').toString(),
      modelPath: (j['modelPath'] ?? '').toString(),
      sourcePsd: (j['sourcePsd'] ?? '').toString(),
      partsCacheDir: (j['partsCacheDir'] ?? '').toString(),
      partsCacheHit: j['partsCacheHit'] == true,
      moc3RuntimeActive: j['moc3RuntimeActive'] == true,
      moc3Version: (j['moc3Version'] as num?)?.toInt() ?? 0,
      moc3PhysicsGroups: (j['moc3PhysicsGroups'] as num?)?.toInt() ?? 0,
      moc3MotionCount: (j['moc3MotionCount'] as num?)?.toInt() ?? 0,
      activeExpression: (j['activeExpression'] ?? 'default').toString(),
      activeExpressions: activeExprs,
      partCount: (j['partCount'] as num?)?.toInt() ?? 0,
      parameterCount: (j['parameterCount'] as num?)?.toInt() ?? 68,
      expressions: exprs,
      fps: (j['fps'] as num?)?.toDouble() ?? 60.0,
      targetFps: targetFpsOverride ?? (j['targetFps'] as num?)?.toInt() ?? 60,
      renderMs: renderMsOverride ?? (j['renderMs'] as num?)?.toDouble() ?? 0.0,
      maxTextureSize: (j['maxTextureSize'] as num?)?.toInt() ?? 0,
      vramEstimateMB: (j['vramEstimateMB'] as num?)?.toDouble() ?? 0.0,
      croppedPartCount: (j['croppedPartCount'] as num?)?.toInt() ?? 0,
      savedVramCropMB: (j['savedVramCropMB'] as num?)?.toDouble() ?? 0.0,
      bakedStackCount: (j['bakedStackCount'] as num?)?.toInt() ?? 0,
      bakedPartCount: (j['bakedPartCount'] as num?)?.toInt() ?? 0,
      savedVramBakeMB: (j['savedVramBakeMB'] as num?)?.toDouble() ?? 0.0,
      staticCacheHitBands: (j['staticCacheHitBands'] as num?)?.toInt() ?? 0,
      staticCacheSkippedDraws: (j['staticCacheSkippedDraws'] as num?)?.toInt() ?? 0,
      staticCacheSkippedDeforms: (j['staticCacheSkippedDeforms'] as num?)?.toInt() ?? 0,
      staticCacheVramMB: (j['staticCacheVramMB'] as num?)?.toDouble() ?? 0.0,
      dualOutputShared: j['dualOutputShared'] == true,
      hotReloadCount: (j['hotReloadCount'] as num?)?.toInt() ?? 0,
      message: (j['message'] ?? '').toString(),
    );
  }

  Map<String, dynamic> toJson() => {
    'engine': engine,
    'format': format,
    'renderer': renderer,
    'rigVersion': rigVersion,
    'modelLoaded': modelLoaded,
    'modelName': modelName,
    'modelPath': modelPath,
    'sourcePsd': sourcePsd,
    'partsCacheDir': partsCacheDir,
    'partsCacheHit': partsCacheHit,
    'moc3RuntimeActive': moc3RuntimeActive,
    'moc3Version': moc3Version,
    'moc3PhysicsGroups': moc3PhysicsGroups,
    'moc3MotionCount': moc3MotionCount,
    'activeExpression': activeExpression,
    'activeExpressions': activeExpressions,
    'partCount': partCount,
    'parameterCount': parameterCount,
    'expressions': expressions,
    'fps': double.parse(fps.toStringAsFixed(1)),
    'targetFps': targetFps,
    'renderMs': double.parse(renderMs.toStringAsFixed(2)),
    'maxTextureSize': maxTextureSize,
    'vramEstimateMB': double.parse(vramEstimateMB.toStringAsFixed(1)),
    'croppedPartCount': croppedPartCount,
    'savedVramCropMB': double.parse(savedVramCropMB.toStringAsFixed(1)),
    'bakedStackCount': bakedStackCount,
    'bakedPartCount': bakedPartCount,
    'savedVramBakeMB': double.parse(savedVramBakeMB.toStringAsFixed(1)),
    'staticCacheHitBands': staticCacheHitBands,
    'staticCacheSkippedDraws': staticCacheSkippedDraws,
    'staticCacheSkippedDeforms': staticCacheSkippedDeforms,
    'staticCacheVramMB': double.parse(staticCacheVramMB.toStringAsFixed(1)),
    'dualOutputShared': dualOutputShared,
    'hotReloadCount': hotReloadCount,
    'message': message,
  };
}

class VtsStatus {
  const VtsStatus({
    this.connected = false,
    this.receiving = false,
    this.faceFound = false,
    this.iphoneIp = '',
    this.iphonePort = 21412,
    this.listenPort = 0,
    this.pps = 0,
    this.parsedPps = 0,
    this.filterHz = 0,
    this.adaptiveTier = 1,
    this.pcIps = const [],
    this.lastError,
  });

  final bool connected;
  final bool receiving;
  final bool faceFound;
  final String iphoneIp;
  final int iphonePort;
  final int listenPort;
  final int pps;
  final int parsedPps;
  final int filterHz;
  final int adaptiveTier;
  final List<String> pcIps;
  final String? lastError;

  factory VtsStatus.fromJson(Map<String, dynamic> j) {
    final ips = j['pcIps'] is List
        ? (j['pcIps'] as List).map((e) => e.toString()).toList()
        : const <String>[];
    return VtsStatus(
      connected: j['connected'] == true,
      receiving: j['receiving'] == true,
      faceFound: j['faceFound'] == true,
      iphoneIp: (j['iphoneIp'] ?? '').toString(),
      iphonePort: (j['iphonePort'] as num?)?.toInt() ?? 21412,
      listenPort: (j['listenPort'] as num?)?.toInt() ?? 0,
      pps: (j['pps'] as num?)?.toInt() ?? 0,
      parsedPps: (j['parsedPps'] as num?)?.toInt() ?? 0,
      filterHz: (j['filterHz'] as num?)?.toInt() ?? 0,
      adaptiveTier: (j['adaptiveTier'] as num?)?.toInt() ?? 1,
      pcIps: ips,
      lastError: j['lastError']?.toString(),
    );
  }

  Map<String, dynamic> toJson() => {
    'connected': connected,
    'receiving': receiving,
    'faceFound': faceFound,
    'iphoneIp': iphoneIp,
    'iphonePort': iphonePort,
    'listenPort': listenPort,
    'pps': pps,
    'parsedPps': parsedPps,
    'filterHz': filterHz,
    'adaptiveTier': adaptiveTier,
    'pcIps': pcIps,
    'lastError': lastError,
  };
}

class PerfTelemetry {
  const PerfTelemetry({
    this.fps = 0.0,
    this.presentedFps = 0.0,
    this.targetFps = 60,
    this.renderMs = 0.0,
    this.deformMs = 0.0,
    this.drawMs = 0.0,
    this.presentMs = 0.0,
    this.gpuFrameMs = 0.0,
    this.gpuUtilPct = 0.0,
    this.gpuName = '',
    this.cpuPct = 0.0,
    this.cpuOneCorePct = 0.0,
    this.cpuCores = 1,
    this.ramWorkingSetMB = 0.0,
    this.ramPrivateMB = 0.0,
    this.sysRamUsedGB = 0.0,
    this.sysRamTotalGB = 0.0,
    this.sysRamLoadPct = 0,
    this.vramLocalMB = 0.0,
    this.vramBudgetMB = 0.0,
    this.vramSharedMB = 0.0,
    this.skipPct = 0.0,
    this.deformHz = 0.0,
    this.vtsRawPps = 0,
    this.vtsParsedPps = 0,
    this.vtsFilterHz = 0,
    this.gazeIpcHz = 0.0,
    this.gazeGlideHz = 0.0,
    this.ambientHz = 30,
    this.fastPhysicsHz = 60,
    this.deformedParts = 0,
    this.deformedVerts = 0,
    this.totalVertices = 0,
    this.resourceProfile = 'balanced',
    this.cpuPriority = 1,
    this.gpuPriority = 1,
    this.deformThreads = 0,
    this.trackingOptTier = 1,
    this.partialDeformTier = 1,
    this.zeroSubmitSkip = true,
    this.staticCacheTier = 1,
    this.renderScale = 1.0,
    this.gpuIdleClockLikely = false,
  });

  final double fps;
  final double presentedFps;
  final int targetFps;
  final double renderMs;
  final double deformMs;
  final double drawMs;
  final double presentMs;
  final double gpuFrameMs;
  final double gpuUtilPct;
  final String gpuName;
  final double cpuPct;
  final double cpuOneCorePct;
  final int cpuCores;
  final double ramWorkingSetMB;
  final double ramPrivateMB;
  final double sysRamUsedGB;
  final double sysRamTotalGB;
  final int sysRamLoadPct;
  final double vramLocalMB;
  final double vramBudgetMB;
  final double vramSharedMB;
  final double skipPct;
  final double deformHz;
  final int vtsRawPps;
  final int vtsParsedPps;
  final int vtsFilterHz;
  final double gazeIpcHz;
  final double gazeGlideHz;
  final int ambientHz;
  final int fastPhysicsHz;
  final int deformedParts;
  final int deformedVerts;
  final int totalVertices;
  final String resourceProfile;
  final int cpuPriority;
  final int gpuPriority;
  final int deformThreads;
  final int trackingOptTier;
  final int partialDeformTier;
  final bool zeroSubmitSkip;
  final int staticCacheTier;
  final double renderScale;
  final bool gpuIdleClockLikely;

  factory PerfTelemetry.fromJson(Map<String, dynamic> j) => PerfTelemetry(
    fps: (j['fps'] as num?)?.toDouble() ?? 0.0,
    presentedFps: (j['presentedFps'] as num?)?.toDouble() ?? 0.0,
    targetFps: (j['targetFps'] as num?)?.toInt() ?? 60,
    renderMs: (j['renderMs'] as num?)?.toDouble() ?? 0.0,
    deformMs: (j['deformMs'] as num?)?.toDouble() ?? 0.0,
    drawMs: (j['drawMs'] as num?)?.toDouble() ?? 0.0,
    presentMs: (j['presentMs'] as num?)?.toDouble() ?? 0.0,
    gpuFrameMs: (j['gpuFrameMs'] as num?)?.toDouble() ?? 0.0,
    gpuUtilPct: (j['gpuUtilPct'] as num?)?.toDouble() ?? 0.0,
    gpuName: (j['gpuName'] ?? '').toString(),
    cpuPct: (j['cpuPct'] as num?)?.toDouble() ?? 0.0,
    cpuOneCorePct: (j['cpuOneCorePct'] as num?)?.toDouble() ?? 0.0,
    cpuCores: (j['cpuCores'] as num?)?.toInt() ?? 1,
    ramWorkingSetMB: (j['ramWorkingSetMB'] as num?)?.toDouble() ?? 0.0,
    ramPrivateMB: (j['ramPrivateMB'] as num?)?.toDouble() ?? 0.0,
    sysRamUsedGB: (j['sysRamUsedGB'] as num?)?.toDouble() ?? 0.0,
    sysRamTotalGB: (j['sysRamTotalGB'] as num?)?.toDouble() ?? 0.0,
    sysRamLoadPct: (j['sysRamLoadPct'] as num?)?.toInt() ?? 0,
    vramLocalMB: (j['vramLocalMB'] as num?)?.toDouble() ?? 0.0,
    vramBudgetMB: (j['vramBudgetMB'] as num?)?.toDouble() ?? 0.0,
    vramSharedMB: (j['vramSharedMB'] as num?)?.toDouble() ?? 0.0,
    skipPct: (j['skipPct'] as num?)?.toDouble() ?? 0.0,
    deformHz: (j['deformHz'] as num?)?.toDouble() ?? 0.0,
    vtsRawPps: (j['vtsRawPps'] as num?)?.toInt() ?? 0,
    vtsParsedPps: (j['vtsParsedPps'] as num?)?.toInt() ?? 0,
    vtsFilterHz: (j['vtsFilterHz'] as num?)?.toInt() ?? 0,
    gazeIpcHz: (j['gazeIpcHz'] as num?)?.toDouble() ?? 0.0,
    gazeGlideHz: (j['gazeGlideHz'] as num?)?.toDouble() ?? 0.0,
    ambientHz: (j['ambientHz'] as num?)?.toInt() ?? 30,
    fastPhysicsHz: (j['fastPhysicsHz'] as num?)?.toInt() ?? 60,
    deformedParts: (j['deformedParts'] as num?)?.toInt() ?? 0,
    deformedVerts: (j['deformedVerts'] as num?)?.toInt() ?? 0,
    totalVertices: (j['totalVertices'] as num?)?.toInt() ?? 0,
    resourceProfile: (j['resourceProfile'] ?? 'balanced').toString(),
    cpuPriority: (j['cpuPriority'] as num?)?.toInt() ?? 1,
    gpuPriority: (j['gpuPriority'] as num?)?.toInt() ?? 1,
    deformThreads: (j['deformThreads'] as num?)?.toInt() ?? 0,
    trackingOptTier: (j['trackingOptTier'] as num?)?.toInt() ?? 1,
    partialDeformTier: (j['partialDeformTier'] as num?)?.toInt() ?? 1,
    zeroSubmitSkip: j['zeroSubmitSkip'] != false,
    staticCacheTier: (j['staticCacheTier'] as num?)?.toInt() ?? 1,
    renderScale: (j['renderScale'] as num?)?.toDouble() ?? 1.0,
    gpuIdleClockLikely: j['gpuIdleClockLikely'] == true,
  );

  Map<String, dynamic> toJson() => {
    'fps': fps,
    'presentedFps': presentedFps,
    'targetFps': targetFps,
    'renderMs': renderMs,
    'deformMs': deformMs,
    'drawMs': drawMs,
    'presentMs': presentMs,
    'gpuFrameMs': gpuFrameMs,
    'gpuUtilPct': gpuUtilPct,
    'gpuName': gpuName,
    'cpuPct': cpuPct,
    'cpuOneCorePct': cpuOneCorePct,
    'cpuCores': cpuCores,
    'ramWorkingSetMB': ramWorkingSetMB,
    'ramPrivateMB': ramPrivateMB,
    'sysRamUsedGB': sysRamUsedGB,
    'sysRamTotalGB': sysRamTotalGB,
    'sysRamLoadPct': sysRamLoadPct,
    'vramLocalMB': vramLocalMB,
    'vramBudgetMB': vramBudgetMB,
    'vramSharedMB': vramSharedMB,
    'skipPct': skipPct,
    'deformHz': deformHz,
    'vtsRawPps': vtsRawPps,
    'vtsParsedPps': vtsParsedPps,
    'vtsFilterHz': vtsFilterHz,
    'gazeIpcHz': gazeIpcHz,
    'gazeGlideHz': gazeGlideHz,
    'ambientHz': ambientHz,
    'fastPhysicsHz': fastPhysicsHz,
    'deformedParts': deformedParts,
    'deformedVerts': deformedVerts,
    'totalVertices': totalVertices,
    'resourceProfile': resourceProfile,
    'cpuPriority': cpuPriority,
    'gpuPriority': gpuPriority,
    'deformThreads': deformThreads,
    'trackingOptTier': trackingOptTier,
    'partialDeformTier': partialDeformTier,
    'zeroSubmitSkip': zeroSubmitSkip,
    'staticCacheTier': staticCacheTier,
    'renderScale': renderScale,
    'gpuIdleClockLikely': gpuIdleClockLikely,
  };
}

class BlendModeSpec {
  const BlendModeSpec({
    required this.id,
    required this.labelZh,
    required this.labelEn,
    required this.groupZh,
    required this.groupEn,
  });

  final String id;
  final String labelZh;
  final String labelEn;
  final String groupZh;
  final String groupEn;
}

const List<BlendModeSpec> kLayerBlendModes = [
  BlendModeSpec(id: 'normal', labelZh: '正常', labelEn: 'Normal', groupZh: '正常', groupEn: 'Normal'),
  // Darken
  BlendModeSpec(id: 'darken', labelZh: '变暗', labelEn: 'Darken', groupZh: '变暗', groupEn: 'Darken'),
  BlendModeSpec(id: 'multiply', labelZh: '正片叠底', labelEn: 'Multiply', groupZh: '变暗', groupEn: 'Darken'),
  BlendModeSpec(id: 'color_burn', labelZh: '颜色加深', labelEn: 'Color Burn', groupZh: '变暗', groupEn: 'Darken'),
  BlendModeSpec(id: 'linear_burn', labelZh: '线性加深', labelEn: 'Linear Burn', groupZh: '变暗', groupEn: 'Darken'),
  BlendModeSpec(id: 'darker_color', labelZh: '深色', labelEn: 'Darker Color', groupZh: '变暗', groupEn: 'Darken'),
  // Lighten & Glow
  BlendModeSpec(id: 'lighten', labelZh: '变亮', labelEn: 'Lighten', groupZh: '变亮', groupEn: 'Lighten'),
  BlendModeSpec(id: 'screen', labelZh: '滤色', labelEn: 'Screen', groupZh: '变亮', groupEn: 'Lighten'),
  BlendModeSpec(id: 'color_dodge', labelZh: '颜色减淡', labelEn: 'Color Dodge', groupZh: '变亮', groupEn: 'Lighten'),
  BlendModeSpec(id: 'linear_dodge', labelZh: '线性减淡 (添加)', labelEn: 'Linear Dodge (Add)', groupZh: '发光', groupEn: 'Glow'),
  BlendModeSpec(id: 'lighter_color', labelZh: '浅色', labelEn: 'Lighter Color', groupZh: '变亮', groupEn: 'Lighten'),
  BlendModeSpec(id: 'glow', labelZh: '发光 (加算发光)', labelEn: 'Glow (Add Glow)', groupZh: '发光', groupEn: 'Glow'),
  // Contrast
  BlendModeSpec(id: 'overlay', labelZh: '叠加', labelEn: 'Overlay', groupZh: '对比', groupEn: 'Contrast'),
  BlendModeSpec(id: 'soft_light', labelZh: '柔光', labelEn: 'Soft Light', groupZh: '对比', groupEn: 'Contrast'),
  BlendModeSpec(id: 'hard_light', labelZh: '强光', labelEn: 'Hard Light', groupZh: '对比', groupEn: 'Contrast'),
  BlendModeSpec(id: 'vivid_light', labelZh: '亮光', labelEn: 'Vivid Light', groupZh: '对比', groupEn: 'Contrast'),
  BlendModeSpec(id: 'linear_light', labelZh: '线性光', labelEn: 'Linear Light', groupZh: '对比', groupEn: 'Contrast'),
  BlendModeSpec(id: 'pin_light', labelZh: '点光', labelEn: 'Pin Light', groupZh: '对比', groupEn: 'Contrast'),
  BlendModeSpec(id: 'hard_mix', labelZh: '实色混合', labelEn: 'Hard Mix', groupZh: '对比', groupEn: 'Contrast'),
  // Inversion / Cancellation
  BlendModeSpec(id: 'difference', labelZh: '差值', labelEn: 'Difference', groupZh: '差值', groupEn: 'Invert'),
  BlendModeSpec(id: 'exclusion', labelZh: '排除', labelEn: 'Exclusion', groupZh: '差值', groupEn: 'Invert'),
  BlendModeSpec(id: 'subtract', labelZh: '减去', labelEn: 'Subtract', groupZh: '差值', groupEn: 'Invert'),
  BlendModeSpec(id: 'divide', labelZh: '划分', labelEn: 'Divide', groupZh: '差值', groupEn: 'Invert'),
  // Component (HSL/HSY)
  BlendModeSpec(id: 'hue', labelZh: '色相', labelEn: 'Hue', groupZh: '色彩', groupEn: 'Color'),
  BlendModeSpec(id: 'saturation', labelZh: '饱和度', labelEn: 'Saturation', groupZh: '色彩', groupEn: 'Color'),
  BlendModeSpec(id: 'color', labelZh: '颜色', labelEn: 'Color', groupZh: '色彩', groupEn: 'Color'),
  BlendModeSpec(id: 'luminosity', labelZh: '明度', labelEn: 'Luminosity', groupZh: '色彩', groupEn: 'Color'),
];

BlendModeSpec findBlendModeSpec(String id) {
  for (final s in kLayerBlendModes) {
    if (s.id == id) return s;
  }
  return kLayerBlendModes.first;
}

class PartItem {
  PartItem({
    required this.id,
    required this.name,
    required this.nameZh,
    required this.group,
    required this.zIndex,
    required this.visible,
    required this.opacity,
    this.blendMode = 'normal',
    this.clipBy,
  });

  final String id;
  final String name;
  final String nameZh;
  final String group;
  final double zIndex;
  bool visible;
  double opacity;
  String blendMode;
  final String? clipBy;

  factory PartItem.fromJson(Map<String, dynamic> j) => PartItem(
    id: (j['id'] ?? '').toString(),
    name: (j['name'] ?? j['id'] ?? '').toString(),
    nameZh: (j['nameZh'] ?? j['name'] ?? j['id'] ?? '').toString(),
    group: (j['group'] ?? 'body').toString(),
    zIndex: (j['zIndex'] as num?)?.toDouble() ?? 0,
    visible: j['visible'] != false,
    opacity: (j['opacity'] as num?)?.toDouble() ?? 1.0,
    blendMode: (j['blendMode'] is String && (j['blendMode'] as String).isNotEmpty)
        ? j['blendMode'] as String
        : 'normal',
    clipBy: j['clipBy']?.toString(),
  );

  Map<String, dynamic> toJson() => {
    'id': id,
    'name': name,
    'nameZh': nameZh,
    'group': group,
    'zIndex': zIndex,
    'visible': visible,
    'opacity': opacity,
    'blendMode': blendMode,
    if (clipBy != null) 'clipBy': clipBy,
  };
}

class PhysicsSettings {
  PhysicsSettings({
    this.enabled = true,
    this.hairStiffness = 1.0,
    this.hairDamping = 0.72,
    this.eyeJellyIntensity = 1.0,
    this.clothIntensity = 1.15,
    this.earBounce = 1.1,
    this.bustIntensity = 1.0,
    this.bustSoftness = 1.0,
    this.breathEnabled = true,
    this.breathSpeed = 1.0,
    this.breathAmp = 1.0,
    this.autoBlink = true,
    this.blinkInterval = 3.4,
    this.ledPulse = true,
    this.dragPhysicsStrength = 1.0,
  });

  bool enabled;
  double hairStiffness;
  double hairDamping;
  double eyeJellyIntensity;
  double clothIntensity;
  double earBounce;
  double bustIntensity;
  double bustSoftness;
  bool breathEnabled;
  double breathSpeed;
  double breathAmp;
  bool autoBlink;
  double blinkInterval;
  bool ledPulse;
  double dragPhysicsStrength;

  Map<String, dynamic> toJson() => {
    'enabled': enabled,
    'hairStiffness': hairStiffness,
    'hairDamping': hairDamping,
    'eyeJellyIntensity': eyeJellyIntensity,
    'clothIntensity': clothIntensity,
    'earBounce': earBounce,
    'bustIntensity': bustIntensity,
    'bustSoftness': bustSoftness,
    'breathEnabled': breathEnabled,
    'breathSpeed': breathSpeed,
    'breathAmp': breathAmp,
    'autoBlink': autoBlink,
    'blinkInterval': blinkInterval,
    'ledPulse': ledPulse,
    'dragPhysicsStrength': dragPhysicsStrength,
  };

  void applyPatch(Map<String, dynamic> j) {
    if (j['enabled'] is bool) enabled = j['enabled'] as bool;
    if (j['hairStiffness'] is num) hairStiffness = (j['hairStiffness'] as num).toDouble();
    if (j['hairDamping'] is num) hairDamping = (j['hairDamping'] as num).toDouble();
    if (j['eyeJellyIntensity'] is num) eyeJellyIntensity = (j['eyeJellyIntensity'] as num).toDouble();
    if (j['clothIntensity'] is num) clothIntensity = (j['clothIntensity'] as num).toDouble();
    if (j['earBounce'] is num) earBounce = (j['earBounce'] as num).toDouble();
    if (j['bustIntensity'] is num) bustIntensity = (j['bustIntensity'] as num).toDouble();
    if (j['bustSoftness'] is num) bustSoftness = (j['bustSoftness'] as num).toDouble();
    if (j['breathEnabled'] is bool) breathEnabled = j['breathEnabled'] as bool;
    if (j['breathSpeed'] is num) breathSpeed = (j['breathSpeed'] as num).toDouble();
    if (j['breathAmp'] is num) breathAmp = (j['breathAmp'] as num).toDouble();
    if (j['autoBlink'] is bool) autoBlink = j['autoBlink'] as bool;
    if (j['blinkInterval'] is num) blinkInterval = (j['blinkInterval'] as num).toDouble();
    if (j['ledPulse'] is bool) ledPulse = j['ledPulse'] as bool;
    if (j['dragPhysicsStrength'] is num) {
      dragPhysicsStrength = (j['dragPhysicsStrength'] as num).toDouble().clamp(0.0, 2.5);
    }
  }
}

const List<int> kTargetFpsPresets = [30, 60, 90, 120, 144, 240, 0];
const List<int> kMaxTextureSizePresets = [0, 4096, 2048, 1024];
const List<int> kDeformThreadPresets = [1, 2, 4, 0];

class ViewSettings {
  ViewSettings({
    this.zoom = 1.02,
    this.panX = 0.0,
    this.panY = 0.0,
    this.backdrop = BackdropMode.valance,
    this.showMeshWireframe = false,
    this.showSkeletonOverlay = false,
    this.head9AxisEnabled = true,
    this.gazeFollowCursor = true,
    this.renderPaused = false,
    this.bakeCoMovingStacks = true,
    this.staticCacheEnabled = true,
    this.staticCacheTier = 1,
    this.partialDeformTier = 1,
    this.trackingOptTier = 1,
    this.zeroSubmitSkip = true,
    this.resourceProfile = 'balanced',
    this.cpuPriority = 1,
    this.gpuPriority = 1,
    this.deformThreads = 0,
    this.renderScale = 1.0,
    this.targetFps = 60,
    this.maxTextureSize = 0,
  });

  double zoom;
  double panX;
  double panY;
  BackdropMode backdrop;
  bool showMeshWireframe;
  bool showSkeletonOverlay;
  bool head9AxisEnabled;
  bool gazeFollowCursor;
  bool renderPaused;
  bool bakeCoMovingStacks;
  bool staticCacheEnabled;
  int staticCacheTier;    // 0=off, 1=balanced (anti-thrash), 2=aggressive (4K)
  int partialDeformTier;  // 0=off (full every frame), 1=balanced (14-domain), 2=eco
  int trackingOptTier;    // 0=off (1:1 zero skip), 1=balanced, 2=eco
  bool zeroSubmitSkip;
  String resourceProfile; // low | balanced | high | custom
  int cpuPriority;        // 0=eco (BELOW_NORMAL+EcoQoS), 1=normal, 2=high
  int gpuPriority;        // 0=low (DXGI -4 game-safe), 1=normal (0), 2=high (+2)
  int deformThreads;      // 0=auto, 1=single-thread, 2, 4
  double renderScale;     // 0.75 / 0.85 / 1.0 (hardware DComp scaling)
  int targetFps;
  int maxTextureSize;

  void applyResourceProfile(String profile) {
    switch (profile) {
      case 'low':
        resourceProfile = 'low';
        cpuPriority = 0;        // BELOW_NORMAL + Win11 EcoQoS (yield to games)
        gpuPriority = 0;        // DXGI -4 + MaxLatency=1 (never fight game GPU queue)
        deformThreads = 1;      // Single-thread (zero worker core stealing)
        trackingOptTier = 2;    // Eco adaptive tracking
        partialDeformTier = 2;  // Eco 14-domain partial refresh
        zeroSubmitSkip = true;
        bakeCoMovingStacks = true;
        staticCacheTier = 1;
        staticCacheEnabled = true;
        renderScale = 0.75;     // 44% less GPU pixel fillrate while gaming
        targetFps = 60;
      case 'high':
        resourceProfile = 'high';
        cpuPriority = 2;        // ABOVE_NORMAL
        gpuPriority = 2;        // DXGI +2
        deformThreads = 0;      // Auto multi-thread
        trackingOptTier = 0;    // OFF: full 1:1 VTS/mouse sampling (zero skip!)
        partialDeformTier = 0;  // OFF: full 83-part every-frame deform
        zeroSubmitSkip = false; // Constant submit every frame
        bakeCoMovingStacks = true;
        staticCacheTier = 0;    // Single-pass direct draw (zero band capture bursts)
        staticCacheEnabled = false;
        renderScale = 1.0;
        if (targetFps > 0 && targetFps < 120) targetFps = 120;
      case 'balanced':
      default:
        resourceProfile = 'balanced';
        cpuPriority = 1;        // NORMAL
        gpuPriority = 1;        // DXGI 0 + MaxLatency=1
        deformThreads = 2;      // Light concurrency
        trackingOptTier = 1;    // Balanced adaptive tracking
        partialDeformTier = 1;  // Balanced 14-domain partial refresh
        zeroSubmitSkip = true;
        bakeCoMovingStacks = true;
        staticCacheTier = 1;    // Anti-thrash static cache
        staticCacheEnabled = true;
        renderScale = 1.0;
    }
  }

  Map<String, dynamic> toEngineJson({
    required String valanceBgHex,
    bool pureObsMode = false,
  }) {
    final bool transparent = !pureObsMode && backdrop == BackdropMode.transparent;
    final String bgHex = switch (backdrop) {
      BackdropMode.valance => valanceBgHex,
      BackdropMode.studio => '#F4F6FB',
      BackdropMode.dark => '#0E1526',
      BackdropMode.chroma => '#00B140',
      BackdropMode.transparent => pureObsMode ? '#00B140' : '#000000',
    };
    return {
      'zoom': zoom,
      'panX': panX,
      'panY': panY,
      'bgHex': bgHex,
      'transparent': transparent,
      'showMeshWireframe': showMeshWireframe,
      'showSkeletonOverlay': showSkeletonOverlay,
      'head9AxisEnabled': head9AxisEnabled,
      'renderPaused': renderPaused,
      'bakeCoMovingStacks': bakeCoMovingStacks,
      'staticCacheEnabled': staticCacheTier > 0,
      'staticCacheTier': staticCacheTier,
      'partialDeformTier': partialDeformTier,
      'trackingOptTier': trackingOptTier,
      'zeroSubmitSkip': zeroSubmitSkip,
      'resourceProfile': resourceProfile,
      'cpuPriority': cpuPriority,
      'gpuPriority': gpuPriority,
      'deformThreads': deformThreads,
      'renderScale': renderScale,
      'targetFps': targetFps,
      'maxTextureSize': maxTextureSize,
    };
  }

  Map<String, dynamic> toStatusJson() => {
    'zoom': double.parse(zoom.toStringAsFixed(3)),
    'panX': double.parse(panX.toStringAsFixed(3)),
    'panY': double.parse(panY.toStringAsFixed(3)),
    'backdrop': backdrop.name,
    'showMeshWireframe': showMeshWireframe,
    'showSkeletonOverlay': showSkeletonOverlay,
    'head9AxisEnabled': head9AxisEnabled,
    'gazeFollowCursor': gazeFollowCursor,
    'renderPaused': renderPaused,
    'bakeCoMovingStacks': bakeCoMovingStacks,
    'staticCacheEnabled': staticCacheTier > 0,
    'staticCacheTier': staticCacheTier,
    'partialDeformTier': partialDeformTier,
    'trackingOptTier': trackingOptTier,
    'zeroSubmitSkip': zeroSubmitSkip,
    'resourceProfile': resourceProfile,
    'cpuPriority': cpuPriority,
    'gpuPriority': gpuPriority,
    'deformThreads': deformThreads,
    'renderScale': renderScale,
    'targetFps': targetFps,
    'maxTextureSize': maxTextureSize,
  };
}

class ShaderSampleItem {
  const ShaderSampleItem({
    required this.id,
    required this.name,
    required this.description,
    required this.path,
    this.paramLabels = const ['Param 0', 'Param 1', 'Param 2', 'Param 3'],
    this.defaultParams = const [0.5, 0.5, 0.5, 0.5],
  });

  final String id;
  final String name;
  final String description;
  final String path;
  final List<String> paramLabels;
  final List<double> defaultParams;

  factory ShaderSampleItem.fromJson(Map<String, dynamic> j) {
    final labels = (j['paramLabels'] is List)
        ? (j['paramLabels'] as List).map((e) => e.toString()).toList()
        : const ['Param 0', 'Param 1', 'Param 2', 'Param 3'];
    final defs = (j['defaultParams'] is List)
        ? (j['defaultParams'] as List)
            .map((e) => (e is num) ? e.toDouble().clamp(0.0, 1.0) : 0.5)
            .toList()
        : const [0.5, 0.5, 0.5, 0.5];
    while (labels.length < 4) {
      labels.add('Param ${labels.length}');
    }
    while (defs.length < 4) {
      defs.add(0.5);
    }
    return ShaderSampleItem(
      id: (j['id'] ?? '').toString(),
      name: (j['name'] ?? j['id'] ?? '').toString(),
      description: (j['description'] ?? '').toString(),
      path: (j['path'] ?? '').toString(),
      paramLabels: labels.take(4).toList(growable: false),
      defaultParams: defs.take(4).toList(growable: false),
    );
  }

  Map<String, dynamic> toJson() => {
    'id': id,
    'name': name,
    'description': description,
    'path': path,
    'paramLabels': paramLabels,
    'defaultParams': defaultParams,
  };
}

class PostFxSettings {
  PostFxSettings({
    this.enabled = false,
    this.active = false,
    this.applyToObs = true,
    this.preset = 'none',
    this.intensity = 1.0,
    this.bloomIntensity = 0.0,
    this.bloomThreshold = 0.72,
    this.bloomRadius = 1.25,
    this.outlineWidth = 0.0,
    this.outlineGlow = 0.0,
    this.outlineHex = '#24DCE6',
    this.chromaticAberration = 0.0,
    this.scanlineIntensity = 0.0,
    this.vignette = 0.0,
    this.saturation = 1.0,
    this.contrast = 1.0,
    this.temperature = 0.0,
    this.grain = 0.0,
    this.halftone = 0.0,
    this.customShaderPath = '',
    this.customShaderLoaded = false,
    this.customShaderName = '',
    this.customShaderError = '',
    this.customShaderReloadCount = 0,
    List<double>? customParams,
    List<String>? customParamLabels,
    this.samples = const [],
  })  : customParams = customParams ?? [0.5, 0.5, 0.5, 0.5],
        customParamLabels = customParamLabels ?? ['Param 0', 'Param 1', 'Param 2', 'Param 3'];

  bool enabled;
  bool active;
  bool applyToObs;
  String preset;
  double intensity;
  double bloomIntensity;
  double bloomThreshold;
  double bloomRadius;
  double outlineWidth;
  double outlineGlow;
  String outlineHex;
  double chromaticAberration;
  double scanlineIntensity;
  double vignette;
  double saturation;
  double contrast;
  double temperature;
  double grain;
  double halftone;
  String customShaderPath;
  bool customShaderLoaded;
  String customShaderName;
  String customShaderError;
  int customShaderReloadCount;
  List<double> customParams;
  List<String> customParamLabels;
  List<ShaderSampleItem> samples;

  bool get isCustomShaderActive => customShaderPath.isNotEmpty && customShaderLoaded;

  void applyNativeJson(Map<String, dynamic> j) {
    if (j['enabled'] is bool) enabled = j['enabled'] as bool;
    if (j['active'] is bool) active = j['active'] as bool;
    if (j['applyToObs'] is bool) applyToObs = j['applyToObs'] as bool;
    if (j['preset'] is String) preset = j['preset'] as String;
    if (j['intensity'] is num) intensity = (j['intensity'] as num).toDouble();
    if (j['bloomIntensity'] is num) bloomIntensity = (j['bloomIntensity'] as num).toDouble();
    if (j['bloomThreshold'] is num) bloomThreshold = (j['bloomThreshold'] as num).toDouble();
    if (j['bloomRadius'] is num) bloomRadius = (j['bloomRadius'] as num).toDouble();
    if (j['outlineWidth'] is num) outlineWidth = (j['outlineWidth'] as num).toDouble();
    if (j['outlineGlow'] is num) outlineGlow = (j['outlineGlow'] as num).toDouble();
    if (j['outlineHex'] is String) outlineHex = j['outlineHex'] as String;
    if (j['chromaticAberration'] is num) chromaticAberration = (j['chromaticAberration'] as num).toDouble();
    if (j['scanlineIntensity'] is num) scanlineIntensity = (j['scanlineIntensity'] as num).toDouble();
    if (j['vignette'] is num) vignette = (j['vignette'] as num).toDouble();
    if (j['saturation'] is num) saturation = (j['saturation'] as num).toDouble();
    if (j['contrast'] is num) contrast = (j['contrast'] as num).toDouble();
    if (j['temperature'] is num) temperature = (j['temperature'] as num).toDouble();
    if (j['grain'] is num) grain = (j['grain'] as num).toDouble();
    if (j['halftone'] is num) halftone = (j['halftone'] as num).toDouble();
    if (j['customShaderPath'] is String) customShaderPath = j['customShaderPath'] as String;
    if (j['customShaderLoaded'] is bool) customShaderLoaded = j['customShaderLoaded'] as bool;
    if (j['customShaderName'] is String) customShaderName = j['customShaderName'] as String;
    if (j['customShaderError'] is String) customShaderError = j['customShaderError'] as String;
    if (j['customShaderReloadCount'] is num) {
      customShaderReloadCount = (j['customShaderReloadCount'] as num).toInt();
    }
    if (j['customParams'] is List) {
      final list = (j['customParams'] as List)
          .map((e) => (e is num) ? e.toDouble().clamp(0.0, 1.0) : 0.5)
          .toList();
      while (list.length < 4) {
        list.add(0.5);
      }
      customParams = list.take(4).toList();
    }
    if (j['customParamLabels'] is List) {
      final labels = (j['customParamLabels'] as List).map((e) => e.toString()).toList();
      while (labels.length < 4) {
        labels.add('Param ${labels.length}');
      }
      customParamLabels = labels.take(4).toList();
    }
    if (j['samples'] is List) {
      samples = (j['samples'] as List)
          .whereType<Map<String, dynamic>>()
          .map(ShaderSampleItem.fromJson)
          .toList(growable: false);
    }
  }

  Map<String, dynamic> toStatusJson() => {
    'enabled': enabled,
    'active': active,
    'applyToObs': applyToObs,
    'preset': preset,
    'intensity': double.parse(intensity.toStringAsFixed(3)),
    'bloomIntensity': double.parse(bloomIntensity.toStringAsFixed(3)),
    'bloomThreshold': double.parse(bloomThreshold.toStringAsFixed(3)),
    'bloomRadius': double.parse(bloomRadius.toStringAsFixed(3)),
    'outlineWidth': double.parse(outlineWidth.toStringAsFixed(2)),
    'outlineGlow': double.parse(outlineGlow.toStringAsFixed(2)),
    'outlineHex': outlineHex,
    'chromaticAberration': double.parse(chromaticAberration.toStringAsFixed(2)),
    'scanlineIntensity': double.parse(scanlineIntensity.toStringAsFixed(3)),
    'vignette': double.parse(vignette.toStringAsFixed(3)),
    'saturation': double.parse(saturation.toStringAsFixed(3)),
    'contrast': double.parse(contrast.toStringAsFixed(3)),
    'temperature': double.parse(temperature.toStringAsFixed(3)),
    'grain': double.parse(grain.toStringAsFixed(3)),
    'halftone': double.parse(halftone.toStringAsFixed(3)),
    'customShaderPath': customShaderPath,
    'customShaderLoaded': customShaderLoaded,
    'customShaderName': customShaderName,
    'customShaderError': customShaderError,
    'customShaderReloadCount': customShaderReloadCount,
    'customParams': customParams,
    'customParamLabels': customParamLabels,
    'samples': samples.map((s) => s.toJson()).toList(),
  };
}

class ObsSettings {
  ObsSettings({
    this.spoutEnabled = false,
    this.spoutActive = false,
    this.spoutSenderName = 'QiTide LangRig Studio',
    this.cleanWindowOpen = false,
    this.width = 1080,
    this.height = 1080,
    this.backdrop = 'transparent',
    this.alwaysOnTop = false,
    this.clickThrough = false,
    this.followStudioView = true,
    this.zoom = 1.02,
    this.panX = 0.0,
    this.panY = 0.0,
    this.pureObsMode = false,
  });

  bool spoutEnabled;
  bool spoutActive;
  String spoutSenderName;
  bool cleanWindowOpen;
  int width;
  int height;
  String backdrop; // transparent | chromaGreen | chromaBlue | dark | #RRGGBB
  bool alwaysOnTop;
  bool clickThrough;
  bool followStudioView;
  double zoom;
  double panX;
  double panY;
  bool pureObsMode;

  void applyNativeJson(Map<String, dynamic> j) {
    if (j['spoutEnabled'] is bool) spoutEnabled = j['spoutEnabled'] as bool;
    if (j['spoutActive'] is bool) spoutActive = j['spoutActive'] as bool;
    if (j['spoutSenderName'] is String && (j['spoutSenderName'] as String).isNotEmpty) {
      spoutSenderName = j['spoutSenderName'] as String;
    }
    if (j['cleanWindowOpen'] is bool) cleanWindowOpen = j['cleanWindowOpen'] as bool;
    if (j['width'] is num) width = (j['width'] as num).toInt().clamp(160, 3840);
    if (j['height'] is num) height = (j['height'] as num).toInt().clamp(160, 2160);
    if (j['backdrop'] is String && (j['backdrop'] as String).isNotEmpty) {
      backdrop = j['backdrop'] as String;
    }
    if (j['alwaysOnTop'] is bool) alwaysOnTop = j['alwaysOnTop'] as bool;
    if (j['clickThrough'] is bool) clickThrough = j['clickThrough'] as bool;
    if (j['followStudioView'] is bool) {
      followStudioView = j['followStudioView'] as bool;
    }
    if (j['zoom'] is num) zoom = (j['zoom'] as num).toDouble().clamp(0.35, 3.0);
    if (j['panX'] is num) panX = (j['panX'] as num).toDouble().clamp(-1.5, 1.5);
    if (j['panY'] is num) panY = (j['panY'] as num).toDouble().clamp(-1.5, 1.5);
  }

  void applyPatch(Map<String, dynamic> j) {
    applyNativeJson(j);
    if (j['pureObsMode'] is bool) pureObsMode = j['pureObsMode'] as bool;
  }

  Map<String, dynamic> toEngineJson() => {
    'spoutEnabled': spoutEnabled,
    'spoutSenderName': spoutSenderName,
    'cleanWindowOpen': cleanWindowOpen,
    'width': width,
    'height': height,
    'backdrop': backdrop,
    'alwaysOnTop': alwaysOnTop,
    'clickThrough': clickThrough,
    'followStudioView': followStudioView,
    'zoom': zoom,
    'panX': panX,
    'panY': panY,
  };

  Map<String, dynamic> toStatusJson({required String browserSourceUrl}) => {
    ...toEngineJson(),
    'spoutActive': spoutActive,
    'pureObsMode': pureObsMode,
    'browserSourceUrl': browserSourceUrl,
  };
}

class VtsConfig {
  VtsConfig({
    this.mirror = true,
    this.smoothing = 0.35,
    this.headSensitivity = 1.15,
    this.eyeSensitivity = 1.15,
    this.mouthSensitivity = 1.15,
  });

  bool mirror;
  double smoothing;
  double headSensitivity;
  double eyeSensitivity;
  double mouthSensitivity;

  Map<String, dynamic> toJson() => {
    'mirror': mirror,
    'smoothing': smoothing,
    'headSensitivity': headSensitivity,
    'eyeSensitivity': eyeSensitivity,
    'mouthSensitivity': mouthSensitivity,
  };
}

class KinematicsSettings {
  KinematicsSettings({
    this.neckRollFollow = 0.08,
    this.neckOverTabRoll = 0.12,
    this.neckFollowX = 0.025,
    this.neckUprightOnBodyRoll = 1.0,
    this.neckPitchLengthScale = 0.08,
    this.neckCollarPinned = true,
    this.headRollScale = 0.65,
    this.headNoseProfileShadow = true,
    this.headFaceTurnPlaneShade = true,
    this.hairBackGravityRelax = 0.80,
    this.hairSideGravityRelax = 0.58,
    this.hairChestDarkConstantWidth = true,
    this.mouthTongueOutMinOpen = 0.30,
    this.mouthNoTeeth = true,
    this.eyesOverBangsLashAlpha = 0.28,
    this.eyesOverBangsBrowAlpha = 0.68,
  });

  double neckRollFollow;
  double neckOverTabRoll;
  double neckFollowX;
  double neckUprightOnBodyRoll;
  double neckPitchLengthScale;
  bool neckCollarPinned;
  double headRollScale;
  bool headNoseProfileShadow;
  bool headFaceTurnPlaneShade;
  double hairBackGravityRelax;
  double hairSideGravityRelax;
  bool hairChestDarkConstantWidth;
  double mouthTongueOutMinOpen;
  bool mouthNoTeeth;
  double eyesOverBangsLashAlpha;
  double eyesOverBangsBrowAlpha;

  void loadFromRigJson(Map<String, dynamic> rig) {
    final kin = rig['kinematics'];
    if (kin is! Map<String, dynamic>) return;
    final neck = kin['neck'] as Map<String, dynamic>?;
    if (neck != null) {
      neckRollFollow = (neck['rollFollow'] as num?)?.toDouble() ?? neckRollFollow;
      neckOverTabRoll = (neck['overTabRoll'] as num?)?.toDouble() ?? neckOverTabRoll;
      neckFollowX = (neck['followX'] as num?)?.toDouble() ?? neckFollowX;
      neckUprightOnBodyRoll =
          (neck['uprightOnBodyRoll'] as num?)?.toDouble() ?? neckUprightOnBodyRoll;
      neckPitchLengthScale =
          (neck['pitchLengthScale'] as num?)?.toDouble() ?? neckPitchLengthScale;
      if (neck['collarPinned'] is bool) neckCollarPinned = neck['collarPinned'] as bool;
    }
    final head = kin['head'] as Map<String, dynamic>?;
    if (head != null) {
      headRollScale = (head['rollScale'] as num?)?.toDouble() ?? headRollScale;
      if (head['noseProfileShadow'] is bool) {
        headNoseProfileShadow = head['noseProfileShadow'] as bool;
      }
      if (head['faceTurnPlaneShade'] is bool) {
        headFaceTurnPlaneShade = head['faceTurnPlaneShade'] as bool;
      }
    }
    final hair = kin['hair'] as Map<String, dynamic>?;
    if (hair != null) {
      hairBackGravityRelax =
          (hair['backGravityRelax'] as num?)?.toDouble() ?? hairBackGravityRelax;
      hairSideGravityRelax =
          (hair['sideGravityRelax'] as num?)?.toDouble() ?? hairSideGravityRelax;
      if (hair['chestDarkConstantWidth'] is bool) {
        hairChestDarkConstantWidth = hair['chestDarkConstantWidth'] as bool;
      }
    }
    final mouth = kin['mouth'] as Map<String, dynamic>?;
    if (mouth != null) {
      mouthTongueOutMinOpen =
          (mouth['tongueOutMinOpen'] as num?)?.toDouble() ?? mouthTongueOutMinOpen;
      if (mouth['noTeeth'] is bool) mouthNoTeeth = mouth['noTeeth'] as bool;
    }
    final eyes = kin['eyes'] as Map<String, dynamic>?;
    if (eyes != null) {
      eyesOverBangsLashAlpha =
          (eyes['overBangsLashAlpha'] as num?)?.toDouble() ?? eyesOverBangsLashAlpha;
      eyesOverBangsBrowAlpha =
          (eyes['overBangsBrowAlpha'] as num?)?.toDouble() ?? eyesOverBangsBrowAlpha;
    }
  }
}

class ControlLogEntry {
  const ControlLogEntry({
    required this.timestamp,
    required this.method,
    required this.path,
    required this.statusCode,
    required this.summary,
  });

  final DateTime timestamp;
  final String method;
  final String path;
  final int statusCode;
  final String summary;
}

class BoundedLogQueue<T> {
  BoundedLogQueue(this.maxEntries);

  final int maxEntries;
  final ListQueue<T> _items = ListQueue<T>();

  List<T> get items => _items.toList(growable: false);

  void add(T entry) {
    _items.addFirst(entry);
    while (_items.length > maxEntries) {
      _items.removeLast();
    }
  }

  void clear() => _items.clear();
}
