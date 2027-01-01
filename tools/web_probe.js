// The checks of the logger's web page, run by tools/web_shots.py in Playwright's container:
//   node web_probe.js URL OUT WIDTHS JOB,JOB,...
// A job is a scene of tools/web_mock.py, looked at in every width, or a behaviour from the list below, tried once.
const { chromium } = require('playwright');

const [url, out, widthList, jobs] = process.argv.slice(2);
const widths = widthList.split(',').map(Number);

let where = '';
const fail = (check, what) => console.log(`FAIL ${where} ${check}: ${typeof what === 'string' ? what : JSON.stringify(what)}`);
const expect = (good, check, what = '') => { if (!good) fail(check, what); };

// ---- What has to be true for every scene and width. Runs in the page, returns [check, text] pairs.
function layoutProblems() {
  const bad = [], add = (check, text) => bad.push([check, text]);
  const all = (selector, root = document) => [...root.querySelectorAll(selector)];
  const box = e => e.getBoundingClientRect();
  const overlap = (a, b, by = 1) => a.left < b.right - by && a.right > b.left + by && a.top < b.bottom - by && a.bottom > b.top + by;
  const short = e => '"' + e.textContent.trim().slice(0, 30) + '"';
  const texts = all('body *').filter(e => !e.closest('.sr-only, #loading, #unreachable, script, style') && e.checkVisibility()
    && [...e.childNodes].some(n => n.nodeType === 3 && n.textContent.trim()) && box(e).width);
  const isSvg = e => !!e.closest('svg');

  for (let i = 0; i < texts.length; i++) for (let j = i + 1; j < texts.length; j++) {
    const a = texts[i], b = texts[j];
    if (!a.contains(b) && !b.contains(a) && overlap(box(a), box(b))) add('text-overlap', short(a) + ' and ' + short(b));
  }
  const channel = v => (v /= 255) <= 0.03928 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4;
  const light = c => 0.2126 * channel(c[0]) + 0.7152 * channel(c[1]) + 0.0722 * channel(c[2]);
  const color = s => { const c = (s.match(/[\d.]+/g) || []).map(Number); return c.length < 3 || c[3] === 0 ? null : c; };
  for (const e of texts) {
    const style = getComputedStyle(e), size = parseFloat(style.fontSize);
    if (size < 11) add('small-text', short(e) + ' ' + size);
    if (isSvg(e)) continue;
    if (e.scrollWidth > e.clientWidth + 1 && style.display !== 'inline') add('text-cut', short(e));
    let back = null;
    for (let p = e; p && !back; p = p.parentElement) back = color(getComputedStyle(p).backgroundColor);
    const [x, y] = [light(color(style.color) || [0, 0, 0]), light(back || [255, 255, 255])];
    const ratio = (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05);
    if (ratio < (size >= 24 ? 3 : 4.5)) add('contrast', short(e) + ' ' + ratio.toFixed(2));
  }

  for (const svg of all('svg')) {
    const frame = box(svg);
    if (!frame.width) continue;
    const shapes = all('path, rect, circle, line, polyline, polygon, text', svg)
      .filter(e => !e.matches('.crosshair-line, .crosshair-dot, .crosshair-readout, .flow-shine'));
    for (const e of shapes) {
      let r = box(e);
      if (!r.width && !r.height) continue;
      if (e.tagName === 'circle') {	// the box of a rotated circle is larger than the circle
        const m = e.getScreenCTM(), c = new DOMPoint(e.cx.baseVal.value, e.cy.baseVal.value).matrixTransform(m);
        const radius = e.r.baseVal.value * Math.hypot(m.a, m.b);
        r = { left: c.x - radius, right: c.x + radius, top: c.y - radius, bottom: c.y + radius };
      }
      const edge = (parseFloat(getComputedStyle(e).strokeWidth) || 0) / 2 - 1;
      if (r.left - edge < frame.left || r.top - edge < frame.top || r.right + edge > frame.right || r.bottom + edge > frame.bottom)
        add('outside-svg', e.tagName + ' ' + (e.getAttribute('class') || '') + ' ' + short(e));
    }
    for (const t of texts.filter(t => svg.contains(t))) for (const e of shapes) {
      if (e.tagName === 'text' || e.parentElement === t.parentElement || !color(getComputedStyle(e).fill)) continue;
      const a = box(t), b = box(e);
      const w = Math.min(a.right, b.right) - Math.max(a.left, b.left), h = Math.min(a.bottom, b.bottom) - Math.max(a.top, b.top);
      if (w > 0 && h > 0 && w * h > a.width * a.height / 2) add('text-covered', short(t) + ' by ' + e.tagName);
    }
  }
  for (const icon of all('.icon').filter(e => e.checkVisibility())) {
    if (box(icon).width > 25 || box(icon).height > 25) add('icon-size', '' + box(icon).width);
    for (const t of texts) if (!t.contains(icon) && !icon.contains(t) && overlap(box(icon), box(t))) add('icon-on-text', short(t));
  }
  for (const label of all('#flow-sec .flow-text')) for (const e of all('#flow-sec .flow-bar, #flow-sec .flow-ribbon'))
    if (overlap(box(label), box(e))) add('flow-label', short(label));
  for (const end of ['from', 'to']) {
    const spans = all('#flow-sec .flow-ribbon').map(r => [+r.getAttribute(`data-${end}-y0`), +r.getAttribute(`data-${end}-y1`)]).sort((a, b) => a[0] - b[0]);
    spans.forEach((s, i) => { if (i && s[0] < spans[i - 1][1] - 1.5) add('flow-ribbons', end + ' ' + spans[i - 1] + ' and ' + s); });
  }
  const home = document.querySelector('#chart .home-line');
  if (home) {
    const m = home.getScreenCTM(), peaks = all('#chart .peak-text').map(box);
    for (let d = 0; d < home.getTotalLength(); d += 2) {
      const p = home.getPointAtLength(d).matrixTransform(m);
      if (peaks.some(r => r.left < p.x && r.right > p.x && r.top < p.y && r.bottom > p.y)) { add('peak-on-line', ''); break; }
    }
  }
  if (document.documentElement.scrollWidth > innerWidth + 2) add('scrolls-sideways', '' + document.documentElement.scrollWidth);
  for (const word of ['undefined', 'NaN', 'null']) if (new RegExp('\\b' + word + '\\b').test(document.body.innerText)) add('bad-word', word);
  return bad;
}

