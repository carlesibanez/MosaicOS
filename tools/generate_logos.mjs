import fs from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const REPO_ROOT = path.resolve(__dirname, '..');
const LOGOS_BIN_DIR = path.join(REPO_ROOT, 'data', 'logos');
const SIM_LOGOS_JS = path.join(REPO_ROOT, 'tools', 'simulator', 'preview', 'airline_logos.js');

const W = 32;
const H = 32;

function createGrid(bg = null) {
  return Array.from({ length: H }, () => new Array(W).fill(bg));
}

function setPx(g, x, y, color) {
  const ix = Math.round(x);
  const iy = Math.round(y);
  if (ix >= 0 && ix < W && iy >= 0 && iy < H) {
    g[iy][ix] = color;
  }
}

function fillRect(g, x, y, w, h, color) {
  for (let yy = y; yy < y + h; yy++) {
    for (let xx = x; xx < x + w; xx++) setPx(g, xx, yy, color);
  }
}

function fillCircle(g, cx, cy, r, color) {
  for (let y = 0; y < H; y++) {
    for (let x = 0; x < W; x++) {
      if ((x - cx) ** 2 + (y - cy) ** 2 <= r * r) setPx(g, x, y, color);
    }
  }
}

function drawRing(g, cx, cy, rOuter, rInner, color) {
  for (let y = 0; y < H; y++) {
    for (let x = 0; x < W; x++) {
      const d2 = (x - cx) ** 2 + (y - cy) ** 2;
      if (d2 <= rOuter * rOuter && d2 >= rInner * rInner) setPx(g, x, y, color);
    }
  }
}

function drawThickLine(g, x0, y0, x1, y1, thickness, color) {
  const steps = Math.max(Math.abs(x1 - x0), Math.abs(y1 - y0)) * 2 + 1;
  const r = Math.floor(thickness / 2);
  for (let i = 0; i <= steps; i++) {
    const t = i / steps;
    const x = Math.round(x0 + (x1 - x0) * t);
    const y = Math.round(y0 + (y1 - y0) * t);
    fillRect(g, x - r, y - r, thickness, thickness, color);
  }
}

