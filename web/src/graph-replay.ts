import Ajv2020 from 'ajv/dist/2020';
import caseSchema from '../../schemas/case-v1.json';
import eventSchema from '../../schemas/event-v1.json';
import { point, type GridReplay } from './replay';
import './graph.css';

interface EventRow {
  seq: number;
  event: string;
  layer: number;
  id?: number;
  parent_id?: number;
  distance?: number;
}

interface TargetRow {
  id: number;
  global_rank: number;
  filtered_rank: number;
  in_prefix: boolean;
  in_shortlist: boolean;
  returned: boolean;
  cause: string;
  trace_state: string;
  scored_upper: boolean | null;
}

interface Manifest {
  case_id: string;
  fixture: string;
  dimensions: number;
  query: { vector: number[]; tag?: string; limit: number; ef_search: number };
  trace: { truncated: boolean; events: number };
  exact_ids: number[];
  observed_ids: number[];
  recall: number | null;
  targets: TargetRow[];
  result: { counters: { distance_evaluations: number } };
  reproduce: string;
}

interface Playback {
  case: Manifest;
  events: EventRow[];
}

export type GraphCase = 'graph-grid' | 'graph-miss';
const ajv = new Ajv2020({ allowUnionTypes: true });
const validCase = ajv.compile(caseSchema);
const validEvent = ajv.compile(eventSchema);
const cache = new Map<GraphCase, Playback>();

async function load(key: GraphCase): Promise<Playback> {
  const saved = cache.get(key);
  if (saved) return saved;
  const response = await fetch(new URL('replays/' + key + '.json', document.baseURI));
  if (!response.ok) throw new Error('Build the graph replay with make gate-4.');
  const replay = await response.json() as Playback;
  if (!validCase(replay.case) || !Array.isArray(replay.events) ||
      replay.events.length !== replay.case.trace.events ||
      replay.events.some((event, index) => !validEvent(event) || event.seq !== index + 1)) {
    throw new Error('Unsupported graph replay format.');
  }
  cache.set(key, replay);
  return replay;
}

function plot(canvas: HTMLCanvasElement, grid: GridReplay, manifest: Manifest, events: EventRow[], focus: number) {
  const ctx = canvas.getContext('2d');
  const width = canvas.clientWidth;
  const height = canvas.clientHeight;
  if (!ctx || !width || !height) return;
  const dpr = Math.min(2, devicePixelRatio);
  canvas.width = Math.round(width * dpr);
  canvas.height = Math.round(height * dpr);
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  const size = Math.min(width, height) - 28;
  const scale = size / Math.max(grid.width, grid.height);
  const offsetX = (width - size) / 2;
  const offsetY = (height - size) / 2;
  const transform = ([x, y]: [number, number]): [number, number] => [
    offsetX + (x + .5) * scale, offsetY + (grid.height - y - .5) * scale,
  ];
  const pixel = (id: number) => transform(point(grid, id));
  ctx.strokeStyle = '#c9bfac';
  ctx.strokeRect(offsetX, offsetY, size, size);
  ctx.strokeStyle = '#dcd4c1';
  for (let n = 1; n < 4; n++) {
    const step = n * size / 4;
    ctx.beginPath();
    ctx.moveTo(offsetX + step, offsetY);
    ctx.lineTo(offsetX + step, offsetY + size);
    ctx.moveTo(offsetX, offsetY + step);
    ctx.lineTo(offsetX + size, offsetY + step);
    ctx.stroke();
  }
  const tag = manifest.query.tag;
  if (tag === 'A' || tag === 'B') {
    ctx.fillStyle = '#82a999';
    for (const id of grid.filters[tag].eligible_ids) {
      const [x, y] = pixel(id);
      ctx.fillRect(x - .75, y - .75, 1.5, 1.5);
    }
  }
  ctx.strokeStyle = 'rgba(149, 86, 20, .56)';
  ctx.beginPath();
  for (const event of events) {
    if (event.event !== 'score' || event.id === undefined || event.parent_id === undefined) continue;
    ctx.moveTo(...pixel(event.parent_id));
    ctx.lineTo(...pixel(event.id));
  }
  ctx.stroke();
  const last = events.at(-1);
  if (last?.id !== undefined) {
    ctx.beginPath();
    ctx.arc(...pixel(last.id), 3.5, 0, 2 * Math.PI);
    ctx.fillStyle = '#a45f19';
    ctx.fill();
  }
  const [qx, qy] = transform([manifest.query.vector[0], manifest.query.vector[1]]);
  ctx.beginPath();
  ctx.moveTo(qx - 5, qy);
  ctx.lineTo(qx + 5, qy);
  ctx.moveTo(qx, qy - 5);
  ctx.lineTo(qx, qy + 5);
  ctx.strokeStyle = '#225aa7';
  ctx.lineWidth = 2;
  ctx.stroke();
  if (Number.isSafeInteger(focus)) {
    ctx.strokeStyle = '#106b5c';
    ctx.beginPath();
    ctx.arc(...pixel(focus), 6, 0, 2 * Math.PI);
    ctx.stroke();
  }
}