// ---- What single scenes have to show. Runs in the page.
const text = selector => { const e = document.querySelector(selector); return e ? e.textContent : ''; };
const topUp = () => { const e = document.querySelector('.bat-range i'); return text('#bat-topup') + '|' + (e ? e.getAttribute('style') : ''); };
const facts = () => text('#fact-strategy .v') + '|' + text('#fact-timeout .v');
const healthWarns = () => {	// null without a gauge
  const arc = document.querySelector('[data-gauge="health"] circle:nth-child(2)'), probe = document.body.appendChild(document.createElement('i'));
  probe.style.color = 'var(--warn)';
  const warn = getComputedStyle(probe).color;
  probe.remove();
  return arc && { shown: getComputedStyle(arc).stroke === warn, wanted: window.S.data.values.battery_soh < 80 };
};
const ribbons = () => [...document.querySelectorAll('#flow-box .flow-ribbon')].map(r => r.dataset.from + '>' + r.dataset.to).join();
const TOP_UP = { 'control-active-saver': 'Tops up from 60% to 85%', 'control-limited': 'Tops up from 60% to 85%', 'control-loop': 'Tops up from 60% to 85%', 'control-topup': 'Topping up to 85%' };
const FACTS = { 'control-active-saver': 'Inverter by itself|None', 'control-topup': 'Topping up|None', 'control-loop': 'Logger adjusts|1 h, then as before' };
const NO_CHART = ['unknown', 'table-only'];

