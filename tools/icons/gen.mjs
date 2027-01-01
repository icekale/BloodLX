// Turns icons.json (SVG shapes on a 24-point grid) into app/bloodlx/icon_table.blood, which icons.blood paints.
// usage: node tools/icons/gen.mjs
//
// The canvas draws lines, cubic curves and triangles, so arcs become cubics and a filled shape becomes triangles with a thin line
// round them, as a triangle's own edge is not smoothed. Only the SVG that icons.json uses is read: path, rect, circle, ellipse, g.
// A pixel right on the edge between two triangles may be left out by both. HeartFilled, which is also drawn as large as a cover, lies there twice, a little apart.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const icons = JSON.parse(fs.readFileSync(path.join(here, 'icons.json'), 'utf8'));
const target = path.join(here, '..', '..', 'app', 'bloodlx', 'icon_table.blood');

const WIDTH = { stroke: 1.85, active: 2.1 }; // Lilt's icons.go: the selected icon is drawn a little heavier
const EDGE = 0.5; // a filled shape is drawn this much smaller, under a line twice as wide

const mul = (m, n) => [m[0] * n[0] + m[2] * n[1], m[1] * n[0] + m[3] * n[1], m[0] * n[2] + m[2] * n[3], m[1] * n[2] + m[3] * n[3], m[0] * n[4] + m[2] * n[5] + m[4], m[1] * n[4] + m[3] * n[5] + m[5]];
const at = (m, [x, y]) => [m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5]];

function transform(text) {
  if (!text) return [1, 0, 0, 1, 0, 0];
  const [, name, args] = text.match(/^(\w+)\(([^)]*)\)$/);
  const v = args.trim().split(/[\s,]+/).map(Number);
  if (name === 'matrix') return v;
  if (name === 'translate') return [1, 0, 0, 1, v[0], v[1] || 0];
  throw new Error(`transform ${text}`);
}

/** An SVG arc as cubic curves, by the conversion of the SVG specification's appendix F.6. */
function arc([x1, y1], rx, ry, turn, large, sweep, [x2, y2]) {
  if (turn !== 0 && rx !== ry) throw new Error('a turned ellipse is not read');
  const [dx, dy] = [(x1 - x2) / 2, (y1 - y2) / 2];
  const grow = Math.sqrt(Math.max(1, (dx * dx) / (rx * rx) + (dy * dy) / (ry * ry)));
  rx *= grow;
  ry *= grow;
  const num = Math.max(0, rx * rx * ry * ry - rx * rx * dy * dy - ry * ry * dx * dx);
  const k = (large === sweep ? -1 : 1) * Math.sqrt(num / (rx * rx * dy * dy + ry * ry * dx * dx));
  const [cx, cy] = [(k * rx * dy) / ry + (x1 + x2) / 2, (-k * ry * dx) / rx + (y1 + y2) / 2];
  const a0 = Math.atan2((y1 - cy) / ry, (x1 - cx) / rx);
  let da = Math.atan2((y2 - cy) / ry, (x2 - cx) / rx) - a0;
  if (sweep && da < 0) da += 2 * Math.PI;
  if (!sweep && da > 0) da -= 2 * Math.PI;
  const n = Math.max(1, Math.ceil(Math.abs(da) / (Math.PI / 2) - 1e-9));
  const h = (4 / 3) * Math.tan(da / n / 4);
  const on = (a) => [cx + rx * Math.cos(a), cy + ry * Math.sin(a)];
  const out = [];
  for (let i = 0; i < n; i++) {
    const [a, b] = [a0 + (da * i) / n, a0 + (da * (i + 1)) / n];
    const [p, q] = [i === 0 ? [x1, y1] : on(a), i === n - 1 ? [x2, y2] : on(b)];
    out.push(['C', p, [p[0] - h * rx * Math.sin(a), p[1] + h * ry * Math.cos(a)], [q[0] + h * rx * Math.sin(b), q[1] - h * ry * Math.cos(b)], q]);
  }
  return out;
}

