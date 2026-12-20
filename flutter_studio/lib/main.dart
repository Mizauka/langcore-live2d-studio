import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import 'services/window_bridge.dart';
import 'state/studio_controller.dart';
import 'ui/studio_shell.dart';

const List<String> _studioFontFallback = [
  'PingFang SC',
  'HarmonyOS Sans SC',
  'Noto Sans SC',
  'Microsoft YaHei UI',
  'Segoe UI',
  'sans-serif',
];

void main(List<String> args) {
  WidgetsFlutterBinding.ensureInitialized();
  final port = resolveInitialControlPort(args);
  runApp(QiTideStudioApp(controlPort: port));
}

class QiTideStudioApp extends StatefulWidget {
  const QiTideStudioApp({
    super.key,
    this.controlPort = 17355,
    this.controller,
  });

  final int controlPort;
  final StudioController? controller;

  @override
  State<QiTideStudioApp> createState() => _QiTideStudioAppState();
}

class _QiTideStudioAppState extends State<QiTideStudioApp>
    with WidgetsBindingObserver {
  late final StudioController _controller;
  bool _ownsController = false;

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    if (widget.controller != null) {
      _controller = widget.controller!;
    } else {
      _controller = StudioController(controlPort: widget.controlPort);
      _ownsController = true;
    }
    _controller.theme.updatePlatformBrightness(
      WidgetsBinding.instance.platformDispatcher.platformBrightness,
    );
    unawaited(_controller.initialize());
  }

  @override
  void didChangePlatformBrightness() {
    _controller.theme.updatePlatformBrightness(
      WidgetsBinding.instance.platformDispatcher.platformBrightness,
    );
  }

  @override
  void dispose() {
    WidgetsBinding.instance.removeObserver(this);
    if (_ownsController) {
      _controller.dispose();
    }
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return StudioScope(
      controller: _controller,
      child: ListenableBuilder(
        listenable: Listenable.merge([
          _controller.theme,
          _controller.locale,
        ]),
        builder: (context, _) {
          final tokens = _controller.theme.tokens;
          final baseTheme = _controller.theme.materialTheme;
          final themed = baseTheme.copyWith(
            textTheme: baseTheme.textTheme.apply(
              fontFamilyFallback: _studioFontFallback,
            ),
          );

          if (WindowBridge.isSupported) {
            WindowBridge.ensureInitialized();
            unawaited(
              WindowBridge.syncTheme(
                isDark: _controller.theme.resolvedTheme == VlResolvedTheme.dark,
                backgroundColor: tokens.bgBase,
              ),
            );
          }

          return MaterialApp(
            title: 'QiTide LangRig Studio',
            debugShowCheckedModeBanner: false,
            theme: themed,
            scrollBehavior: const VlScrollBehavior(),
            builder: (context, child) {
              final width = MediaQuery.sizeOf(context).width;
              return VlThemeRippleHost(
                controller: _controller.theme,
                child: VlScaleScope(
                  scale: VlScaleMetrics.fromWidth(width),
                  child: child ?? const SizedBox.shrink(),
                ),
              );
            },
            home: const StudioShell(),
          );
        },
      ),
    );
  }
}
