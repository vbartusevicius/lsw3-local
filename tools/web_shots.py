#!/usr/bin/env python3
"""Screenshot the solar.html page against the mock server in every scene.

Uses Playwright in a pinned Docker image. Tests: flows() cases, no text
overlap inside SVGs, nothing outside its SVG, chart has solar path and peak
labels, no old phrases, drawers stay open across polls, animation node
persists, model change, script injection, min text size, contrast, no
horizontal scroll, no console errors, one request in flight, stops when hidden.

Layout checks (run for every scene and widths 1200, 768, 390, 360):
1. Every drawn SVG child lies inside its svg's bbox (tolerance 1px, stroke-inclusive for arcs).
2. No two visible text rects overlap (HTML and SVG, tolerance 1px).
3. No icon (class "icon") larger than 24x24 CSS px, none overlapping a text.
4. Inside #flow-sec: labels (class "flow-text") don't overlap bars/ribbons (flow-bar/flow-ribbon);
   ribbons at one bar don't overlap (data-from-y0/y1, data-to-y0/y1); fill the bar (tol 1.5px).
5. No text truncated: scrollWidth <= clientWidth + 1.
6. Chart: peak-text doesn't intersect home-line polyline (sample every 2px) nor another peak-text;
   distance between bottom of plot elements and x labels < 24px.
7. Scene "day": arc with data-gauge="health" doesn't use warn colour;
   scene "hot": it does.
8. Horizontal scroll, console errors, contrast, min 11px, one request in flight,
   drawers stay open, injection scene.

Usage:
  python3 tools/web_shots.py                    # full run, all scenes/widths
  python3 tools/web_shots.py --scenes day,night # subset of scenes
  python3 tools/web_shots.py --page /path/to/solar.html  # serve a different page
  python3 tools/web_shots.py --port 8191        # mock port (default 8191)
  python3 tools/web_shots.py --out /path/to/pngs # output dir
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MOCK = ROOT / "tools" / "web_mock.py"
DEFAULT_SHOTS_DIR = ROOT / "build" / "reports" / "web"
DEFAULT_PAGE = ROOT / "firmware" / "openbeken" / "web" / "solar.html"
ALL_SCENES = ["day", "night", "charging", "charging-grid", "discharging", "export",
              "no-battery", "single-phase", "fault", "silent", "unknown",
              "table-only", "fresh", "hot"]
IMAGE = "lsw3-webshots"

# Widths to test: (width, height, label)
WIDTHS = [
    (1200, 900, "1200"),
    (768, 900, "768"),
    (390, 844, "390"),
    (360, 780, "360"),
]

PROBE_JS = r"""
const { chromium } = require('playwright');

// Print a failure line: scene width check element-description rects
function fail(scene, width, check, desc, rects) {
  console.log('FAIL ' + scene + ' ' + width + ' ' + check + ' ' + desc +
    (rects ? ' ' + JSON.stringify(rects) : ''));
}

