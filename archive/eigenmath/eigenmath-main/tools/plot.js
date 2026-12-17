#!/usr/bin/env node
/*
 * plot.js -- give the compiled C engine (eigenmath.exe) real plotting.
 *
 * The C build cannot draw by itself: src/main.c's eval_draw() is a stub that
 * pushes NIL and returns, so `draw(x^2)` on the command line prints nothing.
 * This tool samples an expression through eigenmath.exe and writes a
 * standalone SVG.
 *
 * Usage:
 *   node tools/plot.js "x^2"
 *   node tools/plot.js "1/x" --min -5 --max 5 --out inv.svg
 *   node tools/plot.js --x "cos(t)" --y "sin(3*t)" --min 0 --max 6.283185307
 *   node tools/plot.js "sin(x)" --ymin -2 --ymax 2 --samples 400
 *
 * How sampling works
 * ------------------
 * The engine language has no try/catch, and run() sets its setjmp at the top,
 * so one `Stop: divide by zero` aborts the whole script. But main() calls
 * run() once per argv file, so errors are isolated per *file*. We therefore
 * write one file per sample and hand the whole batch to a single process.
 */

'use strict';

const { execFileSync } = require('node:child_process');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const REPO = path.resolve(__dirname, '..');

// ---------------------------------------------------------------- options

function parseArgs(argv) {
  const o = {
    expr: null, xExpr: null, yExpr: null,
    varname: null,
    min: -10, max: 10,
    ymin: null, ymax: null,
    xmin: null, xmax: null,
    samples: 800,
    out: 'plot.svg',
    width: 720, height: 480,
    title: null,
    exe: path.join(REPO, 'eigenmath.exe'),
    batch: 64,
  };
  const pos = [];
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    const next = () => { if (i + 1 >= argv.length) throw new Error('missing value for ' + a); return argv[++i]; };
    switch (a) {
      case '-h': case '--help': o.help = true; break;
      case '--x': o.xExpr = next(); break;
      case '--y': o.yExpr = next(); break;
      case '--var': o.varname = next(); break;
      case '--min': o.min = parseFloat(next()); break;
      case '--max': o.max = parseFloat(next()); break;
      case '--ymin': o.ymin = parseFloat(next()); break;
      case '--ymax': o.ymax = parseFloat(next()); break;
      case '--xmin': o.xmin = parseFloat(next()); break;
      case '--xmax': o.xmax = parseFloat(next()); break;
      case '-n': case '--samples': o.samples = parseInt(next(), 10); break;
      case '-o': case '--out': o.out = next(); break;
      case '--width': o.width = parseInt(next(), 10); break;
      case '--height': o.height = parseInt(next(), 10); break;
      case '--title': o.title = next(); break;
      case '--exe': o.exe = next(); break;
      case '--batch': o.batch = parseInt(next(), 10); break;
      default:
        if (a.startsWith('-')) throw new Error('unknown option ' + a);
        pos.push(a);
    }
  }
  if (!o.xExpr && pos.length) o.expr = pos[0];
  if (o.xExpr && !o.yExpr) throw new Error('--x requires --y');
  return o;
}

function usage() {
  return [
    'usage: node tools/plot.js <expr> [options]',
    '       node tools/plot.js --x <fx(t)> --y <fy(t)> [options]',
    '',
    '  --min, --max N     range of the independent variable (default -10..10)',
    '  --xmin, --xmax N   force the horizontal window (default: fitted for',
    '                     parametric plots, the --min/--max domain otherwise)',
    '  --ymin, --ymax N   force the y window (default: fitted to the data)',
    '  -n, --samples N    number of samples (default 800)',
    '  -o, --out FILE     output SVG (default plot.svg)',
    '  --var NAME         independent variable (default x, or t if parametric)',
    '  --width, --height  canvas size (default 720x480)',
    '  --title TEXT       caption drawn under the plot',
    '  --exe PATH         engine binary (default ./eigenmath.exe)',
    '',
    'examples:',
    '  node tools/plot.js "x^2"',
    '  node tools/plot.js "1/x" --min -5 --max 5 -o inv.svg',
    '  node tools/plot.js "sin(x)/x" --ymin -0.5 --ymax 1.2',
    '  node tools/plot.js --x "cos(t)" --y "sin(3*t)" --min 0 --max 6.283185307',
  ].join('\n');
}

// ------------------------------------------------------------ sampling

