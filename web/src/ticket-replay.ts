import './graph.css';

interface TicketReplay {
  v: 1;
  dataset: 'BANKING77';
  run_id: string;
  query_id: string;
  intent: string;
  excerpt?: string;
  tag: string;
  limit: number;
  eligible: number;
  k: number;
  ids: number[];
  exact_ids: number[];
  targets: { id: number; global_rank: number; returned: boolean; cause: string }[];
  recall: number;
  fill: number;
  underfilled: number;
  n: number;
}

export async function mountTickets(panel: HTMLElement): Promise<void> {
  const response = await fetch(new URL('replays/tickets.json', document.baseURI));
  if (!response.ok || !response.headers.get('content-type')?.includes('json')) {
    throw new Error('Build the held-out ticket replay with make report.');
  }
  const replay = await response.json() as TicketReplay;
  if (replay.v !== 1 || replay.dataset !== 'BANKING77' || replay.targets.length !== replay.exact_ids.length ||
      replay.targets.some((target, index) => target.id !== replay.exact_ids[index])) {
    throw new Error('Unsupported ticket replay format.');
  }
  const template = document.querySelector<HTMLTemplateElement>('#tickets-template')!;
  panel.replaceChildren(template.content.cloneNode(true));
  panel.dataset.runId = replay.run_id;
  const get = (id: string) => panel.querySelector<HTMLElement>('#' + id)!;
  const number = new Intl.NumberFormat('en');
  get('ticket-query').textContent = replay.excerpt ?? replay.query_id;
  get('ticket-meta').textContent = 'Intent ' + replay.intent.replaceAll('_', ' ') + ' · filter ' +
    replay.tag + ' · ' + number.format(replay.eligible) + ' eligible · L ' + replay.limit;
  get('ticket-results').textContent = 'Returned ' + replay.ids.length + ' / ' + replay.k + ' · ' +
    number.format(100 * replay.recall) + '% recall' +
    (replay.ids.length ? ' · IDs ' + replay.ids.join(', ') : '');
  get('ticket-targets').replaceChildren(...replay.targets.map(target => {
    const row = document.createElement('tr');
    for (const value of [target.id, target.global_rank, target.returned ? 'Yes' : 'No', target.cause.replaceAll('_', ' ')]) {
      const cell = document.createElement('td');
      cell.textContent = String(value);
      row.append(cell);
    }
    return row;
  }));
  get('ticket-fraction').textContent = number.format(replay.underfilled) + ' of ' + number.format(replay.n) +
    ' held-out broad-filter queries underfilled at this configuration.';
}