/** A path's text as subpaths: lists of ['L', from, to] and ['C', from, c1, c2, to]. */
function parsePath(d) {
  const tokens = d.match(/[a-zA-Z]|-?(?:\d+\.?\d*|\.\d+)(?:e-?\d+)?/g);
  const subs = [];
  let [i, cmd, cur, start, last, sub] = [0, '', [0, 0], [0, 0], null, null];
  const num = () => Number(tokens[i++]);
  // The two flags of an arc may be written without a space ("0 01 2 3"); icons.json keeps them apart, and this checks it.
  const flag = () => {
    const v = num();
    if (v !== 0 && v !== 1) throw new Error(`arc flag ${v} in ${d}`);
    return v;
  };
  const push = (seg, to) => {
    sub.push(seg);
    cur = to;
  };
  while (i < tokens.length) {
    if (/[a-zA-Z]/.test(tokens[i])) cmd = tokens[i++];
    const rel = cmd === cmd.toLowerCase();
    const pt = () => {
      const p = [num(), num()];
      return rel ? [p[0] + cur[0], p[1] + cur[1]] : p;
    };
    const c = cmd.toUpperCase();
    if (c === 'M') {
      cur = pt();
      start = cur;
      sub = [];
      subs.push(sub);
      cmd = rel ? 'l' : 'L';
      last = null;
      continue;
    }
    if (c === 'Z') {
      if (Math.hypot(cur[0] - start[0], cur[1] - start[1]) > 1e-6) push(['L', cur, start], start);
      sub.closed = true;
      cur = start;
      last = null;
      continue;
    }
    if (sub.closed) {
      sub = [];
      subs.push(sub);
      start = cur;
    }
    if (c === 'L') {
      const p = pt();
      push(['L', cur, p], p);
      last = null;
    } else if (c === 'H' || c === 'V') {
      const v = num();
      const p = c === 'H' ? [rel ? cur[0] + v : v, cur[1]] : [cur[0], rel ? cur[1] + v : v];
      push(['L', cur, p], p);
      last = null;
    } else if (c === 'C' || c === 'S') {
      const c1 = c === 'C' ? pt() : last && last[0] === 'C' ? [2 * cur[0] - last[1][0], 2 * cur[1] - last[1][1]] : cur;
      const c2 = pt();
      const p = pt();
      push(['C', cur, c1, c2, p], p);
      last = ['C', c2];
    } else if (c === 'Q' || c === 'T') {
      const q = c === 'Q' ? pt() : last && last[0] === 'Q' ? [2 * cur[0] - last[1][0], 2 * cur[1] - last[1][1]] : cur;
      const p = pt();
      push(['C', cur, [cur[0] + (2 / 3) * (q[0] - cur[0]), cur[1] + (2 / 3) * (q[1] - cur[1])], [p[0] + (2 / 3) * (q[0] - p[0]), p[1] + (2 / 3) * (q[1] - p[1])], p], p);
      last = ['Q', q];
    } else if (c === 'A') {
      const [rx, ry, turn, large, sweep] = [num(), num(), num(), flag(), flag()];
      const p = pt();
      for (const seg of arc(cur, rx, ry, turn, large, sweep, p)) sub.push(seg);
      cur = p;
      last = null;
    } else throw new Error(`path command ${cmd} in ${d}`);
  }
  return subs.filter((s) => s.length);
}

const ellipse = (cx, cy, rx, ry) => parsePath(`M${cx - rx} ${cy}A${rx} ${ry} 0 1 1 ${cx + rx} ${cy}A${rx} ${ry} 0 1 1 ${cx - rx} ${cy}Z`);
const rect = (x, y, w, h, r) => parsePath(r ? `M${x + r} ${y}H${x + w - r}A${r} ${r} 0 0 1 ${x + w} ${y + r}V${y + h - r}A${r} ${r} 0 0 1 ${x + w - r} ${y + h}H${x + r}A${r} ${r} 0 0 1 ${x} ${y + h - r}V${y + r}A${r} ${r} 0 0 1 ${x + r} ${y}Z` : `M${x} ${y}H${x + w}V${y + h}H${x}Z`);