// Format a JS number as a literal the engine's scanner accepts.
// The scanner has no exponent notation, so avoid it.
function numLit(v) {
  if (!Number.isFinite(v)) return '0';
  if (Number.isInteger(v) && Math.abs(v) < 1e15) return String(v);
  if (Math.abs(v) < 1e-12) return '0';
  let s = v.toFixed(15);
  s = s.replace(/0+$/, '').replace(/\.$/, '');
  if (s === '-0') s = '0';
  return s;
}

function samplePoints(opts, varName, exprs) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'eigen-plot-'));
  const n = opts.samples;
  const files = [];
  try {
    for (let i = 0; i < n; i++) {
      const t = n === 1 ? opts.min : opts.min + (opts.max - opts.min) * i / (n - 1);
      const body =
        'tty=1\n' +
        varName + '=' + numLit(t) + '\n' +
        'print(' + exprs.map(e => 'float(' + e + ')').join(',') + ')\n';
      const f = path.join(dir, i + '.txt');
      fs.writeFileSync(f, body, 'ascii');
      files.push(f);
    }
    return runBatches(opts, files, exprs.length);
  } finally {
    try { fs.rmSync(dir, { recursive: true, force: true }); } catch (_) { /* ignore */ }
  }
}

function runBatches(opts, files, nvals) {
  const out = new Array(files.length).fill(null);
  for (let start = 0; start < files.length; start += opts.batch) {
    const chunk = files.slice(start, start + opts.batch);
    let stdout = '';
    try {
      stdout = execFileSync(opts.exe, chunk, { encoding: 'utf8', maxBuffer: 1 << 26 });
    } catch (e) {
      stdout = (e && e.stdout) ? String(e.stdout) : '';
    }
    parseChunk(stdout, out, start, nvals);
  }
  return out;
}

