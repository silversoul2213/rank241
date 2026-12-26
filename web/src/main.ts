import './style.css';
import { drawPlot } from './plot';
import { defaultState, fragment, loadGrid, maximumCutoff, readState, visibleHits, type GridReplay, type State } from './replay';
import type { GraphCase } from './graph-replay';

function element<T extends HTMLElement>(id: string): T {
  const found = document.getElementById(id);
  if (!found) throw new Error('Missing page element ' + id);
  return found as T;
}

const format = new Intl.NumberFormat('en');

type View = GraphCase | 'planner' | 'tickets';

function readView(): View | null {
  const key = new URLSearchParams(location.search).get('view');
  return key === 'graph-grid' || key === 'graph-miss' || key === 'planner' || key === 'tickets' ? key : null;
}

function caseURL(state: State, view: View | null): URL {
  const url = new URL(location.href);
  url.search = '';
  if (view) url.searchParams.set('view', view);
  url.hash = fragment(state);
  return url;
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
  let state = readState(grid);
  let view: View | null = null;
  let jumpTimer: number | undefined;
  const followup = element('followup');
  const reducedMotion = matchMedia('(prefers-reduced-motion: reduce)');

  range.min = String(grid.k);
  range.max = String(maximum);
  element('headline-count').textContent = format.format(grid.filters.B.eligible_ids.length);
  element('query-coordinate').textContent = '(' + grid.query.join(', ') + ')';
  element('workspace').hidden = false;
  element('details').hidden = false;
  element('loading').hidden = true;
  followup.hidden = false;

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
    element('cutoff-label').textContent = filterFirst ? 'Previous cutoff' : 'Shortlist cutoff';
    element('cutoff-unit').textContent = filterFirst ? 'bypassed' : 'retained';
    element('candidate-legend').textContent = filterFirst ? 'Scored' : 'Shortlisted';
    element('eligibility').textContent = eligibleCount + ' / ' + total + ' eligible · ' +
      (filter.eligible_ids.length / grid.ranking.length * 100).toLocaleString('en') + '% of grid';
    element('range-explanation').textContent = filterFirst
      ? 'The existing tag list supplies the records to score.'
      : `The exact scan scores all ${total} points. It keeps the closest ${format.format(state.cutoff)} before filtering.`;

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
      explanation.textContent = `Filter-first scored ${format.format(distances)} eligible points and found the exact ${filter.targets.length}.`;
    } else if (hits.length === 0) {
      explanation.textContent = 'No eligible point made the shortlist.';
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
    element('reproduce').textContent = "printf '%s\\n' '" + JSON.stringify(request) +
      "' |\n  build/release/rank241 batch --fixture grid --input -";
    drawPlot(canvas, grid, state, hits);
  }

  function setState(next: State, save = true): void {
    window.clearTimeout(jumpTimer);
    state = next;
    const url = caseURL(state, view);
    if (save && location.href !== url.href) history.pushState(null, '', url);
    render();
  }

  const graphPanel = element('graph-panel');
  let graph: Promise<(key: GraphCase) => Promise<void>> | undefined;
  const panels = [
    { key: 'graph', initial: 'graph-miss' as const, load: async (next: View) => {
      if (next !== 'graph-grid' && next !== 'graph-miss') return;
      graph ??= import('./graph-replay').then(({ mountGraph }) => mountGraph(graphPanel, grid, setView));
      const select = await graph;
      if (view === next) await select(next);
    } },
    { key: 'tickets', initial: 'tickets' as const, load: async () => {
      const { mountTickets } = await import('./ticket-replay');
      if (view === 'tickets') await mountTickets(element('tickets-panel'));
    } },
    { key: 'planner', initial: 'planner' as const, load: async () => {
      const { mountPlanner } = await import('./planner-replay');
      if (view === 'planner') await mountPlanner(element('planner-panel'));
    } },
  ];

  function panelKey(next: View | null): string | null {
    return next === 'graph-grid' || next === 'graph-miss' ? 'graph' : next;
  }

  function showView(next: View | null, scroll = false): void {
    if (view === next) return;
    view = next;
    for (const entry of panels) {
      const control = element('open-' + entry.key);
      const panel = element(entry.key + '-panel');
      const active = panelKey(next) === entry.key;
      if (!active && panel.contains(document.activeElement)) control.focus({ preventScroll: true });
      panel.hidden = !active;
      control.setAttribute('aria-expanded', String(active));
      if (active && next) {
        if (entry.key !== 'graph' || !graph) panel.textContent = 'Loading native output…';
        void entry.load(next).catch(error => {
          if (view === next) panel.textContent = error instanceof Error ? error.message : 'Could not load the replay.';
        }).finally(() => {
          if (scroll && view === next) followup.scrollIntoView({ block: 'start' });
        });
      }
    }
    if (scroll && next) followup.scrollIntoView({ block: 'start' });
  }

  function setView(next: View | null, scroll = false): void {
    const url = caseURL(state, next);
    if (location.href !== url.href) history.pushState(null, '', url);
    showView(next, scroll);
  }

  function syncHistory(): void {
    setState(readState(grid), false);
    showView(readView());
  }

  for (const entry of panels) {
    element('open-' + entry.key).addEventListener('click', () => {
      const open = panelKey(view) !== entry.key;
      setView(open ? entry.initial : null, open);
    });
  }
  const initial = readView();
  if (location.search || location.hash) history.replaceState(null, '', caseURL(state, initial));
  showView(initial, true);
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
  element('reset').addEventListener('click', () => {
    showView(null);
    setState(defaultState(grid));
  });
  find.addEventListener('click', () => {
    const first = grid.filters[state.tag].targets[0].global_rank;
    if (first <= grid.k || reducedMotion.matches) {
      setState({ ...state, cutoff: Math.max(first, grid.k) });
      return;
    }
    setState({ ...state, cutoff: first - 1 }, false);
    jumpTimer = window.setTimeout(() => setState({ ...state, cutoff: first }), 520);
  });
  share.addEventListener('click', async () => {
    const url = caseURL(state, view);
    try {
      await navigator.clipboard.writeText(url.href);
      share.textContent = 'Link copied';
      element('announcement').textContent = 'Case link copied.';
      window.setTimeout(() => { share.textContent = 'Copy case link'; }, 1400);
    } catch {
      if (location.href !== url.href) history.replaceState(null, '', url);
      element('announcement').textContent = 'The case link is in the browser address bar.';
      share.textContent = 'Link in address bar';
    }
  });
  document.querySelector('.skip')?.addEventListener('click', event => {
    event.preventDefault();
    results.focus();
    results.scrollIntoView({ block: 'nearest' });
  });
  new ResizeObserver(() => drawPlot(canvas, grid, state, visibleHits(grid, state))).observe(canvas);
  render();
  requestAnimationFrame(() => requestAnimationFrame(() => performance.mark('rank241-ready')));
}

loadGrid().then(openReplay).catch(error => {
  const status = element('loading');
  status.hidden = false;
  status.textContent = error instanceof Error ? error.message : 'Could not load the replay.';
});
