import { expect, test } from '@playwright/test';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';

function example(name: string) {
  return JSON.parse(readFileSync(new URL('../public/replays/' + name + '.json', import.meta.url), 'utf8'));
}

test('lazy graph replay, layer stepping, missed ID and reproduction', async ({ page }) => {
  const grid = example('graph-grid');
  const miss = example('graph-miss');
  const loads: string[] = [];
  page.on('request', request => {
    if (request.url().includes('/replays/graph-')) loads.push(request.url());
  });
  await page.goto('/');
  await expect(page.locator('#count')).toHaveText('0 / 10 returned');
  expect(loads).toEqual([]);
  await page.getByRole('button', { name: 'How the graph searched' }).click();
  await expect(page.locator('#graph-panel')).toHaveAttribute('data-case-id', miss.case.case_id);
  await page.locator('#graph-case').selectOption('graph-grid');
  await expect(page.locator('#graph-panel')).toHaveAttribute('data-case-id', grid.case.case_id);
  await expect(page.locator('#graph-canvas')).toBeVisible();
  expect(loads).toHaveLength(2);
  const candidates = grid.events.filter((event: { layer: number }) => event.layer === 0);
  await expect(page.locator('#graph-event')).toContainText(candidates[0].event);
  await page.getByRole('button', { name: 'Next event' }).click();
  await expect(page.locator('#graph-event')).toContainText('2 / ' + candidates.length);
  const upper = Math.max(...grid.events.map((event: { layer: number }) => event.layer));
  await page.locator('#graph-layer').selectOption(String(upper));
  await expect(page.locator('#graph-step')).toHaveValue('0');
  await page.getByRole('button', { name: 'Skip to final event' }).click();
  const upperEvents = grid.events.filter((event: { layer: number }) => event.layer === upper);
  await expect(page.locator('#graph-event')).toContainText(upperEvents.at(-1).event);
  await page.getByRole('button', { name: 'Replay', exact: true }).click();
  await expect(page.locator('#graph-step')).toHaveValue('0');
  await expect(page.locator('#graph-layer')).toHaveValue('0');

  await page.locator('#graph-case').selectOption('graph-miss');
  await expect(page.locator('#graph-panel')).toHaveAttribute('data-case-id', miss.case.case_id);
  await expect(page.locator('#graph-canvas')).toBeHidden();
  expect(loads).toHaveLength(2);
  const target = miss.case.targets.find((row: { returned: boolean }) => !row.returned);
  await expect(page.locator('#graph-target')).toHaveValue(String(target.id));
  await expect(page.locator('#graph-target-evidence')).toContainText(target.cause.replaceAll('_', ' '));
  await expect(page.locator('#graph-rank')).toHaveText(String(target.global_rank));
  await expect(page.locator('#graph-prefix')).toContainText('Yes');
  await expect(page.locator('#graph-scored')).toHaveText('No');
  await expect(page.locator('#graph-repair')).toHaveText('Returns this ID');
  await expect(page.locator('#graph-table tr')).toHaveCount(miss.case.exact_ids.length);
  await page.locator('#graph-panel').getByText('Reproduce locally', { exact: true }).click();
  await expect(page.locator('#graph-command')).toHaveText(miss.case.reproduce);
  await page.locator('#graph-panel').screenshot({
    path: fileURLToPath(new URL('../../artifacts/phase-04/graph-replay.png', import.meta.url)),
  });
});

test('the browser rejects a case with the wrong schema version', async ({ page }) => {
  const grid = example('graph-grid');
  await page.route('**/replays/graph-grid.json', route => route.fulfill({
    json: { ...grid, case: { ...grid.case, v: 999 } },
  }));
  await page.goto('/?view=graph-grid');
  await expect(page.locator('#graph-status')).toHaveText('Unsupported graph replay format.');
  await expect(page.locator('#graph-findings')).toBeHidden();
});
