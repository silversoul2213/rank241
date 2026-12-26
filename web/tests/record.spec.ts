import { expect, test, type Page } from '@playwright/test';
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { setCutoff } from './cutoff';
const storyboard = JSON.parse(readFileSync(new URL('./storyboard.json', import.meta.url), 'utf8')) as
  typeof import('./storyboard.json');

const artifacts = new URL('../../artifacts/phase-08/', import.meta.url);
const frames = new URL('frames/', artifacts);
const viewports = [
  { name: 'desktop', width: 1440, height: 810, scale: 4 / 3 },
  { name: 'portrait', width: 720, height: 900, scale: 1.5 },
];
type Beat = keyof typeof storyboard.captions;

async function align(page: Page, selector: string): Promise<void> {
  await page.locator(selector).evaluate(node => window.scrollTo(0, window.scrollY + node.getBoundingClientRect().top - 20));
}

async function captionTrack(page: Page): Promise<void> {
  await page.addStyleTag({ content: `
      body { padding-bottom: 88vh; }
      #clip-caption {
        position: fixed; z-index: 6; left: 50%; bottom: 3%; transform: translateX(-50%);
        width: max-content; max-width: 88vw; color: #fffdf5; background: #183631;
        padding: .45em .8em; border: 1px solid #668a7f; border-radius: 9px; text-align: center;
        font-size: clamp(26px, 3.7vw, 43px); font-weight: 710; line-height: 1.24;
      }
      #clip-end {
        position: fixed; z-index: 5; inset: 0; padding: 12vh 6vw; background: #f5f2e9;
        display: grid; place-items: center;
      }
      #clip-end > div { width: min(910px, 100%); color: #183631; }
      #clip-end h1 { font-size: clamp(52px, 9vw, 105px); }
      #clip-end p { font-size: clamp(23px, 3.5vw, 35px); margin: .7em 0; }
      #clip-end pre { background: #fffdf5; font-size: clamp(16px, 2.3vw, 25px); white-space: pre-wrap; }
      .masthead { display: none; }
      #count { font-size: clamp(26px, 3vw, 38px); }
      #cutoff-value { font-size: 36px; }
      .eligibility, .coordinate, .slots li { font-size: 16px; }
      .case-panel #graph-target-evidence { font-size: clamp(20px, 3vw, 32px); }
      .case-panel .target-facts dd { font-size: 23px; }
      .case-panel #graph-canvas { height: 190px; }
      #routing-audit h3 { font-size: clamp(38px, 5vw, 70px); line-height: 1.06; margin: .3em 0; }
      #routing-audit p { font-size: clamp(20px, 2.2vw, 30px); line-height: 1.35; margin-block: .7em; }
      @media (max-width: 900px) {
        .intro { padding: 12px 0; }
        .intro h1 { font-size: 39px; }
        .map, .controls { padding: 10px; }
        .panel-head, .legend { margin-block: 4px; }
        .plot { min-height: 143px; }
        #explanation { min-block-size: 20px; }
        .case-panel #graph-canvas { height: 145px; }
        #graph-table td { padding-block: 4px; }
      }
  ` });
  await page.evaluate(() => {
    const caption = document.createElement('div');
    caption.id = 'clip-caption';
    document.body.append(caption);
  });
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
    await captionTrack(page);
    async function capture(name: Beat, position?: string): Promise<void> {
      if (position) await align(page, position);
      else await page.evaluate(() => window.scrollTo(0, 0));
      await page.locator('#clip-caption').evaluate((el, copy) => { el.textContent = copy; }, storyboard.captions[name]);
      await page.evaluate(async () => {
        await document.fonts.ready;
        await new Promise<void>(resolve => requestAnimationFrame(() => requestAnimationFrame(() => resolve())));
      });
      const critical = name === 'ticket' ? ['#ticket-results'] :
        name === 'graph-grid' ? ['#graph-findings', '#graph-canvas'] : name === 'graph-miss' ? ['#graph-findings'] :
        name === 'end' ? ['#clip-end pre'] : name === 'finding' ? ['#routing-title', '#routing-audit p:last-of-type'] :
        ['#slots', '#query-coordinate', '#cutoff-value', '#eligibility', '#explanation', '#repair'];
      const caption = await page.locator('#clip-caption').boundingBox();
      for (const selector of critical) {
        const visible = await page.locator(selector).boundingBox();
        expect(visible && caption && visible.y >= 0 && visible.y + visible.height < caption.y,
          `${viewport.name}/${name} ${selector} ${JSON.stringify({ visible, caption })}`).toBe(true);
      }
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
    await setCutoff(page, 120);
    await capture('scrub-120');
    await setCutoff(page, 200);
    await capture('scrub-200');
    await setCutoff(page, 240);
    await expect(page.locator('#count')).toHaveText('0 / 10 returned');
    await capture('before');
    await page.locator('#cutoff').focus();
    await page.keyboard.press('ArrowRight');
    await expect(page.locator('#slots .hit')).toHaveText('4958');
    await page.locator('#cutoff').blur();
    await capture('first');
    await setCutoff(page, 270);
    await capture('scrub-270');
    await setCutoff(page, 300);
    await expect(page.locator('#slots .hit').last()).toHaveText('5059');
    await capture('full');
    await page.locator('#reset').evaluate((button: HTMLButtonElement) => button.click());
    await expect(page.locator('#cutoff-value')).toHaveText('40');
    await expect(page.locator('#count')).toHaveText('0 / 10 returned');
    await capture('reset-cutoff');
    await page.getByRole('button', { name: 'Filter first' }).click();
    await expect(page.locator('#distance-count')).toHaveText('100');
    await expect(page.locator('#count')).toHaveText('10 / 10 returned');
    await expect(page.locator('#explanation')).toContainText('scored 100 eligible points');
    await capture('repair');

    await page.getByRole('button', { name: 'How the graph searched' }).click();
    await page.locator('#graph-case').selectOption('graph-grid');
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
    await page.goto(new URL('guide/article.html', baseURL!).href);
    await captionTrack(page);
    await page.addStyleTag({ content: `
      header, footer, .skip, article > :not(#routing-audit) { display: none; }
      #routing-audit { padding-block: 2vh; }
    ` });
    await expect(page.locator('#routing-title')).toHaveText('4,979 decisions. Zero route changes.');
    await capture('finding');
    await page.evaluate(() => {
      const end = document.createElement('aside');
      end.id = 'clip-end';
      end.innerHTML = '<div><h1>Rank 241</h1><p>Somil Agrawal</p>' +
        '<pre>make release-preview</pre></div>';
      document.body.append(end);
    });
    await capture('end');
    captured.push({ name: viewport.name, width: Math.round(viewport.width * viewport.scale),
      height: Math.round(viewport.height * viewport.scale) });
    await page.close();
  }
  writeFileSync(new URL('capture.json', artifacts), JSON.stringify({
    chromium: browser.version(), source: baseURL, frames: captured, playback: 'deterministic browser frames',
  }, null, 2) + '\n');
});
