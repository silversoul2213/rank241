import { expect, test } from '@playwright/test';
import Ajv2020 from 'ajv/dist/2020.js';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
const artifacts = new URL('../../artifacts/phase-08/', import.meta.url);
const read = (path: string) => JSON.parse(readFileSync(new URL(path, artifacts), 'utf8'));
const source = (path: string) => JSON.parse(readFileSync(new URL('../../' + path, import.meta.url), 'utf8'));

test('gallery, keyboard and lazy recorded cases work under the repository prefix', async ({ page }) => {
  const broken: string[] = [];
  const remote: string[] = [];
  const origin = 'http://127.0.0.1:4174';
  page.on('response', response => { if (response.status() >= 400) broken.push(response.url()); });
  page.on('request', request => { if (!request.url().startsWith(origin + '/rank241/')) remote.push(request.url()); });
  await page.setViewportSize({ width: 390, height: 844 });
  await page.goto('./');
  await expect(page.locator('#count')).toHaveText('0 / 10 returned');
  await page.getByRole('link', { name: 'Browse the case gallery' }).click();
  await expect(page.getByRole('heading', { name: 'Case gallery' })).toBeVisible();
  expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBe(390);
  await page.keyboard.press('Tab');
  await expect(page.getByRole('link', { name: 'Skip to cases' })).toBeFocused();
  await page.keyboard.press('Enter');
  await expect(page.locator('main')).toBeFocused();
  await page.screenshot({ path: fileURLToPath(new URL('gallery-phone.png', artifacts)) });
  await page.getByRole('link', { name: 'The exact cutoff' }).click();
  await expect(page.locator('#cutoff-value')).toHaveText('240');
  await page.locator('#cutoff').focus();
  await page.keyboard.press('ArrowRight');
  await expect(page.locator('#slots .hit')).toHaveText('4958');
  await page.getByRole('link', { name: 'Browse the case gallery' }).click();
  await page.getByRole('link', { name: 'The graph shortlist miss' }).click();
  const miss = read('serve/rank241/replays/graph-miss.json');
  await expect(page.locator('#graph-panel')).toHaveAttribute('data-case-id', miss.case.case_id);
  await expect(page.locator('#graph-target-evidence')).toContainText('ID 2645');
  await expect(page.locator('#graph-target-evidence')).toContainText('never scored');
  await page.getByRole('link', { name: 'Browse the case gallery' }).click();
  await page.getByRole('link', { name: 'Filter-first repair' }).click();
  await expect(page.locator('#slots .hit')).toHaveCount(10);
  await page.getByRole('link', { name: 'Browse the case gallery' }).click();
  await page.getByRole('link', { name: 'Held-out BANKING77 ticket' }).click();
  const ticket = read('serve/rank241/replays/tickets.json');
  await expect(page.locator('#tickets-panel')).toHaveAttribute('data-run-id', ticket.run_id);
  await expect(page.locator('#ticket-query')).toHaveText(ticket.query_id);
  await page.getByRole('link', { name: 'Browse the case gallery' }).click();
  await page.getByRole('link', { name: 'Planner work by attempt' }).click();
  await expect(page.getByRole('table', { name: 'Search work by attempt' })).toBeVisible();

  await page.setViewportSize({ width: 1440, height: 900 });
  await page.getByRole('link', { name: 'Read the illustrated walkthrough' }).click();
  await expect(page.getByRole('heading', { name: 'Why the first hit is rank 241' })).toBeVisible();
  const figures = page.locator('article img');
  for (const figure of await figures.all()) {
    await figure.scrollIntoViewIfNeeded();
    await expect.poll(() => figure.evaluate((img: HTMLImageElement) => img.naturalWidth)).toBeGreaterThan(0);
  }
  await page.evaluate(() => window.scrollTo(0, 0));
  await page.screenshot({ path: fileURLToPath(new URL('article-desktop.png', artifacts)) });
  expect(broken).toEqual([]);
  expect(remote).toEqual([]);
});

test('shipped synthetic events and both recorded graph cases validate against the shared schemas', () => {
  const ajv = new Ajv2020({ allowUnionTypes: true });
  const checkCase = ajv.compile(source('schemas/case-v1.json'));
  const checkEvent = ajv.compile(source('schemas/event-v1.json'));
  expect(checkEvent(source('examples/score-event.json'))).toBe(true);
  for (const key of ['graph-grid', 'graph-miss']) {
    const replay = read('serve/rank241/replays/' + key + '.json');
    expect(checkCase(replay.case)).toBe(true);
    expect(replay.case.digest).toBe('fnv1a64:' + replay.case.case_id);
    expect(replay.events.every((row: unknown) => checkEvent(row))).toBe(true);
  }
});

test('case links preserve the lazy view, discard extras and reset counters on navigation', async ({ page, context }) => {
  await context.grantPermissions(['clipboard-read', 'clipboard-write']);
  await page.goto('./?view=graph-miss&unused=1#filter=B&cutoff=241&plan=exact_post');
  const miss = read('serve/rank241/replays/graph-miss.json');
  const grid = read('serve/rank241/replays/graph-grid.json');
  await expect(page.locator('#graph-panel')).toHaveAttribute('data-case-id', miss.case.case_id);
  await page.route('**/replays/graph-grid.json', async route => {
    await new Promise(resolve => setTimeout(resolve, 200));
    await route.continue();
  });
  await page.locator('#graph-case').selectOption('graph-grid');
  await expect(page.locator('#graph-findings')).toBeHidden();
  await expect(page.locator('#graph-work')).toBeEmpty();
  await expect(page.locator('#graph-panel')).toHaveAttribute('data-case-id', grid.case.case_id);
  await page.goBack();
  await expect(page.locator('#graph-panel')).toHaveAttribute('data-case-id', miss.case.case_id);
  await page.goForward();
  await page.reload();
  await expect(page.locator('#graph-panel')).toHaveAttribute('data-case-id', grid.case.case_id);
  await expect(page.locator('#graph-step')).toHaveValue('0');
  await expect(page.locator('#cutoff-value')).toHaveText('241');
  await page.getByRole('button', { name: 'Copy case link' }).click();
  const copied = new URL(await page.evaluate(() => navigator.clipboard.readText()));
  expect(copied.pathname).toBe('/rank241/');
  expect(copied.search).toBe('?view=graph-grid');
  expect(copied.hash).toBe('#filter=B&cutoff=241&plan=exact_post');
  await page.getByRole('button', { name: 'Reset', exact: true }).click();
  await expect(page.locator('#graph-panel')).toBeHidden();
  await expect(page.locator('#count')).toHaveText('0 / 10 returned');
  await page.getByRole('link', { name: 'View implementation' }).click();
  await expect(page.locator('#search-layer')).toContainText('search_layer');
  expect(new URL(page.url()).pathname).toBe('/rank241/guide/implementation.html');
});