function buildCustomLogos() {
  const logos = {};

  // GENERIC: Crisp sky-blue airplane icon on dark slate badge
  {
    const g = createGrid('#0f172a');
    fillRect(g, 15, 4, 2, 23, '#38bdf8');
    drawThickLine(g, 15, 11, 4, 19, 2, '#38bdf8');
    drawThickLine(g, 16, 11, 27, 19, 2, '#38bdf8');
    drawThickLine(g, 15, 22, 10, 26, 2, '#e2e8f0');
    drawThickLine(g, 16, 22, 21, 26, 2, '#e2e8f0');
    logos.GENERIC = g;
  }

  // UAL (United): Iconic blue globe grid (matching FlightWall aesthetic)
  {
    const g = createGrid('#0a2463');
    drawRing(g, 15.5, 15.5, 14, 12.2, '#3b82f6');
    for (let i = 0; i < W; i++) {
      // Latitude & longitude lines clipped to globe
      for (let y = 0; y < H; y++) {
        const d2 = (i - 15.5) ** 2 + (y - 15.5) ** 2;
        if (d2 > 13.5 * 13.5) continue;
        if (Math.abs(y - 15.5) < 0.8 || Math.abs(i - 15.5) < 0.8) setPx(g, i, y, '#60a5fa');
        if (Math.abs((i - 6) * 0.85 - (y - 15)) < 1.0 || Math.abs((i - 25) * 0.85 + (y - 15)) < 1.0) {
          setPx(g, i, y, '#93c5fd');
        }
        if (Math.abs(y - 8.5) < 0.7 || Math.abs(y - 22.5) < 0.7) setPx(g, i, y, '#60a5fa');
      }
    }
    logos.UAL = g;
  }

  // VLG (Vueling): Bright yellow dots & bold grey/white V emblem
  {
    const g = createGrid('#1e293b');
    fillCircle(g, 23, 8, 2.2, '#fbbf24');
    fillCircle(g, 25, 14, 1.8, '#fbbf24');
    fillCircle(g, 18, 6, 1.6, '#fde047');
    drawThickLine(g, 5, 8, 14, 24, 3, '#fbbf24');
    drawThickLine(g, 14, 24, 22, 10, 3, '#f8fafc');
    logos.VLG = g;
  }

  // IBE (Iberia): Rich red with sweeping gold & white wing
  {
    const g = createGrid('#b91c1c');
    drawThickLine(g, 3, 27, 28, 4, 4, '#fbbf24');
    drawThickLine(g, 7, 29, 30, 8, 3, '#ffffff');
    fillRect(g, 0, 26, 32, 6, '#991b1b');
    logos.IBE = g;
  }

  // IBS (Iberia Express)
  {
    const g = createGrid('#dc2626');
    drawThickLine(g, 2, 26, 28, 5, 4, '#fbbf24');
    drawThickLine(g, 14, 27, 29, 14, 3, '#ffffff');
    logos.IBS = g;
  }

  // RYR (Ryanair): Deep navy + gold harp motif
  {
    const g = createGrid('#0f2a6b');
    fillRect(g, 2, 27, 28, 3, '#facc15');
    drawThickLine(g, 9, 6, 9, 25, 2, '#facc15');
    drawThickLine(g, 9, 6, 24, 11, 2, '#facc15');
    drawThickLine(g, 24, 11, 13, 25, 2, '#facc15');
    drawThickLine(g, 13, 8, 13, 24, 1, '#fde047');
    drawThickLine(g, 17, 9, 17, 21, 1, '#fde047');
    logos.RYR = g;
  }

  // EZY (easyJet): Vibrant orange + white diagonal flare
  {
    const g = createGrid('#ea580c');
    drawThickLine(g, 4, 24, 27, 6, 4, '#ffffff');
    fillRect(g, 4, 26, 24, 3, '#fb923c');
    logos.EZY = g;
  }

  // DLH (Lufthansa): Navy badge + yellow ring + crisp crane wings
  {
    const g = createGrid('#0a1d4e');
    drawRing(g, 15.5, 15.5, 13, 10.5, '#facc15');
    drawThickLine(g, 7, 17, 24, 11, 2, '#facc15');
    drawThickLine(g, 13, 15, 21, 22, 2, '#facc15');
    logos.DLH = g;
  }

  // SWR (SWISS): Bold white cross on vibrant red
  {
    const g = createGrid('#dc2626');
    fillRect(g, 13, 6, 6, 20, '#ffffff');
    fillRect(g, 6, 13, 20, 6, '#ffffff');
    logos.SWR = g;
  }

  // FIN (Finnair): Nordic blue cross on white
  {
    const g = createGrid('#f8fafc');
    fillRect(g, 9, 0, 5, 32, '#1d4ed8');
    fillRect(g, 0, 13, 32, 5, '#1d4ed8');
    logos.FIN = g;
  }

  // KLM: Sky cyan + crisp white crown
  {
    const g = createGrid('#0284c7');
    fillRect(g, 6, 20, 20, 3, '#ffffff');
    drawThickLine(g, 6, 20, 8, 11, 2, '#ffffff');
    drawThickLine(g, 16, 20, 16, 8, 2, '#ffffff');
    drawThickLine(g, 25, 20, 23, 11, 2, '#ffffff');
    fillCircle(g, 8, 10, 1.3, '#f8fafc');
    fillCircle(g, 16, 7, 1.3, '#f8fafc');
    fillCircle(g, 23, 10, 1.3, '#f8fafc');
    logos.KLM = g;
  }

  // AFR (Air France): White badge with navy & red diagonal tail ribbons
  {
    const g = createGrid('#f8fafc');
    drawThickLine(g, 4, 28, 20, 4, 5, '#1e3a8a');
    drawThickLine(g, 16, 28, 28, 6, 4, '#ef4444');
    logos.AFR = g;
  }

  // BAW (British Airways): Navy background + red/white Speedmarque ribbon
  {
    const g = createGrid('#1e3a8a');
    drawThickLine(g, 3, 19, 17, 11, 3, '#ef4444');
    drawThickLine(g, 17, 11, 29, 13, 2, '#ef4444');
    drawThickLine(g, 5, 23, 27, 17, 2, '#ffffff');
    logos.BAW = g;
  }

  // THY (Turkish Airlines): Red background + white crescent & star
  {
    const g = createGrid('#dc2626');
    fillCircle(g, 14, 16, 10, '#ffffff');
    fillCircle(g, 17, 16, 8, '#dc2626');
    fillCircle(g, 23, 16, 2.2, '#ffffff');
    logos.THY = g;
  }

  // DAL (Delta): Dark navy + red triangle widget
  {
    const g = createGrid('#0f172a');
    for (let row = 0; row < 20; row++) {
      const half = Math.round((row / 19) * 10);
      const y = 6 + row;
      fillRect(g, 16 - half, y, half * 2 + 1, 1, row > 12 ? '#b91c1c' : '#ef4444');
    }
    logos.DAL = g;
  }

  return logos;
}

