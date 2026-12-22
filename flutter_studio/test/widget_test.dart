import 'dart:io';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:qitide_studio/main.dart';
import 'package:qitide_studio/models/studio_models.dart';
import 'package:qitide_studio/services/model_importer_service.dart';
import 'package:qitide_studio/services/studio_prefs_store.dart';
import 'package:qitide_studio/state/studio_controller.dart';

void main() {
  testWidgets(
      'QiTideStudioApp renders Valance workbench, navigates all tabs cleanly, and exits Pure OBS Mode via Esc & F11',
      (WidgetTester tester) async {
    tester.view.physicalSize = const Size(1440, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(() {
      tester.view.resetPhysicalSize();
      tester.view.resetDevicePixelRatio();
    });

    final ctrl = StudioController(
      autoStartControlServer: false,
      prefsStore: StudioPrefsStore.memoryOnly(),
    );
    addTearDown(ctrl.dispose);

    await tester.pumpWidget(QiTideStudioApp(controller: ctrl));
    await tester.pumpAndSettle();

    // Titlebar & Statusbar brand
    expect(find.text('QITIDE'), findsOneWidget);
    expect(find.text('LANGRIG STUDIO'), findsOneWidget);
    expect(find.text('LANGRIG v1'), findsOneWidget);

    // Default left panel: Expressions & Motions (no hardcoded QiTide ears/tail until a model with ear/tail params loads)
    expect(find.text('表情与动作'), findsOneWidget);
    expect(find.text('独立兽耳控制'), findsNothing);
    expect(find.text('独立尾巴控制'), findsNothing);

    // Populate a mock imported .moc3 model with real expressions & motions and verify dynamic rendering
    ctrl.modelExpressions = const [
      ExpressionItem(id: 'default', name: 'Default', nameZh: '默认'),
      ExpressionItem(id: 'eyeslove', name: 'EyesLove', nameZh: 'EyesLove'),
      ExpressionItem(id: 'signangry', name: 'SignAngry', nameZh: 'SignAngry'),
    ];
    ctrl.modelMotions = const [
      MotionItem(id: 'idle_2', name: 'Idle_2', group: 'Idle', duration: 11.98, loop: true),
      MotionItem(id: 'love', name: 'Love', group: 'animations', duration: 1.98, loop: false),
    ];
    ctrl.notifyListeners();
    await tester.pumpAndSettle();
    expect(find.text('EyesLove'), findsOneWidget);
    expect(find.text('SignAngry'), findsOneWidget);
    expect(find.text('配套动作 (.motion3)'), findsOneWidget);
    expect(find.textContaining('Idle_2'), findsOneWidget);
    expect(find.text('开心微笑'), findsNothing);

    // Switch across every left activity section programmatically & verify no overflow
    for (final section in [
      'params',
      'parts',
      'kinematics',
      'tracking',
      'postfx',
      'obs',
      'mcp',
      'extensions',
      'perf',
      'settings',
      'expressions',
    ]) {
      ctrl.selectLeftSection(section);
      if (!ctrl.leftVisible) ctrl.toggleLeftPanel();
      await tester.pumpAndSettle();
      expect(tester.takeException(), isNull);
      if (section == 'perf') {
        ctrl.setPerfSubTab('tuning');
        await tester.pumpAndSettle();
        expect(tester.takeException(), isNull);
        ctrl.setPerfSubTab('monitor');
        await tester.pumpAndSettle();
        expect(tester.takeException(), isNull);
      }
    }

    // Enter Pure OBS Mode via the actual UI button (unmounting VlWorkbenchShell & focused button!)
    // and verify global HardwareKeyboard Esc and F11 both exit cleanly!
    ctrl.selectLeftSection('obs');
    if (!ctrl.leftVisible) ctrl.toggleLeftPanel();
    await tester.pumpAndSettle();
    await tester.tap(find.text('进入主窗口纯净模式 (F11)'));
    await tester.pumpAndSettle();
    expect(ctrl.obs.pureObsMode, isTrue);
    expect(find.text('QITIDE'), findsNothing);

    // Exit Pure OBS Mode with Escape
    await tester.sendKeyDownEvent(LogicalKeyboardKey.escape);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.escape);
    await tester.pumpAndSettle();
    expect(ctrl.obs.pureObsMode, isFalse);
    expect(find.text('QITIDE'), findsOneWidget);

    // Toggle Pure OBS Mode ON then OFF with F11
    await tester.sendKeyDownEvent(LogicalKeyboardKey.f11);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.f11);
    await tester.pumpAndSettle();
    expect(ctrl.obs.pureObsMode, isTrue);

    await tester.sendKeyDownEvent(LogicalKeyboardKey.f11);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.f11);
    await tester.pumpAndSettle();
    expect(ctrl.obs.pureObsMode, isFalse);

    // Switch right inspector tabs (including embedded Agent Deck in Workspace mode)
    for (final tab in ['view', 'agent', 'logs', 'physics']) {
      ctrl.selectRightTab(tab);
      await tester.pumpAndSettle();
      expect(tester.takeException(), isNull);
    }
  });

  testWidgets('VTS iOS IP address, port, recent IPs, and target FPS persist across restarts',
      (WidgetTester tester) async {
    tester.view.physicalSize = const Size(1440, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(() {
      tester.view.resetPhysicalSize();
      tester.view.resetDevicePixelRatio();
    });

    final tmpDir = Directory.systemTemp.createTempSync('qitide_prefs_test_');
    addTearDown(() {
      if (tmpDir.existsSync()) {
        tmpDir.deleteSync(recursive: true);
      }
    });
    final prefsFile = File('${tmpDir.path}${Platform.pathSeparator}studio_prefs.json');

    // Session 1: save VTS IP + port + FPS
    await tester.runAsync(() async {
      final ctrl1 = StudioController(
        autoStartControlServer: false,
        prefsStore: StudioPrefsStore(fileOverride: prefsFile),
      );
      await ctrl1.initialize();
      await ctrl1.applyResourceProfile('low');
      await ctrl1.setTrackingOptTier(0); // Custom override: keep Low game-safe QoS, disable VTS skip!
      await ctrl1.setTargetFps(120);
      await ctrl1.connectVts('192.168.31.188', 21415);
      ctrl1.dispose();
    });

    expect(prefsFile.existsSync(), isTrue);

    // Session 2: fresh controller restores saved VTS IP, port, recent list, FPS & QoS/tuning automatically
    final ctrl2 = StudioController(
      autoStartControlServer: false,
      prefsStore: StudioPrefsStore(fileOverride: prefsFile),
    );
    addTearDown(ctrl2.dispose);
    await tester.runAsync(() => ctrl2.initialize());

    expect(ctrl2.vtsIpDraft, '192.168.31.188');
    expect(ctrl2.vtsPortDraft, 21415);
    expect(ctrl2.vtsRecentIps, contains('192.168.31.188'));
    expect(ctrl2.view.targetFps, 120);
    expect(ctrl2.view.resourceProfile, 'custom');
    expect(ctrl2.view.cpuPriority, 0);
    expect(ctrl2.view.gpuPriority, 0);
    expect(ctrl2.view.deformThreads, 1);
    expect(ctrl2.view.trackingOptTier, 0);
    expect(ctrl2.view.partialDeformTier, 2);

    // Verify TrackingPanel displays the remembered IP & recent chip immediately
    ctrl2.selectLeftSection('tracking');
    if (!ctrl2.leftVisible) ctrl2.toggleLeftPanel();
    await tester.pumpWidget(QiTideStudioApp(controller: ctrl2));
    await tester.pumpAndSettle();
    expect(find.text('192.168.31.188'), findsWidgets);
    expect(find.text('已自动记忆'), findsOneWidget);
  });

  testWidgets('Import Model Dialog opens cleanly and detectModelFormat recognizes .inx / .inp / .moc3 / Spine / .psd',
      (WidgetTester tester) async {
    expect(detectModelFormat('foo/bar.l2rig.json'), ModelSourceFormat.langRig);
    expect(detectModelFormat('foo/puppet.inx'), ModelSourceFormat.inochi);
    expect(detectModelFormat('foo/puppet.inp'), ModelSourceFormat.inochi);
    expect(detectModelFormat('foo/Hiyori.model3.json'), ModelSourceFormat.cubismMoc3);
    expect(detectModelFormat('foo/Hiyori.moc3'), ModelSourceFormat.cubismMoc3);
    expect(detectModelFormat('foo/hero.atlas'), ModelSourceFormat.spine);
    expect(detectModelFormat('foo/avatar.psd'), ModelSourceFormat.psd);

    final tmpDir = Directory.systemTemp.createTempSync('qitide_fmt_test_');
    addTearDown(() {
      if (tmpDir.existsSync()) tmpDir.deleteSync(recursive: true);
    });
    final spineJson = File('${tmpDir.path}${Platform.pathSeparator}hero.json');
    spineJson.writeAsStringSync('{"skeleton":{"spine":"4.2"},"bones":[{"name":"root"}],"slots":[]}');
    expect(detectModelFormat(spineJson.path), ModelSourceFormat.spine);

    tester.view.physicalSize = const Size(1440, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(() {
      tester.view.resetPhysicalSize();
      tester.view.resetDevicePixelRatio();
    });

    final ctrl = StudioController(
      autoStartControlServer: false,
      prefsStore: StudioPrefsStore.memoryOnly(),
    );
    addTearDown(ctrl.dispose);

    await tester.pumpWidget(QiTideStudioApp(controller: ctrl));
    await tester.pumpAndSettle();

    // Open Import Dialog via the stage toolbar button
    await tester.tap(find.text('导入'));
    await tester.pumpAndSettle();
    expect(find.text('导入模型 / 模型库'), findsOneWidget);
    expect(find.text('Inochi2D .inx / .inp (开放标准)'), findsOneWidget);
    expect(find.text('Live2D .moc3 / .model3.json (只读迁移)'), findsOneWidget);
    expect(find.text('Spine .json / .atlas'), findsOneWidget);
    expect(find.text('Photoshop .psd'), findsOneWidget);
    expect(tester.takeException(), isNull);

    // Close dialog cleanly
    await tester.tap(find.text('取消'));
    await tester.pumpAndSettle();
    expect(find.text('导入模型 / 模型库'), findsNothing);

    // Open Export Model Dialog (Inochi2D + auto-discovered local exporter plugins)
    await tester.tap(find.text('导出 .inx'));
    await tester.pumpAndSettle();
    expect(find.text('导出模型 · Inochi2D (.inx / .inp)'), findsOneWidget);
    expect(find.text('导出目标与本地插件'), findsOneWidget);
    expect(find.text('.inx (Inochi Creator 工程)'), findsOneWidget);
    expect(tester.takeException(), isNull);

    await tester.tap(find.text('关闭'));
    await tester.pumpAndSettle();
    expect(find.text('导出模型 · Inochi2D (.inx / .inp)'), findsNothing);
  });

  testWidgets('3-Mode Shell switches seamlessly across Stage, Workspace, and Agent with Extensions center',
      (WidgetTester tester) async {
    tester.view.physicalSize = const Size(1440, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(() {
      tester.view.resetPhysicalSize();
      tester.view.resetDevicePixelRatio();
    });

    final ctrl = StudioController(
      autoStartControlServer: false,
      prefsStore: StudioPrefsStore.memoryOnly(),
    );
    addTearDown(ctrl.dispose);

    await tester.pumpWidget(QiTideStudioApp(controller: ctrl));
    await tester.pumpAndSettle();

    // Default Workspace mode renders Extensions tab cleanly
    expect(ctrl.shellMode, StudioShellMode.workspace);
    ctrl.selectLeftSection('extensions');
    if (!ctrl.leftVisible) ctrl.toggleLeftPanel();
    await tester.pumpAndSettle();
    expect(find.text('扩展与插件中心'), findsOneWidget);
    expect(tester.takeException(), isNull);

    // Switch to Stage mode (compact broadcast layout + StageControlBar)
    ctrl.setShellMode(StudioShellMode.stage);
    await tester.pumpAndSettle();
    expect(find.text('纯净舞台 (F11)'), findsOneWidget);
    expect(find.text('扩展与插件中心'), findsNothing);
    expect(tester.takeException(), isNull);

    // Switch to Agent mode (Stage + AgentDashboardPanel)
    ctrl.setShellMode(StudioShellMode.agent);
    await tester.pumpAndSettle();
    expect(find.text('Agent 智能体表演与编排台'), findsOneWidget);
    expect(find.text('语义状态机'), findsOneWidget);
    expect(find.text('事件触发路由 (弹幕 / LLM / Webhook)'), findsOneWidget);
    expect(tester.takeException(), isNull);

    // Switch back to Workspace via Ctrl+2
    await tester.sendKeyDownEvent(LogicalKeyboardKey.controlLeft);
    await tester.sendKeyDownEvent(LogicalKeyboardKey.digit2);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.digit2);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.controlLeft);
    await tester.pumpAndSettle();
    expect(ctrl.shellMode, StudioShellMode.workspace);
    expect(tester.takeException(), isNull);
  });
}
