import './style.css';
import { drawPlot } from './plot';
import { defaultState, fragment, loadGrid, maximumCutoff, readState, visibleHits, type GridReplay, type State } from './replay';

function element<T extends HTMLElement>(id: string): T {
  const found = document.getElementById(id);
  if (!found) throw new Error('Missing page element ' + id);
  return found as T;
}

const format = new Intl.NumberFormat('en');

function revealPanel(entry: string, button: string, container: string, load: (panel: HTMLElement) => Promise<void>,
    openOnLoad = false): void {
  element(entry).hidden = false;
  const control = element<HTMLButtonElement>(button);
  const panel = element(container);
  let loaded = false;
  control.addEventListener('click', async () => {
    panel.hidden = !panel.hidden;
    control.setAttribute('aria-expanded', String(!panel.hidden));
    if (panel.hidden || loaded) return;
    control.disabled = true;
    panel.textContent = 'Loading native output…';
    try {
      await load(panel);
      loaded = true;
    } catch (error) {
      panel.textContent = error instanceof Error ? error.message : 'Could not load the replay.';
    } finally {
      control.disabled = false;
      if (openOnLoad && document.activeElement === document.body) control.focus({ preventScroll: true });
    }
  });
  if (openOnLoad) {
    control.click();
    control.scrollIntoView({ block: 'start' });
  }
}

