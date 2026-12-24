import type { Page } from '@playwright/test';

export async function setCutoff(page: Page, value: number): Promise<void> {
  await page.locator('#cutoff').evaluate((range: HTMLInputElement, cutoff) => {
    range.value = String(cutoff);
    range.dispatchEvent(new Event('input', { bubbles: true }));
    range.dispatchEvent(new Event('change', { bubbles: true }));
  }, value);
}