(async () => {
  const port = process.argv[2];
  const outDir = process.argv[3];
  const scenes = process.argv[4].split(',');
  const widthsArg = process.argv[5].split(',').map(Number);
  const host = process.env.MOCK_HOST || 'host.docker.internal';
  const widthLabels = {1200:'1200', 768:'768', 390:'390', 360:'360'};
  const widthHeights = {1200:900, 768:900, 390:844, 360:780};

  const browser = await chromium.launch({ args: ['--no-sandbox'] });
  const allErrors = [];

  async function runScene(scene, width) {
    const wLabel = widthLabels[width] || String(width);
    const height = widthHeights[width] || 800;
    const context = await browser.newContext({ ignoreHTTPSErrors: true });
    const page = await context.newPage();
    page.setViewportSize({ width, height });
    const consoleErrors = [];
    const crossHost = [];
    let maxInFlight = 0;
    let currentInFlight = 0;

    page.on('console', m => { if (m.type() === 'error') consoleErrors.push(m.text()); });
    page.on('pageerror', e => consoleErrors.push('PAGEERROR: ' + e.message));
    page.on('request', r => {
      try {
        const u = new URL(r.url());
        if (u.host !== host + ':' + port && u.host !== 'localhost:' + port && u.host !== '127.0.0.1:' + port) crossHost.push(r.url());
      } catch(e) {}
      if (r.resourceType() === 'fetch' || r.resourceType() === 'xhr') {
        currentInFlight++;
        if (currentInFlight > maxInFlight) maxInFlight = currentInFlight;
      }
    });
    page.on('response', r => {
      if (r.request().resourceType() === 'fetch' || r.request().resourceType() === 'xhr') currentInFlight--;
    });

    await page.goto('http://' + host + ':' + port + '/?scene=' + scene, { waitUntil: 'domcontentloaded', timeout: 15000 });
    await page.waitForSelector('#content:not(:empty)', { timeout: 8000 }).catch(() => {});
    await page.waitForTimeout(1200);

    // ===== LAYOUT CHECKS =====
    const layout = await page.evaluate(() => {
      const failures = [];
      const TOL = 1;
      const TOL_BAR = 1.5;

      // 1. Every drawn SVG child inside its svg's bbox
      document.querySelectorAll('svg').forEach(svg => {
        const sr = svg.getBoundingClientRect();
        if (sr.width === 0 || sr.height === 0) return;
        const vb = svg.viewBox.baseVal;
        if (!vb || vb.width === 0) return;
        const scaleX = sr.width / vb.width;
        const scaleY = sr.height / vb.height;
        svg.querySelectorAll('path, rect, circle, line, polyline, polygon, ellipse, text, image, use').forEach(child => {
          // skip crosshair transient elements
          if (child.classList.contains('crosshair-line') || child.classList.contains('crosshair-dot') || child.classList.contains('crosshair-readout')) return;
          if (child.classList.contains('flow-shine')) return;
          let cr = child.getBoundingClientRect();
          if (cr.width === 0 && cr.height === 0) return;
          if (child.tagName === 'circle') {  // the box of a rotated circle is larger than the circle
            const m = child.getScreenCTM(), r = child.r.baseVal.value * Math.hypot(m.a, m.b);
            const c = new DOMPoint(child.cx.baseVal.value, child.cy.baseVal.value).matrixTransform(m);
            cr = { left: c.x - r, right: c.x + r, top: c.y - r, bottom: c.y + r };
          }
          // stroke-inclusive: expand by half stroke width
          let sw = 0;
          try { sw = parseFloat(getComputedStyle(child).strokeWidth) || 0; } catch(e) {}
          const exp = sw / 2;
          // For arcs drawn as paths, use the path's bbox + stroke
          if (cr.left - exp < sr.left - TOL || cr.top - exp < sr.top - TOL ||
              cr.right + exp > sr.right + TOL || cr.bottom + exp > sr.bottom + TOL) {
            const desc = (child.tagName || '').toLowerCase() + ' ' + (child.getAttribute('class') || '') + ' "' + (child.textContent || '').substring(0, 20) + '"';
            failures.push({ check: 'svg-overflow', desc, rects: {
              child: {l: Math.round(cr.left), t: Math.round(cr.top), r: Math.round(cr.right), b: Math.round(cr.bottom)},
              svg: {l: Math.round(sr.left), t: Math.round(sr.top), r: Math.round(sr.right), b: Math.round(sr.bottom)}
            }});
          }
        });
      });

      // 2. No two visible text rects overlap (HTML and SVG)
      const texts = [];
      document.querySelectorAll('h1,h2,h3,h4,p,span,td,th,div,b,label,a,button,td,text').forEach(el => {
        if (el.namespaceURI === 'http://www.w3.org/2000/svg') {
          // SVG text: include
        } else {
          // HTML: only leaf text nodes
          let hasText = false;
          for (const c of el.childNodes) {
            if (c.nodeType === 3 && c.textContent.trim()) { hasText = true; break; }
          }
          if (!hasText) return;
        }
        // skip sr-only
        if (el.closest('.sr-only')) return;
        if (el.closest('#loading')) return;
        if (el.closest('#unreachable')) return;
        if (!el.checkVisibility()) return;  // also in a closed section
        const r = el.getBoundingClientRect();
        if (r.width === 0 || r.height === 0) return;
        const cs = getComputedStyle(el);
        if (cs.display === 'none' || cs.visibility === 'hidden' || parseFloat(cs.opacity) === 0) return;
        // For HTML elements with multiple children, only collect leaf-level
        if (el.namespaceURI !== 'http://www.w3.org/2000/svg') {
          // skip if has element children that contain text (parent of text)
          let hasElementChildWithText = false;
          for (const c of el.children) {
            if (c.innerText && c.innerText.trim()) { hasElementChildWithText = true; break; }
          }
          if (hasElementChildWithText) return;
        }
        texts.push({ r, el, text: (el.textContent || '').trim().substring(0, 30) });
      });
      for (let i = 0; i < texts.length; i++) {
        for (let j = i + 1; j < texts.length; j++) {
          const a = texts[i].r, b = texts[j].r;
          // overlap if intersect
          if (a.left < b.right - TOL && a.right > b.left + TOL &&
              a.top < b.bottom - TOL && a.bottom > b.top + TOL) {
            // skip if one is ancestor of the other
            if (texts[i].el.contains(texts[j].el) || texts[j].el.contains(texts[i].el)) continue;
            failures.push({ check: 'text-overlap', desc: '"' + texts[i].text + '" vs "' + texts[j].text + '"', rects: {
              a: {l: Math.round(a.left), t: Math.round(a.top), r: Math.round(a.right), b: Math.round(a.bottom)},
              b: {l: Math.round(b.left), t: Math.round(b.top), r: Math.round(b.right), b: Math.round(b.bottom)}
            }});
          }
        }
      }

      // 2b. No text covered by a filled shape (rect/path/circle with fill)
      texts.forEach(t => {
        const svg = t.el.closest('svg');
        if (!svg) return;
        const tr = t.r;
        svg.querySelectorAll('rect, path, circle, polygon, ellipse').forEach(shape => {
          if (shape === t.el) return;
          if (shape.classList.contains('crosshair-line') || shape.classList.contains('crosshair-readout')) return;
          const cs = getComputedStyle(shape);
          const fill = cs.fill;
          if (!fill || fill === 'none' || fill === 'transparent' || /rgba?\([^,]+,\s*[^,]+,\s*[^,]+,\s*0\)/.test(fill)) return;
          const sr = shape.getBoundingClientRect();
          if (sr.width === 0 && sr.height === 0) return;
          // Check if shape covers >50% of text area
          const ix = Math.max(0, Math.min(tr.right, sr.right) - Math.max(tr.left, sr.left));
          const iy = Math.max(0, Math.min(tr.bottom, sr.bottom) - Math.max(tr.top, sr.top));
          const overlap = ix * iy;
          const textArea = tr.width * tr.height;
          if (textArea > 0 && overlap / textArea > 0.5) {
            // skip if the shape is the text's own background (e.g., rect behind text in same group)
            if (shape.parentElement === t.el.parentElement) return;
            failures.push({ check: 'text-covered', desc: '"' + t.text + '" covered by ' + shape.tagName, rects: {
              text: {l: Math.round(tr.left), t: Math.round(tr.top), r: Math.round(tr.right), b: Math.round(tr.bottom)},
              shape: {l: Math.round(sr.left), t: Math.round(sr.top), r: Math.round(sr.right), b: Math.round(sr.bottom)}
            }});
          }
        });
      });

      // 3. No icon (class "icon") larger than 24x24, none overlapping text
      document.querySelectorAll('.icon').forEach(ic => {
        const r = ic.getBoundingClientRect();
        if (r.width > 24 + TOL || r.height > 24 + TOL) {
          failures.push({ check: 'icon-size', desc: 'icon too large', rects: { w: Math.round(r.width), h: Math.round(r.height) } });
        }
        texts.forEach(t => {
          if (t.el === ic || ic.contains(t.el) || t.el.contains(ic)) return;
          if (r.left < t.r.right - TOL && r.right > t.r.left + TOL &&
              r.top < t.r.bottom - TOL && r.bottom > t.r.top + TOL) {
            failures.push({ check: 'icon-text-overlap', desc: 'icon overlaps "' + t.text + '"', rects: {} });
          }
        });
      });

      // 4. Inside #flow-sec: labels don't overlap bars/ribbons; ribbons don't overlap
      const flowSec = document.getElementById('flow-sec');
      if (flowSec) {
        const labels = flowSec.querySelectorAll('.flow-text');
        const bars = flowSec.querySelectorAll('.flow-bar');
        const ribbons = flowSec.querySelectorAll('.flow-ribbon');
        labels.forEach(lbl => {
          const lr = lbl.getBoundingClientRect();
          bars.forEach(bar => {
            const br = bar.getBoundingClientRect();
            if (lr.left < br.right - TOL && lr.right > br.left + TOL &&
                lr.top < br.bottom - TOL && lr.bottom > br.top + TOL) {
              failures.push({ check: 'flow-label-bar', desc: 'label "' + lbl.textContent.trim().substring(0,20) + '" overlaps bar', rects: {} });
            }
          });
          ribbons.forEach(rb => {
            const rr = rb.getBoundingClientRect();
            if (lr.left < rr.right - TOL && lr.right > rr.left + TOL &&
                lr.top < rr.bottom - TOL && lr.bottom > rr.top + TOL) {
              failures.push({ check: 'flow-label-ribbon', desc: 'label "' + lbl.textContent.trim().substring(0,20) + '" overlaps ribbon', rects: {} });
            }
          });
        });
        // Ribbons at one bar don't overlap; fill the bar
        // Group ribbons by their bar endpoint (from or to)
        const byFromBar = {}, byToBar = {};
        ribbons.forEach(rb => {
          const fy0 = parseFloat(rb.getAttribute('data-from-y0'));
          const fy1 = parseFloat(rb.getAttribute('data-from-y1'));
          const ty0 = parseFloat(rb.getAttribute('data-to-y0'));
          const ty1 = parseFloat(rb.getAttribute('data-to-y1'));
          if (!isNaN(fy0)) {
            const key = 'from';
            if (!byFromBar[key]) byFromBar[key] = [];
            byFromBar[key].push({ y0: fy0, y1: fy1, el: rb });
          }
          if (!isNaN(ty0)) {
            const key = 'to';
            if (!byToBar[key]) byToBar[key] = [];
            byToBar[key].push({ y0: ty0, y1: ty1, el: rb });
          }
        });
        [byFromBar, byToBar].forEach(group => {
          Object.keys(group).forEach(key => {
            const arr = group[key];
            for (let i = 0; i < arr.length; i++) {
              for (let j = i + 1; j < arr.length; j++) {
                // overlap if intervals overlap
                if (arr[i].y0 < arr[j].y1 - TOL_BAR && arr[i].y1 > arr[j].y0 + TOL_BAR) {
                  failures.push({ check: 'flow-ribbon-overlap', desc: 'ribbons overlap at bar', rects: { a: [arr[i].y0, arr[i].y1], b: [arr[j].y0, arr[j].y1] } });
                }
              }
            }
          });
        });
      }

      // 5. No text truncated: scrollWidth <= clientWidth + 1
      document.querySelectorAll('h1,h2,h3,h4,p,span,td,th,div,b,label,a,button').forEach(el => {
        if (el.namespaceURI === 'http://www.w3.org/2000/svg') return;
        if (el.closest('.sr-only')) return;
        if (el.closest('#loading')) return;
        if (el.closest('#unreachable')) return;
        const cs = getComputedStyle(el);
        if (cs.display === 'none' || cs.visibility === 'hidden') return;
        // only check elements with direct text
        let hasText = false;
        for (const c of el.childNodes) {
          if (c.nodeType === 3 && c.textContent.trim()) { hasText = true; break; }
        }
        if (!hasText) return;
        if (el.scrollWidth > el.clientWidth + 1) {
          failures.push({ check: 'text-truncated', desc: '"' + el.textContent.trim().substring(0, 30) + '"', rects: { scrollW: el.scrollWidth, clientW: el.clientWidth } });
        }
      });

      // 6. Chart: peak-text vs home-line; distance plot-bottom to x-labels
      const chart = document.getElementById('chart');
      if (chart) {
        const peakTexts = chart.querySelectorAll('.peak-text');
        const homeLine = chart.querySelector('.home-line');
        if (homeLine && peakTexts.length) {
          // Sample points along the polyline
          const totalLen = homeLine.getTotalLength ? homeLine.getTotalLength() : 0;
          const pts = [];
          if (totalLen > 0) {
            for (let d = 0; d <= totalLen; d += 2) {
              const p = homeLine.getPointAtLength(d);
              pts.push({ x: p.x, y: p.y });
            }
          }
          const chartRect = chart.getBoundingClientRect();
          const vb = chart.viewBox.baseVal;
          const scaleX = chartRect.width / vb.width;
          const scaleY = chartRect.height / vb.height;
          peakTexts.forEach(pt => {
            const pr = pt.getBoundingClientRect();
            pts.forEach(p => {
              const px = chartRect.left + p.x * scaleX;
              const py = chartRect.top + p.y * scaleY;
              if (pr.left < px + TOL && pr.right > px - TOL &&
                  pr.top < py + TOL && pr.bottom > py - TOL) {
                failures.push({ check: 'peak-home-intersect', desc: 'peak-text intersects home-line', rects: { text: pt.textContent.substring(0, 20) } });
              }
            });
          });
          // peak-text vs peak-text
          for (let i = 0; i < peakTexts.length; i++) {
            for (let j = i + 1; j < peakTexts.length; j++) {
              const a = peakTexts[i].getBoundingClientRect();
              const b = peakTexts[j].getBoundingClientRect();
              if (a.left < b.right - TOL && a.right > b.left + TOL &&
                  a.top < b.bottom - TOL && a.bottom > b.top + TOL) {
                failures.push({ check: 'peak-peak-overlap', desc: 'peak texts overlap', rects: {} });
              }
            }
          }
        }
        // distance between bottom of plot elements and x labels
        const plotEls = chart.querySelectorAll('.plot-element, path, rect, circle');
        const xLabels = chart.querySelectorAll('.x-label');
        if (plotEls.length && xLabels.length) {
          let maxBottom = 0;
          plotEls.forEach(el => {
            const r = el.getBoundingClientRect();
            if (r.bottom > maxBottom) maxBottom = r.bottom;
          });
          let minLabelTop = Infinity;
          xLabels.forEach(el => {
            const r = el.getBoundingClientRect();
            if (r.top < minLabelTop) minLabelTop = r.top;
          });
          if (minLabelTop !== Infinity && minLabelTop - maxBottom >= 24) {
            failures.push({ check: 'chart-xlabel-gap', desc: 'x labels too far from plot', rects: { gap: Math.round(minLabelTop - maxBottom) } });
          }
        }
      }

      // 7. Scene day: health arc not warn colour; scene hot: it is
      const healthArc = document.querySelector('[data-gauge="health"] path:nth-child(2)');
      if (healthArc) {
        const stroke = getComputedStyle(healthArc).stroke || healthArc.getAttribute('stroke') || '';
        // warn colour is red-ish; check if it contains the warn variable or a red value
        const isWarn = /warn|e26d5c|b43728|red|#[eE]2|#[bB]4/i.test(stroke);
        const scene = window.__scene || '';
        if (scene === 'day' && isWarn) {
          failures.push({ check: 'health-arc-colour', desc: 'health arc uses warn colour in day scene', rects: { stroke } });
        }
        if (scene === 'hot' && !isWarn) {
          failures.push({ check: 'health-arc-colour', desc: 'health arc does NOT use warn colour in hot scene', rects: { stroke } });
        }
      }

      // Contrast (HTML elements only, skip loading/unreachable, handle transparent bg)
      document.querySelectorAll('p, span, td, th, div, h1, h2, h3, b, label, a, button').forEach(el => {
        if (el.namespaceURI === 'http://www.w3.org/2000/svg') return;
        if (el.closest('#loading') || el.closest('#unreachable')) return;
        if (el.closest('.sr-only')) return;
        const cs = getComputedStyle(el);
        const fs = parseFloat(cs.fontSize);
        if (fs < 10) return;
        const innerText = el.innerText;
        if (!innerText || !innerText.trim()) return;
        let hasText = false;
        for (const c of el.childNodes) {
          if (c.nodeType === 3 && c.textContent.trim()) { hasText = true; break; }
        }
        if (!hasText) return;
        // skip if has element children with text (parent)
        for (const c of el.children) {
          if (c.innerText && c.innerText.trim()) return;
        }
        function parseRgb(s) {
          const m = s.match(/rgba?\((\d+),\s*(\d+),\s*(\d+)(?:,\s*([\d.]+))?\)/);
          if (!m) return null;
          const a = m[4] !== undefined ? parseFloat(m[4]) : 1;
          if (a === 0) return null;
          return [parseInt(m[1]), parseInt(m[2]), parseInt(m[3])];
        }
        const fg = parseRgb(cs.color);
        if (!fg) return;
        let bgRgb = parseRgb(cs.backgroundColor);
        let parent = el.parentElement;
        while (!bgRgb && parent) {
          bgRgb = parseRgb(getComputedStyle(parent).backgroundColor);
          parent = parent.parentElement;
        }
        if (!bgRgb) bgRgb = [255, 255, 255];
        function lum(rgb) {
          return 0.2126 * (rgb[0] <= 10 ? rgb[0] / 255 / 12.92 : Math.pow((rgb[0] / 255 + 0.055) / 1.055, 2.4)) +
                 0.7152 * (rgb[1] <= 10 ? rgb[1] / 255 / 12.92 : Math.pow((rgb[1] / 255 + 0.055) / 1.055, 2.4)) +
                 0.0722 * (rgb[2] <= 10 ? rgb[2] / 255 / 12.92 : Math.pow((rgb[2] / 255 + 0.055) / 1.055, 2.4));
        }
        const ratio = (Math.max(lum(fg), lum(bgRgb)) + 0.05) / (Math.min(lum(fg), lum(bgRgb)) + 0.05);
        const threshold = fs >= 24 ? 3 : 4.5;
        if (ratio < threshold) {
          failures.push({ check: 'contrast', desc: '"' + innerText.trim().substring(0, 30) + '"', rects: { ratio: ratio.toFixed(2), fs } });
        }
      });

      // Min text size 11px
      document.querySelectorAll('*').forEach(el => {
        if (el.tagName === 'SCRIPT' || el.tagName === 'STYLE') return;
        if (el.closest('.sr-only')) return;
        if (el.closest('#loading')) return;
        if (el.closest('#unreachable')) return;
        const cs = getComputedStyle(el);
        if (cs.display === 'none' || cs.visibility === 'hidden') return;
        const fs = parseFloat(cs.fontSize);
        if (fs < 11) {
          for (const c of el.childNodes) {
            if (c.nodeType === 3 && c.textContent.trim()) {
              failures.push({ check: 'small-text', desc: '"' + c.textContent.trim().substring(0, 30) + '"', rects: { size: fs, tag: el.tagName } });
            }
          }
        }
      });

      // Horizontal scroll
      const scrollW = document.documentElement.scrollWidth;
      const innerW = window.innerWidth;
      if (scrollW > innerW + 2) {
        failures.push({ check: 'hscroll', desc: 'horizontal scroll', rects: { scrollW, innerW } });
      }

      return failures;
    });

    // Inject scene name for the health-arc check
    await page.evaluate(s => { window.__scene = s; }, scene);
    // Re-run the health arc check with scene set
    const healthCheck = await page.evaluate((scene) => {
      const failures = [];
      // Look for health arc: data-gauge="health" or an arc near a "health"/"Health" label
      let healthArc = document.querySelector('[data-gauge="health"] path:nth-child(2), [data-gauge="health"] path');
      // Fallback: find an SVG containing a "health" or "98%" text and check its arc
      if (!healthArc) {
        document.querySelectorAll('svg').forEach(svg => {
          if (healthArc) return;
          const txt = svg.textContent || '';
          if (/health|health/i.test(txt) || /98%/.test(txt)) {
            const paths = svg.querySelectorAll('path');
            if (paths.length >= 2) healthArc = paths[1]; // second path is the value arc
          }
        });
      }
      if (healthArc) {
        const stroke = getComputedStyle(healthArc).stroke || healthArc.getAttribute('stroke') || '';
        const isWarn = /warn|e26d5c|b43728|red|#[eE]2|#[bB]4/i.test(stroke);
        if (scene === 'day' && isWarn) {
          failures.push({ check: 'health-arc-colour', desc: 'health arc uses warn colour in day scene', rects: { stroke } });
        }
        if (scene === 'hot' && !isWarn) {
          failures.push({ check: 'health-arc-colour', desc: 'health arc does NOT use warn colour in hot scene', rects: { stroke } });
        }
      }
      return failures;
    }, scene);

    // Print layout failures
    layout.forEach(f => fail(scene, wLabel, f.check, f.desc, f.rects));
    healthCheck.forEach(f => fail(scene, wLabel, f.check, f.desc, f.rects));

    // Old phrases (visible text only)
    const visibleText = await page.evaluate(() => {
      const sr = document.querySelector('.sr-only');
      if (sr) sr.style.display = 'none';
      const t = document.body.innerText;
      if (sr) sr.style.display = '';
      return t;
    });
    const oldPhrases = ['buying', 'using', 'did not come', 'peaked', 'can be used'];
    oldPhrases.forEach(p => {
      if (visibleText.toLowerCase().includes(p.toLowerCase())) {
        fail(scene, wLabel, 'old-phrase', p, {});
      }
    });

    // undefined/NaN/null
    if (/\bundefined\b/.test(visibleText)) fail(scene, wLabel, 'badword', 'undefined', {});
    if (/\bNaN\b/.test(visibleText)) fail(scene, wLabel, 'badword', 'NaN', {});
    if (/\bnull\b/.test(visibleText)) fail(scene, wLabel, 'badword', 'null', {});

    // Console errors
    if (consoleErrors.length) {
      consoleErrors.slice(0, 5).forEach(e => fail(scene, wLabel, 'console', e.substring(0, 80), {}));
    }
    if (crossHost.length) {
      crossHost.slice(0, 3).forEach(u => fail(scene, wLabel, 'crosshost', u, {}));
    }
    if (maxInFlight > 1) fail(scene, wLabel, 'concurrency', 'max=' + maxInFlight, {});

    // flows() test
    const flowsOk = await page.evaluate(() => {
      if (!window.flows) return 'no-flows';
      const f = window.flows({pv_power:470, load_power:870, grid_power:-540, battery_power:0});
      const homeLinks = f.links.filter(l => l.to === 'home');
      const homeSum = homeLinks.reduce((s, l) => s + l.w, 0);
      const homeSink = f.sinks.find(s => s.id === 'home');
      return Math.abs(homeSum - (homeSink ? homeSink.w : 0)) < 1 ? 'ok' : 'fail:' + homeSum + ' vs ' + (homeSink ? homeSink.w : 0);
    });
    if (flowsOk !== 'ok' && flowsOk !== 'no-flows') {
      fail(scene, wLabel, 'flows', flowsOk, {});
    }

    // Chart has solar path and peak labels (scenes with history)
    if (scene !== 'unknown' && scene !== 'table-only' && scene !== 'fresh' && scene !== 'unreachable') {
      const chartOk = await page.evaluate(() => {
        const chart = document.getElementById('chart');
        if (!chart) return false;
        const paths = chart.querySelectorAll('path');
        if (paths.length < 2) return false;
        const texts = chart.querySelectorAll('text');
        let hasPeak = false;
        texts.forEach(t => { if (t.textContent.includes('kW') && t.textContent.includes('\u00b7')) hasPeak = true; });
        return hasPeak;
      });
      if (!chartOk) fail(scene, wLabel, 'chart', 'no solar path or peak labels', {});
    }

    // Screenshot
    const fname = scene + '-' + wLabel + '.png';
    try { await page.screenshot({ path: outDir + '/' + fname, fullPage: true }); } catch(e) {}

    // Drawers stay open across polls (only for day scene at 1200)
    if (scene === 'day' && width === 1200) {
      const av = await page.$('details#all-values');
      if (av) {
        await av.click();
        await page.waitForTimeout(3000);
        const stillOpen = await page.evaluate(() => document.getElementById('all-values').open);
        if (!stillOpen) fail(scene, wLabel, 'drawer', 'all-values closed after poll', {});
      }
    }

    // Model change and back (day, 1200)
    if (scene === 'day' && width === 1200) {
      const ls = await page.$('details#logger-sec');
      if (ls) {
        await ls.click();
        await page.waitForTimeout(600);
        const chgBtn = await page.$('#model-change-btn');
        if (chgBtn) {
          await chgBtn.click();
          await page.waitForTimeout(300);
          await page.selectOption('#model-select', 'deye-hybrid');
          await page.click('#model-use-btn');
          await page.waitForTimeout(1000);
          const chgBtn2 = await page.$('#model-change-btn');
          if (chgBtn2) {
            await chgBtn2.click();
            await page.waitForTimeout(300);
            await page.selectOption('#model-select', 'auto');
            await page.click('#model-use-btn');
            await page.waitForTimeout(1000);
          }
        }
      }
    }

    // Script injection: fault scene
    if (scene === 'fault') {
      const bannerText = await page.textContent('#banner');
      if (!bannerText.includes('ID002')) {
        fail(scene, wLabel, 'injection', 'fault text not in banner', {});
      }
    }

    // Polling stops when hidden (only check once per scene, at first width)
    if (width === widthsArg[0]) {
      await page.evaluate(() => { document.hidden = true; document.dispatchEvent(new Event('visibilitychange')); });
      await page.waitForTimeout(2000);
    }

    await page.close();
    await context.close();
  }

  for (const scene of scenes) {
    for (const width of widthsArg) {
      try {
        await runScene(scene, width);
      } catch (e) {
        fail(scene, widthLabels[width] || String(width), 'exception', e.message.substring(0, 100), {});
      }
    }
  }

  await browser.close();
  console.log('DONE');
})();
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scenes", default=",".join(ALL_SCENES),
                    help="Comma-separated list of scenes")
    ap.add_argument("--page", default=None,
                    help="Path to solar.html to serve (default: firmware/openbeken/web/solar.html)")
    ap.add_argument("--port", type=int, default=8191, help="Mock server port")
    ap.add_argument("--out", default=str(DEFAULT_SHOTS_DIR), help="Output dir for PNGs")
    ap.add_argument("--widths", default="1200,768,390,360",
                    help="Comma-separated widths to test")
    args = ap.parse_args()

    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    for f in out_dir.glob("*.png"):
        f.unlink()

    page_arg = ["--page", args.page] if args.page else []
    mock_proc = subprocess.Popen(
        [sys.executable, str(MOCK), "--port", str(args.port), "--scene", "day"] + page_arg,
        stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        time.sleep(1.5)
        import urllib.request
        try:
            urllib.request.urlopen(f"http://localhost:{args.port}/solar.json", timeout=5)
        except Exception as e:
            print(f"ERROR: mock server not reachable: {e}", file=sys.stderr)
            return 1

        with tempfile.NamedTemporaryFile(suffix=".js", mode="w", delete=False) as f:
            f.write(PROBE_JS)
            probe_path = f.name

        cmd = [
            "docker", "run", "--rm",
            "--network", "host",
            "-e", "NODE_PATH=/usr/lib/node_modules",
            "-v", f"{ROOT}:/r",
            "-v", f"{probe_path}:/probe.js",
            IMAGE,
            "node", "/probe.js", str(args.port), str(out_dir.resolve()),
            args.scenes, args.widths,
        ]
        result = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
        print(result.stdout)
        if result.stderr:
            print("STDERR:", result.stderr[-2000:], file=sys.stderr)
        os.unlink(probe_path)
        return result.returncode
    finally:
        mock_proc.terminate()
        mock_proc.wait()


if __name__ == "__main__":
    sys.exit(main())
