import { expect, test, type Page } from '@playwright/test';
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { gzipSync } from 'node:zlib';
import type { GridReplay, State } from '../src/replay';
import { setCutoff } from './cutoff';

const grid = JSON.parse(readFileSync(new URL('../public/replays/grid.json', import.meta.url), 'utf8')) as GridReplay;
const artifacts = fileURLToPath(new URL('../../artifacts/phase-02/', import.meta.url));
const viewports = [
  { name: 'phone', width: 390, height: 844 },
  { name: 'tablet', width: 768, height: 1024 },
  { name: 'desktop', width: 1440, height: 900 },
];

async function verify(page: Page, state: State): Promise<void> {
  const filter = grid.filters[state.tag];
  const hits = filter.targets.filter(hit => state.plan === 'exact_filtered' || hit.global_rank <= state.cutoff);
  await expect(page.locator('#eligibility')).toContainText(filter.eligible_ids.length + ' / 10,000 eligible');
  await expect(page.locator('#cutoff-value')).toHaveText(String(state.cutoff));
  await expect(page.locator('#count')).toHaveText(hits.length + ' / ' + grid.k + ' returned');
  await expect(page.locator('#slots li')).toHaveCount(grid.k);
  if (hits.length) {
    await expect(page.locator('#slots .hit')).toHaveText(hits.map(hit => String(hit.id)));
  } else {
    await expect(page.locator('#slots .hit')).toHaveCount(0);
  }
  const work = state.plan === 'exact_post' ? grid.global_scan : filter.posting_scan;
  await expect(page.locator('#distance-count')).toHaveText(work.distance_evaluations.toLocaleString('en'));
}

test('opening state, every cutoff, switch, filter-first, history and copy', async ({ page, context }) => {
  const errors: string[] = [];
  page.on('pageerror', error => errors.push(error.message));
  await page.goto('/');
  await verify(page, { tag: 'B', cutoff: 40, plan: 'exact_post' });
  await expect(page.getByText('Synthetic grid', { exact: false })).toBeVisible();

  await page.getByRole('button', { name: 'Find first match' }).click();
  await expect(page.locator('#cutoff-value')).toHaveText('240');
  await verify(page, { tag: 'B', cutoff: 241, plan: 'exact_post' });
  for (const [cutoff, hits] of [[40, 0], [240, 0], [241, 1], [250, 4], [299, 9], [300, 10]]) {
    await setCutoff(page, cutoff);
    await verify(page, { tag: 'B', cutoff, plan: 'exact_post' });
    await expect(page.locator('#slots .hit')).toHaveCount(hits);
  }

  await page.getByRole('button', { name: 'Reset', exact: true }).click();
  const coordinate = await page.locator('#query-coordinate').textContent();
  await page.getByRole('button', { name: 'A Near query' }).click();
  await verify(page, { tag: 'A', cutoff: 40, plan: 'exact_post' });
  await expect(page.locator('#query-coordinate')).toHaveText(coordinate!);
  await page.getByRole('button', { name: 'B Offset cluster' }).click();
  await page.getByRole('button', { name: 'Filter first' }).click();
  await verify(page, { tag: 'B', cutoff: 40, plan: 'exact_filtered' });
  await expect(page.locator('#cutoff')).toBeDisabled();
  await page.goBack();
  await verify(page, { tag: 'B', cutoff: 40, plan: 'exact_post' });
  await page.goForward();
  await page.reload();
  await verify(page, { tag: 'B', cutoff: 40, plan: 'exact_filtered' });

  await context.grantPermissions(['clipboard-read', 'clipboard-write']);
  await page.getByRole('button', { name: 'Copy case link' }).click();
  const copied = await page.evaluate(() => navigator.clipboard.readText());
  expect(new URL(copied).hash).toBe('#filter=B&cutoff=40&plan=exact_filtered');
  await page.getByText('Reproduce locally', { exact: true }).click();
  await expect(page.locator('#text-view')).toContainText('4958 (rank 241)');
  await expect(page.locator('#reproduce')).toContainText('"plan":"exact_filtered"');
  expect(errors).toEqual([]);
});

test('reduced-motion reveal reaches rank 241 without an intermediate delay', async ({ page }) => {
  await page.emulateMedia({ reducedMotion: 'reduce' });
  await page.goto('/');
  await page.getByRole('button', { name: 'Find first match' }).click();
  await verify(page, { tag: 'B', cutoff: 241, plan: 'exact_post' });
  await expect(page.getByRole('button', { name: 'Find first match' })).toBeFocused();
});

test('native keyboard controls and allowlisted deep links', async ({ page }) => {
  await page.goto('/#filter=B&cutoff=240&plan=exact_post&extra=ignored');
  await verify(page, { tag: 'B', cutoff: 240, plan: 'exact_post' });
  expect(new URL(page.url()).hash).toBe('#filter=B&cutoff=240&plan=exact_post');
  await page.keyboard.press('Tab');
  await expect(page.getByRole('link', { name: 'Skip to results' })).toBeFocused();
  await page.keyboard.press('Enter');
  await expect(page.locator('#results')).toBeFocused();
  await page.locator('#cutoff').focus();
  await page.keyboard.press('ArrowRight');
  await verify(page, { tag: 'B', cutoff: 241, plan: 'exact_post' });
  await page.getByRole('button', { name: 'Decrease cutoff' }).click();
  await verify(page, { tag: 'B', cutoff: 240, plan: 'exact_post' });
});