async function sceneChecks(page, scene) {
  const shown = await page.evaluate(`(() => { const text = ${text}; return { topUp: (${topUp})(), facts: (${facts})(), health: (${healthWarns})(), ribbons: (${ribbons})(),
    note: text('#chart-note'), times: [...document.querySelectorAll('#chart .axis-text')].filter(e => /^[0-9]{2}:[0-9]{2}$/.test(e.textContent)).length,
    banner: text('#banner'), chart: [...document.querySelectorAll('#chart path')].length >= 2 && !!document.querySelector('#chart .peak-text') }; })()`);
  // The levels between which the battery is topped up, and only then
  expect(TOP_UP[scene] ? shown.topUp.startsWith(TOP_UP[scene]) && shown.topUp.includes('left:60%;width:25%') : shown.topUp === '|', 'top-up', shown.topUp);
  if (FACTS[scene]) expect(shown.facts === FACTS[scene], 'facts', shown.facts);
  if (!NO_CHART.includes(scene)) expect(shown.chart, 'chart', 'no line or no peak');
  if (scene === 'fresh' || scene === 'first-hour') expect((scene === 'fresh' || shown.times >= 2) && shown.note.includes('min so far'), 'short-chart', shown);
  if (scene === 'fault') expect(shown.banner.includes('ID002'), 'fault', shown.banner);
  if (scene === 'all-sources') for (const part of ['solar>home', 'battery>home', 'grid>home']) expect(shown.ribbons.includes(part), 'all-sources', shown.ribbons);
  if (scene === 'deye') {
    await page.evaluate(() => document.querySelectorAll('details.setting').forEach(e => { e.open = true; }));
    for (const [check, what] of await page.evaluate(layoutProblems)) fail(check + ', opened', what);
    const all = await page.evaluate(() => document.getElementById('content').innerText + document.getElementById('b-pill').innerText);
    for (const part of ['W31 Battery lost', 'Warning', 'No charging allowed', 'Discharge up to 100 A', 'Zero export to load, time of use', '00:00 to 04:00',
      'From the generator', 'Nothing is sold', 'Wind turbine', 'Released']) expect(all.includes(part), 'deye', part);
    expect(!all.includes('All good'), 'deye', 'all good in spite of a warning');
    expect(await page.evaluate(() => !document.getElementById('bat-mode').checkVisibility() && !document.querySelector('.cell-btn')
      && [...document.querySelectorAll('.setting .allow')].filter(e => e.checkVisibility()).length === 2), 'deye', 'the two drawers with settings offer to turn control on, nothing else');
  }
  if (scene === 'control-off') expect((await page.evaluate(() => document.getElementById('inv-mode-sections').textContent)).includes('Most from the grid5000 W'), 'sections', 'not shown while control is off');
  if (scene === 'control-active-saver') expect(!await page.evaluate(() => document.getElementById('inv-mode-sections').textContent), 'sections', 'shown next to the controls');
  expect(!shown.health || shown.health.shown === shown.health.wanted, 'health-colour', shown.health);
}

// ---- What the page does. Each starts with its scene freshly opened.
const button = (page, name) => page.getByRole('button', { name, exact: true });
const field = (page, name) => page.locator(`input[aria-label="${name}"]`);
const apply = '.ctrl-actions .apply';
const SETTINGS = ['bat-mode', 'inv-mode', 'export'];
const openAll = page => page.evaluate(ids => ids.forEach(id => { document.getElementById(id).open = true; }), [...SETTINGS, 'logger-sec']);
const states = page => page.evaluate(ids => ids.map(id => document.getElementById(id + '-state').textContent).join('|'), SETTINGS);
const values = posts => posts.map(p => new URL(p.url)).map(u => u.searchParams.get('key') + '=' + u.searchParams.get('value')).join(' ');

