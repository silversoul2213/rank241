import './graph.css';

type Plan = 'expand' | 'static' | 'adaptive' | 'exact_filtered';

interface Attempt {
  plan: 'graph_post' | 'exact_filtered';
  limit: number | null;
  returned: number;
  counters: { distance_evaluations: number };
}

interface Outcome {
  counters: { distance_evaluations: number; distinct_scored_slots: number; attempts: number };
  attempts: Attempt[];
  reason: string;
  recall: number;
  returned: number;
}

interface Comparison {
  v: 1;
  records: number;
  eligible: number;
  k: number;
  config: { threshold: number; max_limit: number };
  results: Record<Plan, Outcome>;
}

export async function mountPlanner(panel: HTMLElement): Promise<void> {
  const response = await fetch(new URL('replays/planner.json', document.baseURI));
  if (!response.ok) throw new Error('Build the planner replay with make gate-6.');
  const replay = await response.json() as Comparison;
  if (replay.v !== 1 || Object.values(replay.results).some(outcome =>
    outcome.attempts.length !== outcome.counters.attempts ||
    outcome.counters.distance_evaluations !== outcome.attempts.reduce((total, a) => total + a.counters.distance_evaluations, 0))) {
    throw new Error('Unsupported planner replay.');
  }
  const template = document.querySelector<HTMLTemplateElement>('#planner-template')!;
  panel.replaceChildren(template.content.cloneNode(true));
  const get = <T extends HTMLElement>(id: string) => panel.querySelector<T>('#' + id)!;
  const choose = get<HTMLSelectElement>('planner-select');
  const format = new Intl.NumberFormat('en');
  get('planner-config').textContent = 'Synthetic line · ' + replay.eligible + ' / ' +
    replay.records + ' eligible · threshold ' + replay.config.threshold + ' · cap ' + replay.config.max_limit;

  function render() {
    const outcome = replay.results[choose.value as Plan];
    const work = outcome.counters;
    get('planner-total').textContent = format.format(work.distance_evaluations) + ' distance evaluations · ' +
      format.format(work.distinct_scored_slots) + ' distinct slots · ' + outcome.returned + ' / ' +
      replay.k + ' returned · ' + format.format(100 * outcome.recall) + '% recall';
    get('planner-attempts').replaceChildren(...outcome.attempts.map((attempt, index) => {
      const row = document.createElement('tr');
      const source = attempt.plan === 'graph_post' ? 'Graph shortlist' : index === 0 ? 'Posting scan' : 'Posting fallback';
      for (const value of [index + 1, source, attempt.limit ?? '—', attempt.counters.distance_evaluations, attempt.returned]) {
        const td = document.createElement('td');
        td.textContent = String(value);
        row.append(td);
      }
      return row;
    }));
    const graphWork = outcome.attempts.filter(a => a.plan === 'graph_post')
      .reduce((total, a) => total + a.counters.distance_evaluations, 0);
    get('planner-cost').textContent = outcome.attempts.at(-1)?.plan === 'exact_filtered' && graphWork > 0
      ? format.format(graphWork) + ' graph distances preceded the exact fallback.'
      : outcome.reason === 'retry_cap' ? 'The standalone retry plan stopped at the configured cap.' : '';
  }
  choose.addEventListener('change', render);
  render();
}