const BAND_SPECS = {
  AEA: { tpl: 'DIAG',    bg: '#0284c7', c1: '#ffffff', c2: '#38bdf8' },
  VOE: { tpl: 'CHECKER', bg: '#dc2626', c1: '#ffffff', c2: '#0f172a' },
  LVL: { tpl: 'BAND',    bg: '#0284c7', c1: '#34d399', c2: '#ffffff' },
  TAP: { tpl: 'SPLIT',   bg: '#16a34a', c1: '#dc2626', c2: '#ffffff' },
  EWG: { tpl: 'DIAG',    bg: '#6b21a8', c1: '#ef4444', c2: '#ffffff' },
  WZZ: { tpl: 'BAND',    bg: '#db2777', c1: '#2563eb', c2: '#ffffff' },
  ITY: { tpl: 'BAND',    bg: '#0284c7', c1: '#16a34a', c2: '#dc2626' },
  SAS: { tpl: 'DIAG',    bg: '#1e3a8a', c1: '#38bdf8', c2: '#ffffff' },
  EIN: { tpl: 'SHAMROCK',bg: '#047857', c1: '#34d399', c2: '#ffffff' },
  UAE: { tpl: 'BAND',    bg: '#dc2626', c1: '#ffffff', c2: '#16a34a' },
  QTR: { tpl: 'DIAG',    bg: '#7f1d1d', c1: '#ffffff', c2: '#fda4af' },
  AAL: { tpl: 'DIAG',    bg: '#334155', c1: '#ef4444', c2: '#3b82f6' },
  NAX: { tpl: 'BAND',    bg: '#dc2626', c1: '#ffffff', c2: '#1e3a8a' },
  TRA: { tpl: 'RING',    bg: '#16a34a', c1: '#ffffff', c2: '#0f172a' },
  BEL: { tpl: 'DOTS',    bg: '#1e3a8a', c1: '#ef4444', c2: '#ffffff' },
  AUA: { tpl: 'CHEVRON', bg: '#dc2626', c1: '#ffffff', c2: '#dc2626' },
  LOT: { tpl: 'DIAG',    bg: '#1e3a8a', c1: '#ffffff', c2: '#ef4444' },
  ACA: { tpl: 'RING',    bg: '#0f172a', c1: '#ef4444', c2: '#ffffff' },
  AMX: { tpl: 'BAND',    bg: '#1e3a8a', c1: '#16a34a', c2: '#dc2626' },
  AVA: { tpl: 'DIAG',    bg: '#dc2626', c1: '#fbbf24', c2: '#ffffff' },
  LAN: { tpl: 'DIAG',    bg: '#1e1b4b', c1: '#ef4444', c2: '#ffffff' },
  SIA: { tpl: 'DIAG',    bg: '#1e3a8a', c1: '#fbbf24', c2: '#ffffff' },
  ETD: { tpl: 'DIAG',    bg: '#78350f', c1: '#fbbf24', c2: '#ffffff' },
  SVA: { tpl: 'BAND',    bg: '#065f46', c1: '#fbbf24', c2: '#ffffff' },
  KAC: { tpl: 'BAND',    bg: '#0284c7', c1: '#ffffff', c2: '#16a34a' }
};