function openReplay(grid: GridReplay): void {
  const canvas = element<HTMLCanvasElement>('map-canvas');
  const range = element<HTMLInputElement>('cutoff');
  const less = element<HTMLButtonElement>('step-back');
  const more = element<HTMLButtonElement>('step-forward');
  const find = element<HTMLButtonElement>('find-first');
  const repair = element<HTMLButtonElement>('repair');
  const share = element<HTMLButtonElement>('share');
  const results = element('results');
  const slots = element('slots');
  const ruler = element('rank-ruler');
  const maximum = maximumCutoff(grid);
  const view = new URLSearchParams(location.search).get('view');
  let state = readState(grid);
  let jumpTimer: number | undefined;

  range.min = String(grid.k);
  range.max = String(maximum);
  element('headline-count').textContent = format.format(grid.filters.B.eligible_ids.length);
  element('query-coordinate').textContent = '(' + grid.query.join(', ') + ')';
  element('workspace').hidden = false;
  element('details').hidden = false;
  element('loading').hidden = true;

  function render(): void {
    const filter = grid.filters[state.tag];
    const hits = visibleHits(grid, state);
    const filterFirst = state.plan === 'exact_filtered';
    const lastTarget = filter.targets.at(-1)!;
    const distances = filterFirst ? filter.posting_scan.distance_evaluations : grid.global_scan.distance_evaluations;
    const eligibleCount = format.format(filter.eligible_ids.length);
    const total = format.format(grid.ranking.length);

    range.value = String(state.cutoff);
    range.disabled = filterFirst;
    range.setAttribute('aria-valuetext', format.format(state.cutoff) + ' retained globally');
    less.disabled = filterFirst || state.cutoff === grid.k;
    more.disabled = filterFirst || state.cutoff === maximum;
    find.disabled = filterFirst;
    element('filter-a').setAttribute('aria-pressed', String(state.tag === 'A'));
    element('filter-b').setAttribute('aria-pressed', String(state.tag === 'B'));
    repair.setAttribute('aria-pressed', String(filterFirst));
    element('cutoff-value').textContent = format.format(state.cutoff);
    element('eligibility').textContent = eligibleCount + ' / ' + total + ' eligible · ' +
      (filter.eligible_ids.length / grid.ranking.length * 100).toLocaleString('en') + '% of grid';
    element('range-explanation').textContent = filterFirst
      ? 'Filter-first scores the posting list directly.'
      : 'Number retained before applying the filter.';

    const marks = new Set([grid.k, ...[filter.targets[0].global_rank, lastTarget.global_rank]
      .filter(rank => rank > grid.k && rank < maximum), maximum]);
    ruler.replaceChildren(...Array.from(marks, rank => {
      const tick = document.createElement('span');
      tick.textContent = String(rank);
      tick.style.left = ((rank - grid.k) / (maximum - grid.k) * 100) + '%';
      return tick;
    }));

    element('count').textContent = hits.length + ' / ' + grid.k + ' returned';
    slots.replaceChildren(...Array.from({ length: grid.k }, (_, index) => {
      const slot = document.createElement('li');
      const hit = hits[index];
      slot.textContent = hit ? String(hit.id) : '—';
      if (hit) slot.classList.add('hit');
      slot.setAttribute('aria-label', hit ? 'ID ' + hit.id + ', global rank ' + hit.global_rank : 'Empty slot');
      return slot;
    }));
    const explanation = element('explanation');
    if (filterFirst) {
      explanation.textContent = 'All ' + filter.targets.length + ' exact neighbors found in the ' + eligibleCount + ' eligible points.';
    } else if (hits.length === 0) {
      explanation.textContent = 'No eligible point is in the retained prefix.';
    } else if (hits.length === filter.targets.length) {
      explanation.textContent = 'ID ' + lastTarget.id + ' fills the last slot at global rank ' + lastTarget.global_rank + '.';
    } else if (hits.length === 1) {
      explanation.textContent = 'ID ' + hits[0].id + ' is the first match, at global rank ' + hits[0].global_rank + '.';
    } else {
      explanation.textContent = 'All ' + filter.targets.length + ' slots fill at cutoff ' + lastTarget.global_rank + '.';
    }

    element('distance-count').textContent = format.format(distances);
    element('distance-detail').textContent = 'The global scan evaluates ' + total + ' distances at every cutoff. ' +
      'Filter-first evaluates ' + format.format(filter.posting_scan.distance_evaluations) + ' distances from the existing posting list.';
    element('posting-detail').textContent = 'Loading this grid made ' + format.format(grid.posting_work.updates) + ' posting updates and shifted ' +
      format.format(grid.posting_work.shifted_slots) + ' slots. Those are load costs.';
    element('text-view').textContent = 'Query (' + grid.query.join(', ') + ') on a ' + grid.width + ' × ' + grid.height +
      ' grid with tag ' + state.tag + '. ' + eligibleCount + ' eligible. ' +
      (filterFirst ? 'Filter-first. ' : format.format(state.cutoff) + ' retained globally. ') +
      hits.length + ' of ' + grid.k + ' returned. ' +
      (hits.length ? 'IDs ' + hits.map(hit => hit.id + ' (rank ' + hit.global_rank + ')').join(', ') + '. ' : '') +
      explanation.textContent;
    const request = { op: 'query', vector: grid.query, tag: state.tag, k: grid.k, plan: state.plan,
      ...(filterFirst ? {} : { limit: state.cutoff }) };
    element('reproduce').textContent = "{ cat fixtures/grid.jsonl; printf '%s\\n' '" +
      JSON.stringify(request) + "'; } |\n  build/release/rank241 batch --dim 2 --input - | tail -n 1";
    drawPlot(canvas, grid, state, hits);
  }

  function setState(next: State, save = true): void {
    window.clearTimeout(jumpTimer);
    state = next;
    if (save && location.hash !== fragment(state)) history.pushState(null, '', fragment(state));
    render();
  }

  function syncHistory(): void {
    setState(readState(grid), false);
  }

  if (location.hash) history.replaceState(null, '', fragment(state));
  window.addEventListener('popstate', syncHistory);
  window.addEventListener('hashchange', syncHistory);
  range.addEventListener('input', () => setState({ ...state, cutoff: Number(range.value) }, false));
  range.addEventListener('change', () => setState({ ...state, cutoff: Number(range.value) }));
  less.addEventListener('click', () => setState({ ...state, cutoff: state.cutoff - 1 }));
  more.addEventListener('click', () => setState({ ...state, cutoff: state.cutoff + 1 }));
  element('filter-a').addEventListener('click', () => setState({ ...state, tag: 'A' }));
  element('filter-b').addEventListener('click', () => setState({ ...state, tag: 'B' }));
  repair.addEventListener('click', () => setState({ ...state,
    plan: state.plan === 'exact_post' ? 'exact_filtered' : 'exact_post' }));
  element('reset').addEventListener('click', () => setState(defaultState(grid)));
  find.addEventListener('click', () => {
    const first = grid.filters[state.tag].targets[0].global_rank;
    if (first <= grid.k) {
      setState({ ...state, cutoff: grid.k });
      return;
    }
    setState({ ...state, cutoff: first - 1 }, false);
    jumpTimer = window.setTimeout(() => setState({ ...state, cutoff: first }), 520);
  });
  share.addEventListener('click', async () => {
    const url = new URL(location.href);
    url.hash = fragment(state);
    url.search = '';
    try {
      await navigator.clipboard.writeText(url.href);
      share.textContent = 'Link copied';
      element('announcement').textContent = 'Case link copied.';
      window.setTimeout(() => { share.textContent = 'Copy case link'; }, 1400);
    } catch {
      if (location.hash !== fragment(state)) history.replaceState(null, '', fragment(state));
      element('announcement').textContent = 'The case link is in the browser address bar.';
      share.textContent = 'Link in address bar';
    }
  });
  document.querySelector('.skip')?.addEventListener('click', event => {
    event.preventDefault();
    results.focus();
    results.scrollIntoView({ block: 'nearest' });
  });
  revealPanel('graph-entry', 'open-graph', 'graph-panel', async panel => {
    const { mountGraph } = await import('./graph-replay');
    await mountGraph(panel, grid, view === 'graph-miss' ? 'graph-miss' : 'graph-grid');
  }, view === 'graph-miss' || view === 'graph-grid');
  revealPanel('planner-entry', 'open-planner', 'planner-panel', async panel => {
    const { mountPlanner } = await import('./planner-replay');
    await mountPlanner(panel);
  }, view === 'planner');
  revealPanel('tickets-entry', 'open-tickets', 'tickets-panel', async panel => {
    const { mountTickets } = await import('./ticket-replay');
    await mountTickets(panel);
  }, view === 'tickets');
  new ResizeObserver(() => drawPlot(canvas, grid, state, visibleHits(grid, state))).observe(canvas);
  render();
  requestAnimationFrame(() => requestAnimationFrame(() => performance.mark('rank241-ready')));
}

loadGrid().then(openReplay).catch(error => {
  const status = element('loading');
  status.hidden = false;
  status.textContent = error instanceof Error ? error.message : 'Could not load the replay.';
});
