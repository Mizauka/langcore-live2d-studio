import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:valance_ui/valance_ui.dart';

import '../../state/studio_controller.dart';

class TrackingPanel extends StatefulWidget {
  const TrackingPanel({super.key});

  @override
  State<TrackingPanel> createState() => _TrackingPanelState();
}

class _TrackingPanelState extends State<TrackingPanel> {
  late final TextEditingController _ipCtrl;
  late final TextEditingController _portCtrl;
  bool _syncedInitial = false;
  bool _userEditedIp = false;
  bool _userEditedPort = false;

  @override
  void initState() {
    super.initState();
    _ipCtrl = TextEditingController();
    _portCtrl = TextEditingController(text: '21412');
  }

  @override
  void dispose() {
    _ipCtrl.dispose();
    _portCtrl.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final ctrl = StudioScope.of(context);
    if ((!_syncedInitial || (!_userEditedIp && _ipCtrl.text.isEmpty)) &&
        ctrl.vtsIpDraft.isNotEmpty) {
      _ipCtrl.text = ctrl.vtsIpDraft;
      if (!_userEditedPort) {
        _portCtrl.text = '${ctrl.vtsPortDraft}';
      }
      _syncedInitial = true;
    }

    final vts = ctrl.vtsStatus;
    final cfg = ctrl.vtsConfig;
    final t = context.vl;
    final scale = context.vlScale;

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        VlPanelHeader(
          title: ctrl.tr('iPhone VTS 面捕', 'iPhone VTS Tracking'),
          badge: vts.receiving
              ? '${vts.pps} pps'
              : (vts.connected ? 'WAIT' : 'OFF'),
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
                  accentTone: vts.receiving
                      ? VlTone.success
                      : (vts.connected ? VlTone.warning : VlTone.neutral),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Row(
                        children: [
                          VlBadge(
                            tone: vts.receiving
                                ? VlTone.success
                                : (vts.connected
                                    ? VlTone.warning
                                    : VlTone.neutral),
                            dot: true,
                            child: Text(
                              vts.receiving
                                  ? ctrl.tr('正在接收 ARKit 52', 'Receiving ARKit 52')
                                  : (vts.connected
                                      ? ctrl.tr('等待 iPhone 数据', 'Waiting for iPhone')
                                      : ctrl.tr('未连接', 'Disconnected')),
                            ),
                          ),
                          const Spacer(),
                          if (vts.faceFound)
                            VlBadge(
                              tone: VlTone.primary,
                              child: Text(ctrl.tr('检测到人脸', 'Face Locked')),
                            ),
                        ],
                      ),
                      const SizedBox(height: 10),
                      Text(
                        ctrl.tr(
                          '本机局域网 IP：${vts.pcIps.isEmpty ? '检测中…' : vts.pcIps.join(' / ')}',
                          'Local PC IPs: ${vts.pcIps.isEmpty ? 'detecting…' : vts.pcIps.join(' / ')}',
                        ),
                        style: TextStyle(
                          color: t.textSecondary,
                          fontSize: scale.fontXs,
                          fontFamily: 'Consolas',
                        ),
                      ),
                      if (vts.lastError != null && vts.lastError!.isNotEmpty) ...[
                        const SizedBox(height: 6),
                        Text(
                          vts.lastError!,
                          style: TextStyle(
                            color: t.danger.text,
                            fontSize: scale.fontXs,
                          ),
                        ),
                      ],
                    ],
                  ),
                ),
                const SizedBox(height: 12),

                VlCard(
                  padding: VlCardPadding.sm,
                  title: ctrl.tr('连接设置 (VTube Studio iOS)', 'VTube Studio iOS Connection'),
                  extra: ctrl.vtsIpDraft.isNotEmpty
                      ? VlBadge(
                          size: VlBadgeSize.xs,
                          tone: VlTone.primary,
                          child: Text(ctrl.tr('已自动记忆', 'Saved')),
                        )
                      : null,
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      VlInput(
                        controller: _ipCtrl,
                        label: ctrl.tr('iPhone IP 地址', 'iPhone IP Address'),
                        placeholder: '192.168.1.xxx',
                        onChanged: (value) {
                          _userEditedIp = true;
                          ctrl.rememberVtsDraft(ip: value);
                        },
                        onSubmitted: (_) {
                          if (!vts.connected) {
                            final port = int.tryParse(_portCtrl.text.trim()) ?? 21412;
                            unawaited(ctrl.connectVts(_ipCtrl.text, port));
                          }
                        },
                      ),
                      if (ctrl.vtsRecentIps.isNotEmpty) ...[
                        const SizedBox(height: 8),
                        Wrap(
                          spacing: 6,
                          runSpacing: 6,
                          children: [
                            for (final ip in ctrl.vtsRecentIps)
                              VlTag(
                                clickable: true,
                                active: _ipCtrl.text.trim() == ip,
                                tone: VlTone.primary,
                                size: VlTagSize.sm,
                                onTap: () {
                                  _userEditedIp = true;
                                  _ipCtrl.text = ip;
                                  ctrl.rememberVtsDraft(ip: ip);
                                  setState(() {});
                                },
                                child: Text(ip),
                              ),
                          ],
                        ),
                      ],
                      const SizedBox(height: 10),
                      VlInput(
                        controller: _portCtrl,
                        label: ctrl.tr('UDP 端口', 'UDP Port'),
                        placeholder: '21412',
                        onChanged: (value) {
                          _userEditedPort = true;
                          final p = int.tryParse(value.trim());
                          if (p != null) ctrl.rememberVtsDraft(port: p);
                        },
                      ),
                      const SizedBox(height: 12),
                      Row(
                        children: [
                          Expanded(
                            child: VlButton(
                              variant: vts.connected
                                  ? VlButtonVariant.danger
                                  : VlButtonVariant.primary,
                              icon: vts.connected ? 'close' : 'link',
                              onPressed: () {
                                if (vts.connected) {
                                  unawaited(ctrl.disconnectVts());
                                } else {
                                  final port = int.tryParse(_portCtrl.text.trim()) ?? 21412;
                                  unawaited(ctrl.connectVts(_ipCtrl.text, port));
                                }
                              },
                              child: Text(
                                vts.connected
                                    ? ctrl.tr('断开连接', 'Disconnect')
                                    : ctrl.tr('连接 iPhone', 'Connect'),
                              ),
                            ),
                          ),
                          const SizedBox(width: 8),
                          VlButton(
                            variant: VlButtonVariant.secondary,
                            icon: 'compass',
                            disabled: !vts.connected,
                            onPressed: () => unawaited(ctrl.calibrateVts()),
                            child: Text(ctrl.tr('校准', 'Calibrate')),
                          ),
                        ],
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 12),

                VlCard(
                  padding: VlCardPadding.sm,
                  title: ctrl.tr('面捕调校参数', 'Tracking Tuning'),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      VlSwitch(
                        value: cfg.mirror,
                        label: ctrl.tr('水平镜像翻转', 'Mirror Horizontal'),
                        onChanged: (v) {
                          cfg.mirror = v;
                          unawaited(ctrl.updateVtsConfig());
                        },
                      ),
                      const SizedBox(height: 12),
                      VlSlider(
                        label: ctrl.tr('平滑阻尼', 'Smoothing'),
                        value: cfg.smoothing,
                        min: 0.0,
                        max: 0.85,
                        step: 0.02,
                        onChanged: (v) {
                          cfg.smoothing = v;
                          unawaited(ctrl.updateVtsConfig());
                        },
                      ),
                      const SizedBox(height: 10),
                      VlSlider(
                        label: ctrl.tr('头部灵敏度', 'Head Sensitivity'),
                        value: cfg.headSensitivity,
                        min: 0.4,
                        max: 2.0,
                        step: 0.05,
                        onChanged: (v) {
                          cfg.headSensitivity = v;
                          unawaited(ctrl.updateVtsConfig());
                        },
                      ),
                      const SizedBox(height: 10),
                      VlSlider(
                        label: ctrl.tr('眼部灵敏度', 'Eye Sensitivity'),
                        value: cfg.eyeSensitivity,
                        min: 0.4,
                        max: 2.0,
                        step: 0.05,
                        onChanged: (v) {
                          cfg.eyeSensitivity = v;
                          unawaited(ctrl.updateVtsConfig());
                        },
                      ),
                      const SizedBox(height: 10),
                      VlSlider(
                        label: ctrl.tr('口型灵敏度', 'Mouth Sensitivity'),
                        value: cfg.mouthSensitivity,
                        min: 0.4,
                        max: 2.0,
                        step: 0.05,
                        onChanged: (v) {
                          cfg.mouthSensitivity = v;
                          unawaited(ctrl.updateVtsConfig());
                        },
                      ),
                    ],
                  ),
                ),
              ],
            ),
          ),
        ),
      ],
    );
  }
}
