import { point, type GridReplay, type State, type Target } from './replay';

const eligible = '#286e5d';
const amber = '#a45f19';
const blue = '#225aa7';

function bounds(grid: GridReplay, ids: number[]) {
  const xy = ids.map(id => point(grid, id));
  return {
    x0: Math.min(...xy.map(p => p[0])) - .5,
    x1: Math.max(...xy.map(p => p[0])) + .5,
    y0: Math.min(...xy.map(p => p[1])) - .5,
    y1: Math.max(...xy.map(p => p[1])) + .5,
  };
}

export function drawPlot(canvas: HTMLCanvasElement, grid: GridReplay, state: State, hits: Target[]): void {
  const ctx = canvas.getContext('2d');
  if (!ctx) return;

  const width = canvas.clientWidth;
  const height = canvas.clientHeight;
  if (width === 0 || height === 0) return;
  const dpr = Math.min(devicePixelRatio, 2);
  if (canvas.width !== Math.round(width * dpr) || canvas.height !== Math.round(height * dpr)) {
    canvas.width = Math.round(width * dpr);
    canvas.height = Math.round(height * dpr);
  }
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  ctx.clearRect(0, 0, width, height);
  const region = bounds(grid, grid.filters[state.tag].eligible_ids);
  const scene = bounds(grid, [...grid.filters.A.eligible_ids, ...grid.filters.B.eligible_ids]);
  const left = 30;
  const top = 12;
  const right = width - 12;
  const bottom = height - 25;
  const scale = Math.min((right - left) / (scene.x1 - scene.x0 + 12),
    (bottom - top) / (scene.y1 - scene.y0 + 12));
  const cx = (scene.x1 + scene.x0) / 2;
  const cy = (scene.y1 + scene.y0) / 2;
  const screenX = (x: number) => (left + right) / 2 + (x - cx) * scale;
  const screenY = (y: number) => (top + bottom) / 2 - (y - cy) * scale;

  ctx.save();
  ctx.beginPath();
  ctx.rect(left, top, right - left, bottom - top);
  ctx.clip();
  ctx.fillStyle = '#dfebe0';
  ctx.fillRect(screenX(region.x0), screenY(region.y1), (region.x1 - region.x0) * scale, (region.y1 - region.y0) * scale);
  ctx.strokeStyle = '#87aa94';
  ctx.lineWidth = 1;
  ctx.setLineDash([4, 4]);
  ctx.strokeRect(screenX(region.x0), screenY(region.y1), (region.x1 - region.x0) * scale,
    (region.y1 - region.y0) * scale);
  ctx.setLineDash([]);

  ctx.fillStyle = '#c7c0ad';
  for (let y = 0; y < grid.height; y++) {
    const py = screenY(y);
    if (py < top || py > bottom) continue;
    for (let x = 0; x < grid.width; x++) {
      const px = screenX(x);
      if (px < left || px > right) continue;
      ctx.fillRect(px - .65, py - .65, 1.3, 1.3);
    }
  }
  ctx.fillStyle = eligible;
  for (const id of grid.filters[state.tag].eligible_ids) {
    const [x, y] = point(grid, id);
    ctx.fillRect(screenX(x) - 1.2, screenY(y) - 1.2, 2.4, 2.4);
  }

  const candidates = state.plan === 'exact_post' ? grid.ranking.slice(0, state.cutoff) : grid.filters[state.tag].eligible_ids;
  ctx.strokeStyle = amber;
  ctx.lineWidth = 1.05;
  ctx.beginPath();
  const radius = Math.min(3.5, scale * .31);
  for (const id of candidates) {
    const [x, y] = point(grid, id);
    const px = screenX(x);
    const py = screenY(y);
    ctx.moveTo(px + radius, py);
    ctx.arc(px, py, radius, 0, 2 * Math.PI);
  }
  ctx.stroke();

  ctx.fillStyle = eligible;
  ctx.beginPath();
  for (const hit of hits) {
    const [x, y] = point(grid, hit.id);
    const px = screenX(x);
    const py = screenY(y);
    ctx.moveTo(px + radius + 1, py);
    ctx.arc(px, py, radius + 1, 0, 2 * Math.PI);
  }
  ctx.fill();
  ctx.strokeStyle = '#fffcf5';
  ctx.lineWidth = 1;
  ctx.stroke();

  const qx = screenX(grid.query[0]);
  const qy = screenY(grid.query[1]);
  ctx.beginPath();
  ctx.moveTo(qx - 8, qy);
  ctx.lineTo(qx + 8, qy);
  ctx.moveTo(qx, qy - 8);
  ctx.lineTo(qx, qy + 8);
  ctx.strokeStyle = '#fffdf6';
  ctx.lineWidth = 4.5;
  ctx.stroke();
  ctx.strokeStyle = blue;
  ctx.lineWidth = 2;
  ctx.stroke();
  ctx.restore();

  ctx.strokeStyle = '#c5baa4';
  ctx.beginPath();
  ctx.moveTo(left, top);
  ctx.lineTo(left, bottom);
  ctx.lineTo(right, bottom);
  ctx.stroke();
  ctx.font = '10px ui-monospace, monospace';
  ctx.fillStyle = '#66604e';
  ctx.textAlign = 'center';
  for (let x = 0; x < grid.width; x += 5) {
    const px = screenX(x);
    if (px > left + 5 && px < right - 5) ctx.fillText(String(x), px, bottom + 14);
  }
  ctx.textAlign = 'right';
  for (let y = 0; y < grid.height; y += 5) {
    const py = screenY(y);
    if (py >= top + 5 && py < bottom - 5) ctx.fillText(String(y), left - 5, py + 3);
  }

  const box = width > 500 ? 74 : 53;
  const insetX = right - box - 5;
  const insetY = top + 3;
  ctx.fillStyle = '#fcf8ed';
  ctx.fillRect(insetX, insetY, box, box + 15);
  ctx.strokeStyle = '#c9bfaa';
  ctx.strokeRect(insetX, insetY, box, box + 15);
  ctx.strokeStyle = '#e4dccb';
  for (let i = 1; i <= 3; i++) {
    const offset = i * box / 4;
    ctx.beginPath();
    ctx.moveTo(insetX + offset, insetY);
    ctx.lineTo(insetX + offset, insetY + box);
    ctx.moveTo(insetX, insetY + offset);
    ctx.lineTo(insetX + box, insetY + offset);
    ctx.stroke();
  }
  ctx.strokeStyle = amber;
  ctx.strokeRect(insetX + Math.max(0, cx + (left - (left + right) / 2) / scale) / grid.width * box,
    insetY + (grid.height - cy - (bottom - top) / (2 * scale)) / grid.height * box,
    Math.min(box - 2, (right - left) / scale / grid.width * box),
    Math.min(box - 2, (bottom - top) / scale / grid.height * box));
  ctx.fillStyle = eligible;
  ctx.fillRect(insetX + region.x0 / grid.width * box, insetY + (grid.height - region.y1) / grid.height * box,
    (region.x1 - region.x0) / grid.width * box, (region.y1 - region.y0) / grid.height * box);
  ctx.fillStyle = blue;
  ctx.fillRect(insetX + grid.query[0] / grid.width * box - 1, insetY + (grid.height - grid.query[1]) / grid.height * box - 1, 3, 3);
  ctx.font = '9px system-ui, sans-serif';
  ctx.textAlign = 'center';
  ctx.fillStyle = '#655a45';
  ctx.fillText('Full grid', insetX + box / 2, insetY + box + 11);
}
