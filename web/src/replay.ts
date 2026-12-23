export type Tag = 'A' | 'B';
export type Plan = 'exact_post' | 'exact_filtered';

export interface Target {
  id: number;
  global_rank: number;
  filtered_rank: number;
  distance: number;
}

interface Work {
  distance_evaluations: number;
}

export interface Filter {
  eligible_ids: number[];
  targets: Target[];
  posting_scan: Work;
}

export interface GridReplay {
  v: 1;
  fixture: 'grid';
  width: number;
  height: number;
  metric: 'l2sq';
  query: [number, number];
  k: number;
  ranking: number[];
  filters: Record<Tag, Filter>;
  initial_limit: number;
  global_scan: Work;
  posting_work: { updates: number; shifted_slots: number };
}

export interface State {
  tag: Tag;
  cutoff: number;
  plan: Plan;
}

export async function loadGrid(): Promise<GridReplay> {
  const response = await fetch(new URL('replays/grid.json', document.baseURI));
  if (!response.ok) {
    throw new Error('The native grid export is unavailable.');
  }
  const grid = await response.json() as GridReplay;
  if (grid.v !== 1 || grid.fixture !== 'grid' || grid.metric !== 'l2sq' ||
      !Array.isArray(grid.ranking) || grid.ranking.length !== grid.width * grid.height ||
      new Set(grid.ranking).size !== grid.ranking.length) {
    throw new Error('Unsupported grid replay.');
  }
  for (const tag of ['A', 'B'] as const) {
    const filter = grid.filters[tag];
    if (filter.targets.length !== grid.k || filter.posting_scan.distance_evaluations !== filter.eligible_ids.length ||
        filter.targets.some(target => grid.ranking[target.global_rank - 1] !== target.id)) {
      throw new Error('Inconsistent rank export.');
    }
  }
  return grid;
}

export function defaultState(grid: GridReplay): State {
  return { tag: 'B', cutoff: grid.initial_limit, plan: 'exact_post' };
}

export function maximumCutoff(grid: GridReplay): number {
  return Math.min(grid.ranking.length, 100 + Math.max(
    grid.filters.A.targets.at(-1)!.global_rank,
    grid.filters.B.targets.at(-1)!.global_rank,
  ));
}

export function readState(grid: GridReplay): State {
  const params = new URLSearchParams(location.hash.slice(1));
  const fallback = defaultState(grid);
  const cutoffParam = params.get('cutoff') ?? '';
  const cutoff = /^[0-9]{1,5}$/.test(cutoffParam) ? Number(cutoffParam) : fallback.cutoff;
  return {
    tag: params.get('filter') === 'A' ? 'A' : 'B',
    cutoff: cutoff >= grid.k && cutoff <= maximumCutoff(grid) ? cutoff : fallback.cutoff,
    plan: params.get('plan') === 'exact_filtered' ? 'exact_filtered' : 'exact_post',
  };
}

export function fragment(state: State): string {
  return '#' + new URLSearchParams({
    filter: state.tag, cutoff: String(state.cutoff), plan: state.plan,
  }).toString();
}

export function point(grid: GridReplay, id: number): [number, number] {
  return [id % grid.width, Math.floor(id / grid.width)];
}

export function visibleHits(grid: GridReplay, state: State): Target[] {
  const { targets } = grid.filters[state.tag];
  return state.plan === 'exact_filtered' ? targets : targets.filter(hit => hit.global_rank <= state.cutoff);
}