function renderBandSpec(spec) {
  const g = createGrid(spec.bg);
  if (spec.tpl === 'DIAG') {
    drawThickLine(g, 2, 29, 29, 2, 5, spec.c1);
    drawThickLine(g, 9, 30, 30, 9, 3, spec.c2);
  } else if (spec.tpl === 'BAND') {
    fillRect(g, 0, 8, 32, 6, spec.c1);
    fillRect(g, 0, 17, 32, 6, spec.c2);
  } else if (spec.tpl === 'SPLIT') {
    fillRect(g, 0, 16, 32, 16, spec.c1);
    drawThickLine(g, 3, 26, 28, 5, 3, spec.c2);
  } else if (spec.tpl === 'CHECKER') {
    for (let y = 0; y < 32; y += 8) {
      for (let x = 0; x < 32; x += 8) {
        if (((x + y) / 8) % 2 === 0) fillRect(g, x, y, 8, 8, spec.c1);
      }
    }
    drawThickLine(g, 4, 24, 27, 7, 3, spec.c2);
  } else if (spec.tpl === 'SHAMROCK') {
    fillCircle(g, 16, 10, 5, spec.c1);
    fillCircle(g, 10, 17, 5, spec.c1);
    fillCircle(g, 22, 17, 5, spec.c1);
    fillRect(g, 15, 17, 2, 10, spec.c2);
  } else if (spec.tpl === 'RING') {
    drawRing(g, 15.5, 15.5, 12, 8.5, spec.c1);
    fillCircle(g, 15.5, 15.5, 4.5, spec.c2);
  } else if (spec.tpl === 'DOTS') {
    for (let row = 0; row < 3; row++) {
      for (let col = 0; col < 3; col++) {
        fillCircle(g, 7 + col * 9, 7 + row * 9, 2.5, (row + col) % 2 === 0 ? spec.c1 : spec.c2);
      }
    }
  } else if (spec.tpl === 'CHEVRON') {
    drawThickLine(g, 4, 23, 16, 8, 4, spec.c1);
    drawThickLine(g, 16, 8, 27, 23, 4, spec.c1);
  }
  return g;
}

function hexToRgb565(hex) {
  if (!hex) return 0;
  const clean = hex.replace('#', '');
  const r = parseInt(clean.slice(0, 2), 16);
  const g = parseInt(clean.slice(2, 4), 16);
  const b = parseInt(clean.slice(4, 6), 16);
  return ((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3);
}

async function generate() {
  await fs.mkdir(LOGOS_BIN_DIR, { recursive: true });

  const allLogos = buildCustomLogos();
  for (const [icao, spec] of Object.entries(BAND_SPECS)) {
    allLogos[icao] = renderBandSpec(spec);
  }

  let count = 0;
  for (const [icao, grid] of Object.entries(allLogos)) {
    const buf = Buffer.alloc(W * H * 2);
    for (let y = 0; y < H; y++) {
      for (let x = 0; x < W; x++) {
        const rgb565 = hexToRgb565(grid[y][x]);
        buf.writeUInt16LE(rgb565, (y * W + x) * 2);
      }
    }
    await fs.writeFile(path.join(LOGOS_BIN_DIR, `${icao}.bin`), buf);
    count++;
  }

  let wroteSim = false;
  try {
    const st = await fs.stat(path.dirname(SIM_LOGOS_JS));
    if (st.isDirectory()) {
      const jsContent = `// Auto-generated by tools/generate_logos.mjs (32x32) — do not edit manually.\nexport const AIRLINE_LOGOS = ${JSON.stringify(allLogos)};\n`;
      await fs.writeFile(SIM_LOGOS_JS, jsContent, 'utf8');
      wroteSim = true;
    }
  } catch {
    // Simulator directory not present in clean repository clones; skip simulator asset export.
  }

  console.log(`Generated ${count} 32x32 airline logos (${count * W * H * 2} bytes total) in data/logos/${wroteSim ? ' + airline_logos.js' : ''}`);
}

generate().catch((err) => {
  console.error(err);
  process.exit(1);
});