const behaviours = {
  // The energy flows for every mix of sun, battery, grid and use. Below 30 W is noise, and not shown.
  flows: ['day', async page => {
    const problem = await page.evaluate(() => {
      for (const pv of [0, 40, 600, 5000]) for (const battery of [-3000, -1500, -40, 0, 800]) for (const load of [100, 900, 3600, 9000]) for (const loss of [0, 20, 140]) {
        const grid = pv - battery - loss - load, f = window.flows({ pv_power: pv, load_power: load, grid_power: grid, battery_power: battery });
        const want = [pv >= 30 && 'solar', battery <= -30 && 'battery', grid <= -30 && 'grid'].filter(Boolean).join();
        const got = f.sources.map(s => s.id).join(), home = f.links.filter(l => l.to === 'home').reduce((sum, l) => sum + l.w, 0);
        const sink = f.sinks.find(s => s.id === 'home');
        if (got !== want || Math.abs(home - (sink ? sink.w : 0)) >= 30) return [pv, battery, load, loss, want, got, home];
      }
    });
    expect(!problem, 'sources', problem);
  }],

  'open-parts': ['day', async page => {	// an opened part stays open through a poll
    await page.click('#all-values > summary');
    await page.waitForTimeout(6000);
    expect(await page.evaluate(() => document.getElementById('all-values').open), 'closed after a poll');
  }],

  'hidden-page': ['day', async (page, posts, requests) => {	// nobody looks: nothing is asked
    await page.evaluate(() => {
      Object.defineProperty(document, 'hidden', { get: () => true });
      Object.defineProperty(document, 'visibilityState', { get: () => 'hidden' });
      document.dispatchEvent(new Event('visibilitychange'));
    });
    await page.waitForTimeout(1000);
    const before = requests.length;
    await page.waitForTimeout(7000);
    expect(requests.length === before, 'still asks', requests.slice(before));
  }],

  model: ['day', async (page, posts) => {
    await page.click('#logger-sec > summary');
    for (const id of ['deye-hybrid', 'auto']) {
      await page.click('#model-change-btn');
      await page.selectOption('#model-select', id);
      await page.click('#model-use-btn');
      await page.waitForTimeout(1000);
      expect(posts.some(p => p.url.endsWith('/solar/model?use=' + id)), 'not sent', id);
    }
  }],

  network: ['day', async (page, posts) => {	// what other apps may do
    const name = () => page.textContent('#net-name'), sent = () => posts.map(p => new URL(p.url).searchParams.get('access')).join('|');
    await page.click('#logger-sec > summary');
    expect(await name() === 'Can only read' && !await page.locator('#net-panel').isVisible() && !await page.locator('#net-last').isVisible(), 'at first', await name());
    await page.click('#net-change-btn');
    expect(!await page.locator('#net-from').isVisible(), 'asks for an address without need');
    await page.selectOption('#net-select', 'write');
    expect((await page.textContent('#net-note')).includes('every setting of the inverter'), 'no warning', await page.textContent('#net-note'));
    await page.fill('#net-from', '192.168.1');
    await page.waitForTimeout(6000);	// a poll must not take away what is typed
    expect(!posts.length && await page.inputValue('#net-from') === '192.168.1' && await name() === 'Can only read', 'sent too early', sent());
    await page.click('#net-use-btn');
    await page.waitForTimeout(500);
    expect((await page.textContent('#net-err')).includes('192.168.1.5') && await name() === 'Can only read', 'wrong address', await page.textContent('#net-err'));
    await page.fill('#net-from', ' 192.168.1.7 ');
    await page.click('#net-use-btn');
    await page.waitForTimeout(1000);
    expect(await name() === 'Can read and change settings, only 192.168.1.7' && !await page.locator('#net-panel').isVisible(), 'with an address', await name());
    for (const [id, shown] of [['write', 'Can read and change settings'], ['off', 'Blocked'], ['read', 'Can only read']]) {
      await page.click('#net-change-btn');
      await page.selectOption('#net-select', id);
      if (id === 'write') await page.fill('#net-from', '');
      await page.click('#net-use-btn');
      await page.waitForTimeout(1000);
      expect(await name() === shown, 'changed', await name());
    }
    expect(sent() === 'write 192.168.1|write 192.168.1.7|write|off|read' && posts.every(p => p.marked), 'sent', sent());
  }],

  'taken-over': ['control-taken-over', async (page, posts) => {	// another app did the last change, until the owner chooses again
    const last = await page.textContent('#net-last');
    expect(await states(page) === 'Watch only, taken over|Passive|No limit' && (await page.textContent('#ctrl-top')).includes('Another app'), 'not shown', await states(page));
    expect(last.includes('0x1187 and 5 more') && last.includes('192.168.111.222') && last.includes('wear out'), 'last write', last);
    await button(page, 'Battery saver').click();
    await page.click(apply);
    await page.waitForTimeout(1500);
    expect(values(posts) === 'battery_mode=battery_saver' && !(await states(page)).includes('taken over'), 'chosen again', [values(posts), await states(page)]);
  }],

  allow: ['control-off', async (page, posts) => {	// from a setting: asks there, sends nothing by itself
    expect(await states(page) === 'Off|Passive|No limit' && !await page.locator('#bat-link').isVisible(), 'at first', await states(page));
    expect(await page.locator('.setting select, .setting input').count() === 0, 'offers changes while they are not allowed');
    await page.click('#export .allow');
    await page.waitForTimeout(6000);
    expect(!posts.length && await page.locator('.ctrl-confirm').count() === 1 && await page.locator('#export .ctrl-confirm').isVisible(), 'question', values(posts));
    await page.click('.ctrl-confirm button.primary');
    await page.waitForTimeout(1500);
    expect(values(posts) === 'control=on', 'sent', values(posts));
    expect(posts.every(p => p.marked), 'header', 'no X-Requested-With');
    expect(await page.locator('#export .export-apply').isVisible(), 'still locked');
  }],

  'own-settings': ['deye', async (page, posts) => {	// of an inverter that the page knows nothing about
    const cell = name => page.locator(`[data-setting="${name}"]`), save = page.locator('.ctrl-confirm button.primary');
    await page.click('#inv-mode summary');
    await page.click('#inv-mode .allow:visible');
    expect(!posts.length, 'sent too early', values(posts));
    await save.click();
    await cell('slot2_charge').waitFor();
    expect(values(posts) === 'control=on' && !await page.locator('#bat-mode, #bat-link').evaluateAll(all => all.some(e => e.checkVisibility())), 'on', values(posts));
    await page.evaluate(() => scrollTo(0, 0));
    for (const [check, what] of await page.evaluate(layoutProblems)) fail(check + ', changeable', what);
    await cell('slot2_charge').click();
    const input = page.locator('.ctrl-confirm input');
    expect(await input.inputValue() === '20' && !await save.isEnabled(), 'at first');
    await input.fill('101');
    expect(!await save.isEnabled() && (await page.textContent('.ctrl-confirm .hint')) === '0 to 100 %', 'range');
    await input.fill('35');
    await page.waitForTimeout(6000);
    expect(await input.inputValue() === '35' && posts.length === 1, 'lost in a poll, or sent too early', values(posts));
    await page.screenshot({ path: `${out}/own-settings.png`, fullPage: true });
    await save.click();
    await page.getByText('35 %').waitFor({ timeout: 15000 });
    await cell('slots_days').click();
    await button(page, 'Sa').click();
    await save.click();
    await page.getByText('Mon Tue Wed Thu Fri Sat').waitFor({ timeout: 15000 });
    await cell('slot2_time').click();
    await page.locator('.ctrl-confirm input').fill('05:30');
    await save.click();
    await page.getByText('05:30 to 08:00').waitFor({ timeout: 15000 });
    await cell('inverter_mode').click();
    await button(page, 'Cancel').click();
    await cell('inverter_mode').click();
    await page.selectOption('.ctrl-confirm select', 'Export first');
    await save.click();
    await page.locator('#inv-mode').getByText('Export first, time of use').first().waitFor({ timeout: 15000 });
    expect(values(posts) === 'control=on slot2_charge=35 slots_days=123456 slot2_time=05:30 inverter_mode=Export first', 'sent', values(posts));
  }],

  stop: ['control-limited', async (page, posts) => {	// for all settings, so it is with the logger
    await page.click('#logger-ctrl .switch');
    await page.waitForTimeout(300);
    expect(!posts.length, 'sent too early', values(posts));
    await page.click('#logger-ctrl .ctrl-confirm button.primary');
    await page.waitForTimeout(1500);
    expect(values(posts) === 'control=off', 'sent', values(posts));
    expect(await states(page) === 'Off|Passive|5.0 kW' && await page.locator('.setting .allow').count() === 3, 'still on', await states(page));
  }],

  apply: ['control-active-saver', async (page, posts) => {	// only Apply sends, and only what changed
    await button(page, 'Battery saver').click();
    await field(page, 'Top up from').fill('50');
    await field(page, 'Up to').fill('80');
    await page.waitForTimeout(500);
    expect(!posts.length, 'sent too early', values(posts));
    await page.click(apply);
    await page.waitForTimeout(3000);
    expect(values(posts) === 'charge_floor=50 charge_target=80', 'sent', values(posts));
  }],

  // The logger refuses a step that does not fit the settings before it. Every order of changes has to pass.
  order: ['control-active-saver', async page => {
    const problem = await page.evaluate(() => {
      const fits = s => s.top_up_power <= s.saver_max_power && s.charge_target >= s.charge_floor + 5;
      const pairs = [[0, 5], [20, 60], [60, 85], [70, 80], [95, 100]], powers = [[0, 0], [500, 1000], [2000, 20000], [1000, 1000]];
      for (const a of pairs) for (const b of pairs) for (const p of powers) for (const q of powers) {
        const state = (levels, watts) => ({ charge_floor: levels[0], charge_target: levels[1], top_up_power: watts[0], saver_max_power: watts[1] });
        const live = { mode: 'battery_saver', charge_power: 0, auto_limit: 5000, ...state(a, p) }, want = state(b, q);
        const typed = Object.fromEntries(Object.entries(want).map(([k, v]) => [k, '' + v]));
        for (const [key, value] of window.controlSends({ mode: 'battery_saver', discharge: false, charge_power: 'x', auto_limit: '', ...typed }, live) || []) {
          live[key] = value;
          if (!fits(live)) return [a, b, p, q, key];
        }
        if (Object.keys(want).some(k => live[k] !== want[k])) return ['not all sent', a, b, p, q];
      }
    });
    expect(!problem, 'order', problem);
  }],

  'typing-saver': ['control-active-saver', page => typing(page, 'Top-up power')],
  'typing-charge': ['control-charge', page => typing(page, 'Charge power')],

  direction: ['control-charge', async (page, posts) => {	// changing only the direction is enough
    const halves = await page.locator('#ctrl-fields .ctrl-toggle button').evaluateAll(all => all.map(b => b.getBoundingClientRect().width));
    expect(halves.length === 2 && Math.abs(halves[0] - halves[1]) <= 1, 'halves', halves);
    await button(page, 'Discharge').click();
    await page.click(apply);
    await page.waitForTimeout(1500);
    expect(values(posts) === 'charge_power=-3000', 'sent', values(posts));
  }],

  theme: ['control-charge', async page => {	// what the browser draws by itself follows, too
    const look = () => page.evaluate(() => ['.ctrl-field .step', '.ctrl-field input'].map(s => getComputedStyle(document.querySelector(s)))
      .flatMap(s => [s.backgroundColor, s.color]).concat(getComputedStyle(document.documentElement).colorScheme));
    const before = await look();
    await page.click('#b-theme');
    const after = await look();
    expect(before.at(-1) !== after.at(-1) && before[0] !== after[0] && before[1] !== after[1] && before[3] !== after[3], 'colours', [before, after]);
    for (const [check, what] of await page.evaluate(layoutProblems)) fail(check, what);
    await page.screenshot({ path: `${out}/theme.png`, fullPage: true });
  }],

  settings: ['control-active-saver', async (page, posts) => {	// closed at first, with what the inverter has now; the battery leads to its setting
    const opened = () => page.evaluate(ids => ids.filter(id => document.getElementById(id).open).join(), SETTINGS);
    const link = () => page.textContent('#bat-link-text');
    expect(await opened() === '' && await states(page) === 'Battery saver|Passive|No limit', 'at first', [await opened(), await states(page)]);
    const order = await page.evaluate(() => [...document.querySelectorAll('#content > section, #content > details')].map(e => e.id).join());
    expect(order.endsWith('chart-sec,bat-mode,inv-mode,export,all-values,logger-sec'), 'order', order);
    await page.click('#bat-link');
    expect(await opened() === 'bat-mode' && await page.locator('#ctrl-modes').isVisible() && await link() === 'Battery saver', 'link', await opened());
    await button(page, 'Charge').click();
    await page.waitForTimeout(6000);
    expect(await opened() === 'bat-mode' && await states(page) === 'Battery saver|Passive|No limit', 'shows a choice that was not sent', await states(page));
    await page.evaluate(() => fetch('/solar/control?key=storage_mode&value=time_of_use', { method: 'POST', headers: { 'X-Requested-With': 'solar' } }));
    await page.waitForTimeout(6000);
    await page.click('#bat-link');	// now the inverter decides over the battery
    expect(await link() === 'Time of use' && await opened() === 'bat-mode,inv-mode', 'link to the inverter mode', [await link(), await opened()]);
  }],

  'inverter-mode': ['control-active-saver', async (page, posts) => {	// asks first; cancelling sends nothing
    expect(await page.inputValue('#inv-select') === 'passive' && !await page.isEnabled('.mode-apply'), 'at first');
    await page.selectOption('#inv-select', 'time_of_use');
    await page.waitForTimeout(6000);
    expect(await page.inputValue('#inv-select') === 'time_of_use', 'lost in a poll', await page.inputValue('#inv-select'));
    await page.click('.mode-apply');
    await button(page, 'Cancel').click();
    expect(!posts.length && !await page.locator('.ctrl-confirm').count(), 'sent too early', values(posts));
    await page.click('.mode-apply');
    await page.selectOption('#inv-select', 'timing');	// a question about another mode does not stay
    expect(!await page.locator('.ctrl-confirm').count(), 'old question');
    await page.click('.mode-apply');
    await page.click('.ctrl-confirm button.primary');
    await page.waitForTimeout(1500);
    expect(values(posts) === 'storage_mode=timing' && !await page.isEnabled('.mode-apply'), 'sent', values(posts));
    const offered = await page.locator('#inv-select option').evaluateAll(all => all.map(o => o.value).join());
    expect(!/off_grid|generator/.test(offered), 'offers what can cut off the house', offered);
  }],

  // The limits come first, then the mode that goes by them
  'peak-shaving': ['control-active-saver', async (page, posts) => {
    await page.selectOption('#inv-select', 'peak_shaving');
    expect(!await page.isEnabled('.mode-apply') && !await page.isEnabled('.plan-apply'), 'at first');
    const buy = field(page, 'Most from the grid'), sell = page.locator('#ctrl-plan input[aria-label="Most to the grid"]');
    await sell.fill('3000');
    for (const bad of ['', '99', '50001', '-500', 'x']) {
      await buy.fill(bad);
      expect(!await page.isEnabled('.plan-apply'), 'can save', bad);
    }
    await buy.fill('5000');
    await page.waitForTimeout(6000);
    expect(await buy.inputValue() === '5000' && await buy.evaluate(e => e === document.activeElement), 'lost in a poll');
    await page.click('.plan-apply');
    expect(!posts.length, 'sent too early', values(posts));
    await page.click('#ctrl-plan .ctrl-confirm button.primary');
    await page.waitForTimeout(1500);
    expect(values(posts) === 'peak_shaving=5000 3000' && await page.isEnabled('.mode-apply'), 'sent', values(posts));
  }],

  timing: ['control-active-saver', async (page, posts) => {
    await page.selectOption('#inv-select', 'timing');
    expect(await field(page, 'Charge: From').inputValue() === '00:01' && !await page.isEnabled('.plan-apply'), 'at first');
    await field(page, 'Charge: From').fill('22:30');
    await field(page, 'Charge: Until').fill('22:30');
    expect(!await page.isEnabled('.plan-apply'), 'same time');
    await field(page, 'Charge: Until').fill('06:00');
    await page.locator('[data-plan="on2"]').getByRole('button', { name: 'Off', exact: true }).click();
    await page.click('.plan-apply');
    await page.click('#ctrl-plan .ctrl-confirm button.primary');
    await page.waitForTimeout(1500);
    expect(values(posts) === 'timing=0 on 22:30-06:00 1000 off 23:01-23:59 1000', 'sent', values(posts));
    await page.selectOption('#plan-slot', '2');	// asks before it tells the inverter
    expect(posts.length === 1, 'slot sent too early');
    await button(page, 'Cancel').click();
    expect(await page.inputValue('#plan-slot') === '0', 'cancelled');
    await page.selectOption('#plan-slot', '2');
    await page.click('#ctrl-plan .ctrl-confirm button.primary');
    await page.waitForTimeout(1500);
    expect(posts.length === 2 && values(posts).endsWith('timing_slot=2') && await field(page, 'Charge: From').inputValue() === '00:00', 'other rule', values(posts));
  }],

  'time-of-use': ['control-active-saver', async (page, posts) => {
    await page.selectOption('#inv-select', 'time_of_use');
    const rule = page.locator('#ctrl-plan');
    await rule.getByRole('button', { name: 'On', exact: true }).click();
    await field(page, 'Up to').last().fill('29');
    expect(!await page.isEnabled('.plan-apply'), 'too low');
    await rule.locator('input[aria-label="Up to"]').fill('80');
    await page.selectOption('select[aria-label="Last day, month"]', '04');
    await field(page, 'Last day, day').fill('31');
    expect(!await page.isEnabled('.plan-apply'), '31 April');
    await field(page, 'Last day, day').fill('5');
    for (const day of ['Sa', 'Su']) await rule.getByRole('button', { name: day, exact: true }).click();
    await page.click('.plan-apply');
    await page.click('#ctrl-plan .ctrl-confirm button.primary');
    await page.waitForTimeout(1500);
    expect(values(posts) === 'time_of_use=0 on 00:00-02:00 80 4000 10-01 04-05 12345', 'sent', values(posts));
  }],

  'export-limit': ['control-active-saver', async (page, posts) => {
    const limit = page.locator('#in-export_limit');
    expect(!await limit.isVisible() && !await page.isEnabled('.export-apply'), 'at first');
    await button(page, 'Limited').click();
    for (const bad of ['', '150', '20100', '-100', 'x']) {
      await limit.fill(bad);
      expect(!await page.isEnabled('.export-apply'), 'can apply', bad);
    }
    await limit.fill('5000');
    await page.waitForTimeout(6000);
    expect(await limit.inputValue() === '5000' && await limit.evaluate(e => e === document.activeElement), 'lost in a poll');
    await page.click('.export-apply');
    expect(!posts.length, 'sent too early', values(posts));
    await page.click('.ctrl-confirm button.primary');
    await page.waitForTimeout(1500);
    expect(values(posts) === 'export_limit=5000' && !await page.isEnabled('.export-apply'), 'sent', values(posts));
    await button(page, 'No limit').click();
    await page.click('.export-apply');
    await page.click('.ctrl-confirm button.primary');
    await page.waitForTimeout(1500);
    expect(values(posts) === 'export_limit=5000 export_limit_on=off', 'lifted', values(posts));
  }],

  refused: ['control-refuse', async page => {
    await button(page, 'Automatic').click();
    await field(page, 'Automatic limit').fill('5000');
    await page.click(apply);
    await page.waitForTimeout(1500);
    const message = await page.locator('#bat-mode .ctrl-msg').textContent();
    expect(message.includes('refused'), 'message', message);
  }],
};