/** The outline as points, each cubic cut into `cuts` lines. */
function flatten(sub, cuts) {
  const pts = [];
  for (const s of sub) {
    if (s[0] === 'L') pts.push(s[1]);
    else {
      for (let i = 0; i < cuts; i++) {
        const [t, u] = [i / cuts, 1 - i / cuts];
        pts.push([0, 1].map((k) => u * u * u * s[1][k] + 3 * u * u * t * s[2][k] + 3 * u * t * t * s[3][k] + t * t * t * s[4][k]));
      }
    }
  }
  const last = sub[sub.length - 1];
  const end = last[last.length - 1];
  if (Math.hypot(end[0] - pts[0][0], end[1] - pts[0][1]) > 1e-6) pts.push(end);
  return pts.filter((p, i) => i === 0 || Math.hypot(p[0] - pts[i - 1][0], p[1] - pts[i - 1][1]) > 1e-6);
}

const area = (p) => p.reduce((s, a, i) => s + a[0] * p[(i + 1) % p.length][1] - p[(i + 1) % p.length][0] * a[1], 0) / 2;
const cross = (a, b, c) => (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);

/** The polygon moved inwards by `d` at every point. */
function inset(pts, d) {
  const dir = area(pts) > 0 ? 1 : -1;
  return pts.map((p, i) => {
    const [a, b] = [pts[(i + pts.length - 1) % pts.length], pts[(i + 1) % pts.length]];
    const n = (u, v) => {
      const l = Math.hypot(v[0] - u[0], v[1] - u[1]);
      return [(-dir * (v[1] - u[1])) / l, (dir * (v[0] - u[0])) / l];
    };
    const [n1, n2] = [n(a, p), n(p, b)];
    const m = [n1[0] + n2[0], n1[1] + n2[1]];
    const l2 = m[0] * m[0] + m[1] * m[1];
    const k = l2 < 0.5 ? 0 : (2 * d) / l2;
    return [p[0] + m[0] * k, p[1] + m[1] * k];
  });
}

/** Ear clipping: the polygon as triangles. */
function triangles(points) {
  const pts = area(points) > 0 ? points.slice() : points.slice().reverse();
  const out = [];
  while (pts.length > 3) {
    let cut = -1;
    for (let i = 0; i < pts.length && cut < 0; i++) {
      const [a, b, c] = [pts[(i + pts.length - 1) % pts.length], pts[i], pts[(i + 1) % pts.length]];
      if (cross(a, b, c) <= 1e-9) continue;
      const free = pts.every((p) => p === a || p === b || p === c || cross(a, b, p) < 0 || cross(b, c, p) < 0 || cross(c, a, p) < 0);
      if (free) cut = i;
    }
    if (cut < 0) cut = pts.findIndex((b, i) => cross(pts[(i + pts.length - 1) % pts.length], b, pts[(i + 1) % pts.length]) >= -1e-9);
    if (cut < 0) throw new Error('a shape cannot be cut into triangles');
    out.push([pts[(cut + pts.length - 1) % pts.length], pts[cut], pts[(cut + 1) % pts.length]]);
    pts.splice(cut, 1);
  }
  out.push(pts);
  return out;
}

