import { expect, test } from '@playwright/test';
import { readFileSync } from 'node:fs';

test('planner switch shows native work including fallback', async ({ page }) => {
  const replay = JSON.parse(readFileSync(new URL('../public/replays/planner.json', import.meta.url), 'utf8'));
  await page.goto('/');
  await page.getByRole('button', { name: 'Compare planner work' }).click();
  for (const plan of ['adaptive', 'static', 'expand', 'exact_filtered']) {
    await page.getByRole('combobox', { name: 'Plan', exact: true }).selectOption(plan);
    const row = replay.results[plan];
    await expect(page.locator('#planner-total')).toContainText(row.counters.distance_evaluations + ' distance evaluations');
    await expect(page.locator('#planner-total')).toContainText(row.returned + ' / ' + replay.k + ' returned');
    await expect(page.locator('#planner-attempts tr')).toHaveCount(row.attempts.length);
    if (plan === 'adaptive' || plan === 'static') {
      await expect(page.locator('#planner-attempts tr').last()).toContainText('Posting fallback');
      const graphWork = row.attempts[0].counters.distance_evaluations +
        (plan === 'static' ? row.attempts[1].counters.distance_evaluations : 0);
      await expect(page.locator('#planner-cost')).toContainText(graphWork + ' graph distances');
    }
  }
});
