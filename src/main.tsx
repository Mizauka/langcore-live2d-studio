import { StrictMode, Suspense, lazy } from 'react';
import { createRoot } from 'react-dom/client';
import '@mizauka/valance-ui-react/tokens.css';
import { ValanceProvider } from '@mizauka/valance-ui-react';
import './index.css';
import App from './App';
import { I18nProvider } from './i18n/translations';
import { installFastTooltips } from './utils/fastTooltip';
import { VALANCE_THEME_CONFIG } from './theme/valanceTheme';

const PetApp = lazy(() => import('./PetApp'));

const isPetMode =
  typeof window !== 'undefined' &&
  new URLSearchParams(window.location.search).get('mode') === 'pet';

if (typeof document !== 'undefined') {
  if (isPetMode) {
    document.documentElement.classList.add('pet-transparent-mode');
    document.body.classList.add('pet-transparent-mode');
  }
  installFastTooltips(document);
}

createRoot(document.getElementById('root')!).render(
  <StrictMode>
    <ValanceProvider theme={VALANCE_THEME_CONFIG}>
      <I18nProvider>
        {isPetMode ? (
          <Suspense fallback={null}>
            <PetApp />
          </Suspense>
        ) : (
          <App />
        )}
      </I18nProvider>
    </ValanceProvider>
  </StrictMode>
);