// Parse one printed value. Returns null when the line is not a plain real
// number (a complex result like "1.41421 i", or a source echo).
//
// Note: the engine does NOT use e-notation. A double with a large or small
// magnitude comes out of infixform as two tokens, e.g.
//     -1.79588 10^(-10)      1.79588 10^(10)
// so that form has to be recognised explicitly.
function parseNumber(line) {
  let m = /^([-+]?(?:\d+\.?\d*|\.\d+))\s+10\^\(?([-+]?\d+)\)?$/.exec(line);
  if (m) return parseFloat(m[1]) * Math.pow(10, parseInt(m[2], 10));
  m = /^[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?$/.exec(line);
  if (m) return parseFloat(line);
  return null;
}

// One file == one sample == nvals printed numbers, or a source echo + "Stop:".
function parseChunk(stdout, out, offset, nvals) {
  const lines = stdout.split(/\r?\n/);
  let si = offset, vi = 0, cur = [];
  const commit = () => {
    if (si < out.length) out[si] = cur.length === nvals ? cur.slice() : null;
    si++; vi = 0; cur = [];
  };
  for (const raw of lines) {
    const line = raw.trim();
    if (line === '') continue;
    if (line.startsWith('Stop:')) { commit(); continue; }
    if (!/^[-+.\d]/.test(line)) continue; // source echo of a failing statement
    const v = parseNumber(line);
    cur.push(v === null ? NaN : v); // complex or otherwise unusable -> NaN
    vi++;
    if (vi >= nvals) commit();
  }
}

// Robust window: reject asymptote spikes using a median/MAD scale.
function fitRange(values, forceLo, forceHi) {
  const vs = values.filter(Number.isFinite).sort((a, b) => a - b);
  if (!vs.length) return [-1, 1];
  const med = vs[Math.floor(vs.length / 2)];
  const dev = vs.map(v => Math.abs(v - med)).sort((a, b) => a - b);
  const R = dev[Math.floor(dev.length * 0.9)];
  let lo = vs[0], hi = vs[vs.length - 1];
  if (R > 0) {
    const k = 6 * R;
    lo = Math.max(lo, med - k);
    hi = Math.min(hi, med + k);
  }
  if (!(hi > lo)) { const c = (hi + lo) / 2 || 0; lo = c - 1; hi = c + 1; }
  const pad = (hi - lo) * 0.06;
  lo -= pad; hi += pad;
  if (forceLo !== null && Number.isFinite(forceLo)) lo = forceLo;
  if (forceHi !== null && Number.isFinite(forceHi)) hi = forceHi;
  return [lo, hi];
}

// Resolve raw samples into (x, y) data pairs.
//   explicit:    x is the sampled parameter, y is the single printed value
//   parametric:  x is the first printed value, y the second; the parameter
//                itself is NOT a coordinate.
function toXY(opts, pts, parametric) {
  const n = pts.length;
  return pts.map((p, i) => {
    if (!p) return null;
    if (parametric) {
      const [x, y] = p;
      return (Number.isFinite(x) && Number.isFinite(y)) ? [x, y] : null;
    }
    const t = n === 1 ? opts.min : opts.min + (opts.max - opts.min) * i / (n - 1);
    return Number.isFinite(p[0]) ? [t, p[0]] : null;
  });
}

// ---------------------------------------------------------------- svg

function niceStep(range, target) {
  const raw = range / Math.max(1, target);
  const mag = Math.pow(10, Math.floor(Math.log10(raw)));
  const norm = raw / mag;
  const step = norm <= 1 ? 1 : norm <= 2 ? 2 : norm <= 5 ? 5 : 10;
  return step * mag;
}

function fmtTick(v, step) {
  if (Math.abs(v) < step * 1e-9) return '0';
  const dec = Math.max(0, -Math.floor(Math.log10(step)));
  let s = v.toFixed(Math.min(dec, 8));
  if (s.includes('.')) s = s.replace(/0+$/, '').replace(/\.$/, '');
  return s;
}

function buildSvg(opts, xy, parametric, caption) {
  const W = opts.width, H = opts.height;
  const M = { l: 64, r: 26, t: 34, b: caption ? 58 : 44 };
  const pw = W - M.l - M.r, ph = H - M.t - M.b;

  const xs = xy.map(p => (p ? p[0] : NaN));
  const ys = xy.map(p => (p ? p[1] : NaN));

  // Horizontal window: for an explicit plot the domain is the sampling range;
  // for a parametric plot it has to be fitted to the traced curve.
  let xlo, xhi;
  if (opts.xmin !== null && opts.xmax !== null) { xlo = opts.xmin; xhi = opts.xmax; }
  else if (parametric) { [xlo, xhi] = fitRange(xs, null, null); }
  else { xlo = opts.min; xhi = opts.max; }

  const [ylo0, yhi0] = fitRange(ys, opts.ymin, opts.ymax);
  let [ylo, yhi] = [ylo0, yhi0];

  // Parametric curves are geometric shapes, so use equal scale on both axes
  // unless the caller pinned a window. Otherwise a circle renders as an
  // ellipse purely because the plot area is not square.
  const forced = opts.xmin !== null || opts.xmax !== null || opts.ymin !== null || opts.ymax !== null;
  if (parametric && !forced) {
    const s = Math.max((xhi - xlo) / pw, (yhi - ylo) / ph);
    const cx = (xlo + xhi) / 2, cy = (ylo + yhi) / 2;
    xlo = cx - s * pw / 2; xhi = cx + s * pw / 2;
    ylo = cy - s * ph / 2; yhi = cy + s * ph / 2;
  }

  const mapX = x => M.l + (x - xlo) / (xhi - xlo) * pw;
  const mapY = y => M.t + (yhi - y) / (yhi - ylo) * ph;

  const sx = niceStep(xhi - xlo, 8);
  const sy = niceStep(yhi - ylo, 6);

  const parts = [];
  parts.push(`<svg xmlns="http://www.w3.org/2000/svg" width="${W}" height="${H}" viewBox="0 0 ${W} ${H}">`);
  parts.push(`<style>
  .bg{fill:#fff}
  .grid{stroke:#e5e7eb;stroke-width:1}
  .axis{stroke:#9ca3af;stroke-width:1}
  .tick{fill:#6b7280;font:11px ui-sans-serif,system-ui,sans-serif}
  .cap{fill:#6b7280;font:12px ui-sans-serif,system-ui,sans-serif}
  .curve{fill:none;stroke:#2563eb;stroke-width:2;stroke-linejoin:round;stroke-linecap:round}
  @media (prefers-color-scheme:dark){
    .bg{fill:#0f1115}.grid{stroke:#262b36}.axis{stroke:#6b7280}
    .tick{fill:#8b93a1}.cap{fill:#8b93a1}.curve{stroke:#60a5fa}
  }
</style>`);
  parts.push(`<rect class="bg" x="0" y="0" width="${W}" height="${H}"/>`);
  parts.push(`<clipPath id="plot"><rect x="${M.l}" y="${M.t}" width="${pw}" height="${ph}"/></clipPath>`);

  // grid + ticks
  const grid = [], ticks = [];
  for (let v = Math.ceil(xlo / sx) * sx; v <= xhi + sx * 1e-6; v += sx) {
    const X = mapX(v);
    grid.push(`<line class="grid" x1="${X.toFixed(2)}" y1="${M.t}" x2="${X.toFixed(2)}" y2="${M.t + ph}"/>`);
    ticks.push(`<text class="tick" x="${X.toFixed(2)}" y="${(M.t + ph + 16).toFixed(2)}" text-anchor="middle">${fmtTick(v, sx)}</text>`);
  }
  for (let v = Math.ceil(ylo / sy) * sy; v <= yhi + sy * 1e-6; v += sy) {
    const Y = mapY(v);
    grid.push(`<line class="grid" x1="${M.l}" y1="${Y.toFixed(2)}" x2="${M.l + pw}" y2="${Y.toFixed(2)}"/>`);
    ticks.push(`<text class="tick" x="${(M.l - 8).toFixed(2)}" y="${(Y + 4).toFixed(2)}" text-anchor="end">${fmtTick(v, sy)}</text>`);
  }
  parts.push('<g>' + grid.join('') + '</g>');

  // axes through the origin when visible
  if (ylo <= 0 && yhi >= 0) {
    const Y = mapY(0);
    parts.push(`<line class="axis" x1="${M.l}" y1="${Y.toFixed(2)}" x2="${M.l + pw}" y2="${Y.toFixed(2)}"/>`);
  }
  if (xlo <= 0 && xhi >= 0) {
    const X = mapX(0);
    parts.push(`<line class="axis" x1="${X.toFixed(2)}" y1="${M.t}" x2="${X.toFixed(2)}" y2="${M.t + ph}"/>`);
  }

  // curve: pen up on gaps, non-finite values and points outside the window
  const padX = (xhi - xlo) * 0.02, padY = (yhi - ylo) * 0.02;
  let d = '', pen = false;
  for (const p of xy) {
    if (!p) { pen = false; continue; }
    const [x, y] = p;
    if (x < xlo - padX || x > xhi + padX || y < ylo - padY || y > yhi + padY) { pen = false; continue; }
    d += (pen ? 'L' : 'M') + mapX(x).toFixed(2) + ' ' + mapY(y).toFixed(2);
    pen = true;
  }
  parts.push(`<path class="curve" clip-path="url(#plot)" d="${d}"/>`);
  parts.push('<g>' + ticks.join('') + '</g>');

  if (caption) parts.push(`<text class="cap" x="${(W / 2).toFixed(2)}" y="${(H - 16).toFixed(2)}" text-anchor="middle">${escapeXml(caption)}</text>`);
  parts.push('</svg>');
  return parts.join('\n') + '\n';
}

function escapeXml(s) {
  return String(s).replace(/[<>&"]/g, c => ({ '<': '&lt;', '>': '&gt;', '&': '&amp;', '"': '&quot;' }[c]));
}

// ---------------------------------------------------------------- main

function main() {
  let opts;
  try { opts = parseArgs(process.argv.slice(2)); }
  catch (e) { console.error(e.message + '\n\n' + usage()); process.exit(2); }
  if (opts.help) { console.log(usage()); return; }
  if (!opts.expr && !opts.xExpr) { console.error(usage()); process.exit(2); }
  if (!fs.existsSync(opts.exe)) {
    console.error('engine not found: ' + opts.exe + '\nbuild it first, or pass --exe PATH');
    process.exit(2);
  }

  const parametric = !!opts.xExpr;
  const vname = opts.varname || (parametric ? 't' : 'x');
  const exprs = parametric ? [opts.xExpr, opts.yExpr] : [opts.expr];

  const pts = samplePoints(opts, vname, exprs);
  const xy = toXY(opts, pts, parametric);

  const good = xy.filter(Boolean).length;
  const bad = xy.length - good;

  const label = parametric
    ? '(' + opts.xExpr + ', ' + opts.yExpr + ')'
    : opts.expr;
  const svg = buildSvg(opts, xy, parametric,
    opts.title || (parametric
      ? label + '   [' + vname + ' \u2208 (' + opts.min + ', ' + opts.max + ')]'
      : 'y = ' + label + '   [' + vname + ' \u2208 (' + opts.min + ', ' + opts.max + ')]'));

  fs.writeFileSync(opts.out, svg, 'utf8');

  console.log(`wrote ${opts.out}`);
  console.log(`  samples ${xy.length}  (drawn ${good}, skipped ${bad})`);
  console.log(`  ${vname} in [${opts.min}, ${opts.max}]`);
  if (good === 0) console.error('warning: no finite samples -- check the expression');
}

main();