export function mountGraph(panel: HTMLElement, grid: GridReplay, onCase: (key: GraphCase) => void):
    (key: GraphCase) => Promise<void> {
  const template = document.querySelector<HTMLTemplateElement>('#graph-template')!;
  let playback: Playback | undefined;
  let requested: GraphCase | undefined;
  panel.replaceChildren(template.content.cloneNode(true));
  const get = <T extends HTMLElement>(id: string) => panel.querySelector<T>('#' + id)!;
  const choose = get<HTMLSelectElement>('graph-case');
  const layer = get<HTMLSelectElement>('graph-layer');
  const target = get<HTMLSelectElement>('graph-target');
  const range = get<HTMLInputElement>('graph-step');
  const canvas = get<HTMLCanvasElement>('graph-canvas');
  let events: EventRow[] = [];

  function option(value: number): HTMLOptionElement {
    const entry = document.createElement('option');
    entry.value = entry.textContent = String(value);
    return entry;
  }

  function renderStep() {
    if (!playback) return;
    const index = Number(range.value);
    const step = events[index];
    const score = step?.distance === undefined ? '' : ' · distance ' + step.distance.toFixed(4);
    get('graph-event').textContent = step ? (index + 1) + ' / ' + events.length + ' · ' + step.event +
      (step.id === undefined ? '' : ' ID ' + step.id) + score : 'No events on this layer.';
    get<HTMLButtonElement>('graph-prev').disabled = index === 0;
    get<HTMLButtonElement>('graph-next').disabled = index >= events.length - 1;
    const selected = playback.case.targets.find(row => String(row.id) === target.value);
    canvas.hidden = playback.case.fixture !== 'grid';
    if (!canvas.hidden) plot(canvas, grid, playback.case, events.slice(0, index + 1), selected?.id ?? NaN);
  }

  function renderTarget() {
    if (!playback) return;
    const selected = playback.case.targets.find(row => String(row.id) === target.value);
    get('graph-target-evidence').textContent = selected
      ? `ID ${selected.id} · ${selected.cause.replaceAll('_', ' ')} · ${selected.trace_state.replaceAll('_', ' ')}`
      : 'No eligible target.';
    get('graph-rank').textContent = selected ? String(selected.global_rank) : '—';
    get('graph-prefix').textContent = selected ? `${selected.in_prefix ? 'Yes' : 'No'} · top ${playback.case.query.limit}` : '—';
    get('graph-scored').textContent = !selected || selected.trace_state === 'unknown' ? 'Unknown'
      : selected.trace_state === 'never_scored' ? (selected.scored_upper ? 'No · scored above layer 0' : 'No') : 'Yes';
    get('graph-repair').textContent = selected && playback.case.exact_ids.includes(selected.id) ? 'Returns this ID' : '—';
    for (const row of get('graph-table').querySelectorAll('tr')) {
      row.toggleAttribute('data-focused-target', row.dataset.id === target.value);
    }
    renderStep();
  }

  function handleLayer() {
    if (!playback) return;
    events = playback.events.filter(event => event.layer === Number(layer.value));
    range.max = String(Math.max(0, events.length - 1));
    range.value = '0';
    renderStep();
  }

  function renderCase(current: Playback) {
    const manifest = current.case;
    const topology = manifest.fixture === 'grid' ? 'Synthetic grid' : `Synthetic smoke vectors · ${manifest.dimensions} dimensions`;
    get('graph-work').textContent = topology + ' · L ' + manifest.query.limit + ' · ef_search ' +
      manifest.query.ef_search + ' · ' + manifest.result.counters.distance_evaluations + ' distance evaluations · ' +
      manifest.observed_ids.length + ' / ' + manifest.exact_ids.length + ' returned' +
      (manifest.recall === null ? '' : ' · ' + (100 * manifest.recall).toLocaleString('en') + '% recall') +
      (manifest.trace.truncated ? ' · truncated trace' : '');
    const layers = [...new Set(current.events.map(event => event.layer))].sort((a, b) => a - b);
    layer.replaceChildren(...layers.map(option));
    target.replaceChildren(...manifest.targets.map(row => option(row.id)));
    const lost = manifest.targets.find(row => !row.returned);
    if (lost) target.value = String(lost.id);
    get('graph-table').replaceChildren(...manifest.targets.map(row => {
      const tr = document.createElement('tr');
      tr.dataset.id = String(row.id);
      for (const value of [row.id, row.global_rank, row.in_prefix, row.in_shortlist, row.returned]) {
        const td = document.createElement('td');
        td.textContent = typeof value === 'boolean' ? (value ? 'Yes' : 'No') : String(value);
        tr.append(td);
      }
      return tr;
    }));
    get('graph-command').textContent = manifest.reproduce;
    get('graph-findings').hidden = false;
    get('graph-layout').hidden = false;
    get('graph-reproduce').hidden = false;
    handleLayer();
    renderTarget();
    panel.dataset.caseId = manifest.case_id;
  }

  choose.addEventListener('change', () => onCase(choose.value === 'graph-miss' ? 'graph-miss' : 'graph-grid'));
  layer.addEventListener('change', handleLayer);
  target.addEventListener('change', renderTarget);
  range.addEventListener('input', renderStep);
  get('graph-replay').addEventListener('click', () => {
    layer.selectedIndex = 0;
    handleLayer();
  });
  get('graph-end').addEventListener('click', () => { range.value = range.max; renderStep(); });
  get('graph-prev').addEventListener('click', () => { range.stepDown(); renderStep(); });
  get('graph-next').addEventListener('click', () => { range.stepUp(); renderStep(); });
  new ResizeObserver(renderStep).observe(canvas);

  return async (key: GraphCase) => {
    requested = key;
    choose.value = key;
    playback = undefined;
    delete panel.dataset.caseId;
    get('graph-work').textContent = '';
    get('graph-findings').hidden = true;
    get('graph-layout').hidden = true;
    get('graph-reproduce').hidden = true;
    const status = get('graph-status');
    status.textContent = 'Loading native output…';
    status.hidden = false;
    try {
      const current = await load(key);
      if (requested !== key) return;
      playback = current;
      status.hidden = true;
      renderCase(current);
    } catch (error) {
      if (requested === key) status.textContent = error instanceof Error ? error.message : 'Could not load this case.';
    }
  };
}