test('capture production preview at 390, 768 and 1440 pixels', async ({ browser }) => {
  mkdirSync(artifacts, { recursive: true });
  const panels = [];
  for (const viewport of viewports) {
    const page = await browser.newPage({ viewport, reducedMotion: 'reduce' });
    await page.goto('http://127.0.0.1:4173/');
    await verify(page, { tag: 'B', cutoff: 40, plan: 'exact_post' });
    expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBe(viewport.width);
    const results = await page.locator('#count').boundingBox();
    expect(results && results.y + results.height).toBeLessThan(viewport.height);
    const slots = await page.locator('#slots').boundingBox();
    expect(slots && slots.y + slots.height).toBeLessThan(viewport.height);
    const file = join(artifacts, viewport.name + '.png');
    await page.screenshot({ path: file });
    panels.push({ ...viewport, image: readFileSync(file).toString('base64') });
    if (viewport.name === 'desktop') {
      await setCutoff(page, 240);
      await page.screenshot({ path: join(artifacts, 'cutoff-240.png') });
      await setCutoff(page, 241);
      await page.screenshot({ path: join(artifacts, 'cutoff-241.png') });
      await page.getByRole('button', { name: 'Filter first' }).click();
      await page.screenshot({ path: join(artifacts, 'filter-first.png') });
    }
    await page.close();
  }
  const strip = await browser.newPage({ viewport: { width: 1620, height: 650 } });
  const cards = panels.map(panel => '<figure><figcaption>' + panel.name + ' · ' +
    panel.width + ' × ' + panel.height + '</figcaption><img src="data:image/png;base64,' + panel.image + '"></figure>');
  await strip.setContent('<!doctype html><style>body{margin:16px;background:#ece7da;font:15px system-ui;color:#173630}' +
    'main{display:flex;align-items:flex-start;gap:15px}figure{margin:0}figcaption{margin:0 0 8px}' +
    'img{height:592px;width:auto;max-width:100%;border:1px solid #c6bdac}figure:last-child{width:803px;flex-shrink:0}' +
    'figure:last-child img{height:auto;width:100%}</style><main>' + cards.join('') + '</main>');
  await strip.screenshot({ path: join(artifacts, 'viewport-strip.png') });
  await strip.close();
});

test('measure initial usable paint and local cutoff feedback', async ({ page, context, browser }) => {
  mkdirSync(artifacts, { recursive: true });
  const dist = fileURLToPath(new URL('../dist/', import.meta.url));
  const session = await context.newCDPSession(page);
  await session.send('Network.enable');
  await session.send('Network.setCacheDisabled', { cacheDisabled: true });
  await session.send('Network.emulateNetworkConditions', {
    offline: false, latency: 100, downloadThroughput: 200_000, uploadThroughput: 93_750,
  });
  await session.send('Emulation.setCPUThrottlingRate', { rate: 4 });
  await page.setViewportSize(viewports[0]);
  await page.goto('/');
  await page.waitForFunction(() => performance.getEntriesByName('rank241-ready').length === 1);
  const ready = await page.evaluate(() => performance.getEntriesByName('rank241-ready')[0].startTime);
  const resources = await page.evaluate(() => performance.getEntriesByType('resource')
    .map(resource => new URL(resource.name))
    .filter(resource => resource.origin === location.origin)
    .map(resource => resource.pathname.slice(1)));
  const payload = new Set(['index.html', ...resources]);
  const compressedBytes = [...payload].reduce((bytes, file) => bytes + gzipSync(readFileSync(join(dist, file))).length, 0);
  expect(compressedBytes).toBeLessThan(500 * 1024);
  await session.send('Emulation.setCPUThrottlingRate', { rate: 1 });
  const feedback = await page.locator('#cutoff').evaluate(async (range: HTMLInputElement) => {
    const before = performance.now();
    range.value = '241';
    range.dispatchEvent(new Event('input', { bubbles: true }));
    await new Promise<void>(resolve => requestAnimationFrame(() => resolve()));
    return performance.now() - before;
  });
  await verify(page, { tag: 'B', cutoff: 241, plan: 'exact_post' });
  const evidence = {
    chromium: browser.version(),
    compressed_bytes: compressedBytes,
    usable_paint_ms: ready,
    feedback_ms: feedback,
    throttle: { viewport: '390x844', latency_ms: 100, down_bps: 1_600_000, up_bps: 750_000, cpu_slowdown: 4 },
  };
  writeFileSync(join(artifacts, 'web-measurements.json'), JSON.stringify(evidence, null, 2) + '\n');
  console.log(evidence);
});
