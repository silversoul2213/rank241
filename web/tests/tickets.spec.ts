import { expect, test } from '@playwright/test';
import { readFileSync } from 'node:fs';

test('held-out ticket playback matches the checked native case', async ({ page }) => {
  const replay = JSON.parse(readFileSync(new URL('../public/replays/tickets.json', import.meta.url), 'utf8'));
  const pending: string[] = [];
  page.on('request', request => {
    if (request.url().includes('/replays/tickets.json')) pending.push(request.url());
  });
  await page.goto('/');
  await expect(page.locator('#count')).toHaveText('0 / 10 returned');
  expect(pending).toHaveLength(0);
  await page.getByRole('button', { name: 'Real text' }).click();
  await expect(page.locator('#tickets-panel')).toHaveAttribute('data-run-id', replay.run_id);
  expect(pending).toHaveLength(1);
  await expect(page.locator('#ticket-query')).toHaveText(replay.excerpt ?? replay.query_id);
  await expect(page.locator('#ticket-meta')).toContainText(replay.tag);
  await expect(page.locator('#ticket-results')).toContainText('Returned ' + replay.ids.length + ' / ' + replay.k);
  await expect(page.locator('#ticket-targets tr')).toHaveCount(replay.exact_ids.length);
  for (const [index, id] of replay.exact_ids.entries()) {
    await expect(page.locator('#ticket-targets tr').nth(index).locator('td').first()).toHaveText(String(id));
  }
});
