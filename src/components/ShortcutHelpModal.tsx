import { useModalDialog } from '../hooks/useModalDialog';
import React from 'react';
import { Keyboard } from 'lucide-react';
import { VlIconButton, VlKbd } from '@mizauka/valance-ui-react';
import { useI18n } from '../i18n/translations';
import { useStudioExtras } from './studioI18nExtras';

interface ShortcutHelpModalProps {
  open: boolean;
  onClose: () => void;
}

export const ShortcutHelpModal: React.FC<ShortcutHelpModalProps> = React.memo(({ open, onClose }) => {
  const { locale, t } = useI18n();
  const extras = useStudioExtras(locale);

  const dialog = useModalDialog(open);
  const apple = typeof navigator !== 'undefined' && /Mac|iPhone|iPad/.test(navigator.platform);
  if (!open) return null;

  return (
    <dialog
      ref={dialog}
      aria-label={extras.shortcutsTitle}
      className="studio-keyboard-dialog items-center p-4"
      onCancel={onClose}
      onClick={(e) => {
        if (e.target === e.currentTarget) onClose();
      }}
    >
      <div
        className="w-full max-w-[440px] rounded-none hig-material-elevated overflow-hidden flex flex-col palette-enter"
        style={{ maxHeight: '80dvh' }}
      >
        <div
          className="px-4 py-3 border-b flex items-center justify-between gap-2"
          style={{ borderColor: 'var(--hig-separator)' }}
        >
          <div className="flex items-center gap-2">
            <Keyboard className="w-4 h-4 text-[var(--md-sys-color-primary)]" />
            <div>
              <h2 className="text-[14px] font-semibold leading-tight">{extras.shortcutsTitle}</h2>
              <p className="text-[11px] text-[var(--md-sys-color-on-surface-variant)]">
                {extras.shortcutsSubtitle}
              </p>
            </div>
          </div>

          <VlIconButton
            icon="close"
            size="sm"
            variant="neutral"
            onClick={onClose}
            aria-label={t.guideDismiss}
          />
        </div>

        <div className="flex-1 overflow-y-auto studio-scroll p-3 flex flex-col gap-1">
          {extras.shortcutItems.map((item, idx) => (
            <div
              key={idx}
              className="px-3 py-2 rounded-none flex items-center justify-between gap-3"
              style={{ background: 'var(--md-sys-color-surface-container-low)' }}
            >
              <span className="text-[12.5px] font-medium">{item.label}</span>
              <div className="flex items-center gap-1 shrink-0">
                {item.keys.map((k, ki) => (
                  <VlKbd key={ki}>{k === '⌘' && !apple ? 'Ctrl' : k}</VlKbd>
                ))}
              </div>
            </div>
          ))}
        </div>

        <div
          className="px-4 py-2 border-t text-center text-[11px] text-[var(--md-sys-color-on-surface-variant)]"
          style={{ borderColor: 'var(--hig-separator)' }}
        >
          {extras.shortcutPressHint}
        </div>
      </div>
    </dialog>
  );
});
