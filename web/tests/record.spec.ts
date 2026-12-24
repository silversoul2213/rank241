import { expect, test, type Page } from '@playwright/test';
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { setCutoff } from './cutoff';
const storyboard = JSON.parse(readFileSync(new URL('./storyboard.json', import.meta.url), 'utf8')) as
  typeof import('./storyboard.json');

const artifacts = new URL('../../artifacts/phase-08/', import.meta.url);
const frames = new URL('frames/', artifacts);
const viewports = [
  { name: 'desktop', width: 1920, height: 1080, scale: 1 },
  { name: 'portrait', width: 720, height: 900, scale: 1.5 },
];
type Beat = keyof typeof storyboard.captions;

async function align(page: Page, selector: string): Promise<void> {
  await page.locator(selector).evaluate(node => window.scrollTo(0, window.scrollY + node.getBoundingClientRect().top - 40));
}

test('record both frame sizes from the packaged production replay', async ({ browser, baseURL }) => {
  test.setTimeout(80_000);
  const captured = [];
  for (const viewport of viewports) {
    const video = new URL(viewport.name + '/', frames);
    mkdirSync(video, { recursive: true });
    const page = await browser.newPage({ viewport, deviceScaleFactor: viewport.scale, reducedMotion: 'reduce' });
    await page.goto(baseURL!);
    await page.waitForFunction(() => performance.getEntriesByName('rank241-ready').length === 1);
    await page.addStyleTag({ content: `
      body { padding-bottom: 88vh; }
      #clip-caption {
        position: fixed; z-index: 6; left: 50%; bottom: 5%; transform: translateX(-50%);
        width: max-content; max-width: 88vw; color: #fffdf5; background: #183631;
        padding: .45em .8em; border: 1px solid #668a7f; border-radius: 9px; text-align: center;
        font-size: clamp(22px, 3.5vw, 33px); font-weight: 710; line-height: 1.32;
      }
      #clip-end {
        position: fixed; z-index: 5; inset: 0; padding: 12vh 6vw; background: #f5f2e9;
        display: grid; place-items: center;
      }
      #clip-end > div { width: min(910px, 100%); color: #183631; }
      #clip-end h1 { font-size: clamp(52px, 9vw, 105px); }
      #clip-end p { font-size: clamp(23px, 3.5vw, 35px); margin: .7em 0; }
      #clip-end pre { background: #fffdf5; font-size: clamp(16px, 2.3vw, 25px); white-space: pre-wrap; }
      #clip-end a { color: #194d85; }
      @media (max-width: 900px) {
        .masthead, .intro .lede { display: none; }
        .intro { padding: 12px 0; }
        .intro h1 { font-size: 39px; }
        .map, .controls { padding: 10px; }
        .panel-head, .legend { margin-block: 6px; }
        .plot { min-height: 150px; }
        #graph-canvas { height: 150px; }
        #graph-table td { padding-block: 4px; }
      }
    ` });
    await page.evaluate(() => {
      const caption = document.createElement('div');
      caption.id = 'clip-caption';
      document.body.append(caption);
    });
    async function capture(name: Beat, position?: string): Promise<void> {
      if (position) await align(page, position);
      else await page.evaluate(() => window.scrollTo(0, 0));
      await page.locator('#clip-caption').evaluate((el, copy) => { el.textContent = copy; }, storyboard.captions[name]);
      await page.evaluate(async () => {
        await document.fonts.ready;
        await new Promise<void>(resolve => requestAnimationFrame(() => requestAnimationFrame(() => resolve())));
      });
      const critical = name === 'repair' ? '#distance-count' :
        name === 'ticket' ? '#ticket-results' :
        name === 'graph-grid' || name === 'graph-miss' ? '#graph-target-evidence' :
        name === 'end' ? '#clip-end pre' : '#slots';
      const visible = await page.locator(critical).boundingBox();
      const caption = await page.locator('#clip-caption').boundingBox();
      expect(visible && caption && visible.y >= 0 && visible.y + visible.height < caption.y,
        `${viewport.name}/${name} ${JSON.stringify({ visible, caption })}`).toBe(true);
      await page.screenshot({ path: fileURLToPath(new URL(name + '.png', video)), animations: 'disabled' });
    }

    await expect(page.locator('#count')).toHaveText('0 / 10 returned');
    await expect(page.locator('#eligibility')).toContainText('100 / 10,000 eligible');
    await capture('opening');
    await page.getByRole('button', { name: 'A Near query' }).click();
    await expect(page.locator('#count')).toHaveText('10 / 10 returned');
    await capture('near');
    await page.getByRole('button', { name: 'B Offset cluster' }).click();
    await expect(page.locator('#count')).toHaveText('0 / 10 returned');
    await expect(page.locator('#cutoff-value')).toHaveText('40');
    await capture('offset');
    await setCutoff(page, 240);
    await expect(page.locator('#count')).toHaveText('0 / 10 returned');
    await capture('before');
    await page.locator('#cutoff').focus();
    await page.keyboard.press('ArrowRight');
    await expect(page.locator('#slots .hit')).toHaveText('4958');
    await page.locator('#cutoff').blur();
    await capture('first');
    await setCutoff(page, 300);
    await expect(page.locator('#slots .hit').last()).toHaveText('5059');
    await capture('full');
    await page.getByRole('button', { name: 'Filter first' }).click();
    await page.getByText('Distance evaluations', { exact: false }).first().click();
    await expect(page.locator('#distance-count')).toHaveText('100');
    await expect(page.locator('#count')).toHaveText('10 / 10 returned');
    await capture('repair', '#workspace');

    await page.getByRole('button', { name: 'How the graph searched' }).click();
    await expect(page.locator('#graph-canvas')).toBeVisible();
    await page.getByRole('button', { name: 'Skip to final event' }).click();
    await expect(page.locator('#graph-work')).toContainText('0 / 10 returned');
    await capture('graph-grid', '#graph-panel');
    await page.locator('#graph-case').selectOption('graph-miss');
    await expect(page.locator('#graph-target-evidence')).toContainText('ID 2645');
    await expect(page.locator('#graph-target-evidence')).toContainText('never scored');
    await capture('graph-miss', '#graph-panel');

    await page.getByRole('button', { name: 'Real text' }).click();
    await expect(page.locator('#ticket-query')).toHaveText('ticket-test-0012');
    await expect(page.locator('#ticket-results')).toContainText('Returned 5 / 10');
    await capture('ticket', '#tickets-panel');
    await page.evaluate(() => {
      const end = document.createElement('aside');
      end.id = 'clip-end';
      end.innerHTML = '<div><h1>Rank 241</h1><p>Somil Agrawal</p>' +
        '<p><a href="./">http://127.0.0.1:4174/rank241/</a></p>' +
        '<pre>build/release/rank241 explain --fixture grid ' +
        '--request fixtures/query-b.json --out out/case-b</pre>' +
        '<p>Local preview · make release-preview</p></div>';
      document.body.append(end);
    });
    await capture('end');
    captured.push({ name: viewport.name, width: viewport.width * viewport.scale, height: viewport.height * viewport.scale });
    await page.close();
  }
  writeFileSync(new URL('capture.json', artifacts), JSON.stringify({
    chromium: browser.version(), source: baseURL, frames: captured, playback: 'deterministic browser frames',
  }, null, 2) + '\n');
});