// The field keeps the focus and the text after every key and through a poll
async function typing(page, name) {
  const input = field(page, name), step = async (what, wanted) => {
    const value = await input.inputValue(), focused = await input.evaluate(e => e === document.activeElement);
    expect(value === wanted && focused, what, { value, focused });
  };
  await input.click();
  await page.keyboard.press('ControlOrMeta+A');
  for (const typed of ['1', '17', '175', '1750']) {
    await page.keyboard.press(typed.at(-1));
    await step('key', typed);
  }
  await page.waitForTimeout(6000);
  await step('poll', '1750');
  await page.keyboard.press('ArrowUp');
  await step('arrow', '1800');
  await page.click(`button[aria-label="Less: ${name}"]`);
  expect(await input.inputValue() === '1700', 'less', await input.inputValue());
  for (const bad of ['', '12.5', '99999', '-5', 'abc']) {
    await input.fill(bad);
    expect(!await page.isEnabled(apply), 'can apply', bad);
  }
  await input.fill('1700');
  expect(await page.isEnabled(apply), 'cannot apply', '1700');
}

async function open(browser, scene, width, use) {
  const context = await browser.newContext({ viewport: { width, height: 850 } }), page = await context.newPage();
  const posts = [], requests = [];
  let running = 0;
  const polls = r => r.resourceType() === 'fetch' && r.method() === 'GET';
  page.setDefaultTimeout(15000);
  page.on('console', m => { if (m.type() === 'error' && !((scene === 'control-refuse' || where === 'network') && m.text().includes('400'))) fail('console', m.text().slice(0, 100)); });
  page.on('pageerror', e => fail('page error', e.message));
  page.on('request', r => {
    requests.push(r.url());
    expect(r.url().startsWith(url), 'asks another host', r.url());
    if (r.method() === 'POST') posts.push({ url: r.url(), marked: r.headers()['x-requested-with'] === 'solar' });
    if (polls(r)) expect(++running === 1, 'polls at once', running);
  });
  for (const end of ['requestfinished', 'requestfailed']) page.on(end, r => { if (polls(r)) running--; });
  try {
    await page.goto(`${url}/?scene=${scene}`, { waitUntil: 'domcontentloaded' });
    await page.waitForFunction(() => window.S.data && window.S.history && !window.S.busy, null, { timeout: 30000 });
    await page.waitForTimeout(300);
    await use(page, posts, requests);
  } catch (e) {
    fail('stopped', e.message.split('\n')[0]);
  }
  await context.close();
}

(async () => {
  const browser = await chromium.launch({ args: ['--no-sandbox'] });
  for (const job of jobs.split(',')) {
    if (behaviours[job]) {
      where = job;
      const [scene, run] = behaviours[job];
      await open(browser, scene, 1200, async (page, ...rest) => {
        if (scene.startsWith('control-') && job !== 'settings') await openAll(page);
        await run(page, ...rest);
      });
      continue;
    }
    for (const width of widths) {
      where = `${job} ${width}`;
      await open(browser, job, width, async page => {
        for (const [check, what] of await page.evaluate(layoutProblems)) fail(check, what);
        await sceneChecks(page, job);
        await page.screenshot({ path: `${out}/${job}-${width}.png`, fullPage: true });
        if (!job.startsWith('control-')) return;
        await openAll(page);
        for (const [check, what] of await page.evaluate(layoutProblems)) fail(check + ', opened', what);
        await page.screenshot({ path: `${out}/${job}-${width}-open.png`, fullPage: true });
      });
    }
  }
  await browser.close();
  console.log('DONE');
})();
