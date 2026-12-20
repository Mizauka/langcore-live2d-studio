import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:qitide_studio/main.dart';
import 'package:qitide_studio/state/studio_controller.dart';

void main() {
  testWidgets('QiTideStudioApp renders Valance workbench and navigates all tabs cleanly',
      (WidgetTester tester) async {
    tester.view.physicalSize = const Size(1440, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(() {
      tester.view.resetPhysicalSize();
      tester.view.resetDevicePixelRatio();
    });

    final ctrl = StudioController(autoStartControlServer: false);
    addTearDown(ctrl.dispose);

    await tester.pumpWidget(QiTideStudioApp(controller: ctrl));
    await tester.pumpAndSettle();

    // Titlebar & Statusbar brand
    expect(find.text('QITIDE'), findsOneWidget);
    expect(find.text('LANGRIG STUDIO'), findsOneWidget);
    expect(find.text('LANGRIG v1'), findsOneWidget);

    // Default left panel: Expressions & Independent Ears/Tail
    expect(find.text('表情与耳尾控制'), findsOneWidget);
    expect(find.text('独立兽耳控制'), findsOneWidget);
    expect(find.text('独立尾巴控制'), findsOneWidget);

    // Switch across every left activity section programmatically & verify no overflow
    for (final section in [
      'params',
      'parts',
      'kinematics',
      'tracking',
      'obs',
      'mcp',
      'settings',
      'expressions',
    ]) {
      ctrl.selectLeftSection(section);
      if (!ctrl.leftVisible) ctrl.toggleLeftPanel();
      await tester.pumpAndSettle();
      expect(tester.takeException(), isNull);
    }

    // Verify Pure OBS Mode toggle hides/restores workbench chrome cleanly
    ctrl.togglePureObsMode(true);
    await tester.pumpAndSettle();
    expect(tester.takeException(), isNull);
    expect(find.text('QITIDE'), findsNothing);
    ctrl.togglePureObsMode(false);
    await tester.pumpAndSettle();
    expect(tester.takeException(), isNull);
    expect(find.text('QITIDE'), findsOneWidget);

    // Switch right inspector tabs
    for (final tab in ['view', 'logs', 'physics']) {
      ctrl.selectRightTab(tab);
      await tester.pumpAndSettle();
      expect(tester.takeException(), isNull);
    }
  });
}