/** An icon as the numbers of the table: 0 width alpha | 1 line | 2 cubic | 3 triangle. */
function shape({ kind, svg }) {
  const out = [];
  let style = '';
  const ink = (width, alpha) => {
    const s = `${width} ${alpha}`;
    if (s !== style) out.push([0, width, alpha]);
    style = s;
  };
  const root = kind === 'fill' ? { fill: 'currentColor', stroke: 'none' } : { fill: 'none', stroke: 'currentColor', 'stroke-width': String(WIDTH[kind]) };
  const stack = [{ m: [1, 0, 0, 1, 0, 0], a: root }];
  for (const [, close, tag, attrs, self] of svg.matchAll(/<(\/?)(\w+)((?:\s+[\w-]+="[^"]*")*)\s*(\/?)>/g)) {
    if (close) {
      stack.pop();
      continue;
    }
    const own = Object.fromEntries([...attrs.matchAll(/([\w-]+)="([^"]*)"/g)].map((x) => [x[1], x[2]]));
    const up = stack[stack.length - 1];
    const m = mul(up.m, transform(own.transform));
    const a = { ...up.a, ...own };
    if (tag === 'g') {
      if (!self) stack.push({ m, a });
      continue;
    }
    const n = (k) => Number(own[k] ?? 0);
    const fills = a.fill !== 'none';
    const strokes = a.stroke !== 'none' && a.stroke !== undefined;
    const fillAlpha = Number(a['fill-opacity'] ?? 1);
    if (tag === 'circle' && fills && !strokes) {
      // A round dot is a line of no length with round ends: the canvas smooths it by itself.
      const c = at(m, [n('cx'), n('cy')]);
      ink(2 * n('r'), fillAlpha);
      out.push([1, ...c, ...c]);
      continue;
    }
    const subs = tag === 'path' ? parsePath(own.d) : tag === 'circle' ? ellipse(n('cx'), n('cy'), n('r'), n('r')) : tag === 'ellipse' ? ellipse(n('cx'), n('cy'), n('rx'), n('ry')) : rect(n('x'), n('y'), n('width'), n('height'), n('rx'));
    const moved = subs.map((s) => s.map((g) => [g[0], ...g.slice(1).map((p) => at(m, p))]));
    if (fills) {
      for (const s of moved) {
        const line = flatten(s, 5);
        if (fillAlpha < 1) {
          ink(0, fillAlpha);
          for (const t of triangles(line)) out.push([3, ...t.flat()]);
        } else {
          const inner = inset(line, EDGE);
          ink(2 * EDGE, 1);
          for (const t of triangles(inner)) out.push([3, ...t.flat()]);
          inner.forEach((p, i) => out.push([1, ...p, ...inner[(i + 1) % inner.length]]));
        }
      }
    }
    if (strokes) {
      ink(Number(a['stroke-width']), Number(a['stroke-opacity'] ?? 1));
      for (const s of moved) for (const g of s) out.push([g[0] === 'L' ? 1 : 2, ...g.slice(1).flat()]);
    }
  }
  const lines = out.filter((o) => o[0] === 1).length + out.filter((o) => o[0] === 2).length * 2;
  const tris = out.filter((o) => o[0] === 3).length;
  if (lines > 256 || tris > 128) throw new Error(`an icon of ${lines} strokes and ${tris} triangles is more than a canvas takes`);
  return out.flat().map((v) => Math.round(v * 1000) / 1000 + 0);
}

const table = [];
const spans = [];
for (const [name, icon] of Object.entries(icons)) {
  const from = table.length;
  table.push(...shape(icon));
  spans.push(`        .${name} => (${from}, ${table.length})`);
}
const lit = (v) => (Number.isInteger(v) ? `${v}.0` : `${v}`);
const rows = [];
for (let i = 0; i < table.length; i += 24) rows.push(`    ${table.slice(i, i + 24).map(lit).join(', ')}`);
fs.writeFileSync(
  target,
  `/// Generated by tools/icons/gen.mjs from tools/icons/icons.json. Do not edit.\n/// Most of the shapes are Lilt's (internal/app/icons.go, AGPL-3.0, see NOTICE).\nnamespace bloodlx\n\n` +
    `/// The icons of the interface. The names ending in On are the selected ones: a little heavier, with a light tint.\n@derive(Copy, Eq)\npub enum Icon {\n${Object.keys(icons).map((n) => `    ${n}`).join('\n')}\n    /// The logo's drop that is a b (icon/logo.svg); icons.blood draws it.\n    Logo\n}\n\n` +
    `/// Where the numbers of an icon are in ICON_TABLE.\npub fn icon_span(icon: Icon) -> (u64, u64) {\n    match icon {\n${spans.join('\n')}\n        .Logo => (0, 0)\n    }\n}\n\n` +
    `/// The shapes, each number of its kind and then its numbers on the 24-point grid: 0 width opacity (of what follows), 1 a line (x y x y),\n/// 2 a cubic curve (x y x y x y x y), 3 a filled triangle (x y x y x y).\npub const ICON_TABLE: [f32; ${table.length}] = [\n${rows.join(',\n')}\n]\n`
);
console.log(`${Object.keys(icons).length} icons, ${table.length} numbers -> ${path.relative(process.cwd(), target)}`);
