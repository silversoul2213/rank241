import { defineConfig } from '@playwright/test';
import base from './playwright.config';

export default defineConfig({
  ...base,
  use: { ...base.use, baseURL: 'http://127.0.0.1:4174/rank241/', contextOptions: { reducedMotion: 'reduce' } },
  webServer: {
    command: 'python3.12 -m http.server 4174 --bind 127.0.0.1 --directory ../artifacts/phase-08/serve',
    url: 'http://127.0.0.1:4174/rank241/',
    timeout: 15_000,
  },
});
