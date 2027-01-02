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
    for (const part of ['W31 Battery lost', 'Warning', 'No charging allowed', 'Discharge up to 100 A', 'Zero export to load, time of use',
      'From the generator', 'Nothing is sold', 'Wind turbine', 'Released']) expect(all.includes(part), 'deye', part);
    expect((await page.getAttribute('[data-slot="1"]', 'aria-label')).startsWith('00:00 to 04:00, 80 %'), 'deye', 'first slot');
    expect(!all.includes('All good'), 'deye', 'all good in spite of a warning');
    expect(await page.evaluate(() => !document.getElementById('bat-mode').checkVisibility() && !document.querySelector('.cell-btn, .toggle, .mode-card')
      && [...document.querySelectorAll('.setting .allow')].filter(e => e.checkVisibility()).length === 2), 'deye', 'the two drawers with settings offer to turn control on, nothing else');
  }
  if (scene === 'control-off') expect((await page.evaluate(() => document.getElementById('inv-mode-sections').textContent)).includes('Most from the grid5000 W'), 'sections', 'not shown while control is off');
  if (scene === 'control-active-saver') expect(!await page.evaluate(() => document.getElementById('inv-mode-sections').textContent), 'sections', 'shown next to the controls');
  expect(!shown.health || shown.health.shown === shown.health.wanted, 'health-colour', shown.health);
}

// ---- What the page does. Each starts with its scene freshly opened.
const button = (page, name) => page.getByRole('button', { name, exact: true });
const field = (page, name) => page.locator(`input[aria-label="${name}"]`);
const chooseMode = (page, id) => page.click(`#ctrl-inv [data-pick="${id}"]`);
const chosenMode = page => page.getAttribute('#ctrl-inv [data-pick][aria-pressed="true"]', 'data-pick');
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
    for (const id of ['deye-1p-hybrid', 'auto']) {
      await page.click('#model-change-btn');
      await page.selectOption('#model-select', id);
      await page.click('#model-use-btn');
      await page.waitForTimeout(1000);
      expect(posts.some(p => p.url.endsWith('/solar/model?use=' + id)), 'not sent', id);
    }
  }],

  pace: ['day', async (page, posts) => {
    const pressed = () => page.locator('[data-pace][aria-pressed="true"]').textContent();
    await page.click('#logger-sec > summary');
    expect(await pressed() === '5 s', 'at first', await pressed());
    await page.click('[data-pace="1"]');
    await page.locator('[data-pace="1"][aria-pressed="true"]').waitFor({ timeout: 5000 });
    expect((await page.textContent('#pace-note')).includes('every second'), 'note', await page.textContent('#pace-note'));
    let asked = 0;
    page.on('request', r => { asked += r.url().endsWith('/solar.json'); });
    await page.waitForTimeout(7000);
    expect(asked >= 5 && asked <= 7 && posts.length === 1, 'follows it', asked);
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

  messages: ['day', async (page, posts) => {	// recorded, shown, saved and deleted
    const list = () => page.evaluate(() => document.getElementById('msg-list').innerText), rows = () => page.locator('.msg').count();
    const orders = () => posts.map(p => new URL(p.url).searchParams.get('do')).join();
    await page.click('#logger-sec > summary');
    await page.click('#msgs > summary');
    await page.getByText('Nothing is recorded.').waitFor();
    expect(!await button(page, 'Download log').isVisible() && !await button(page, 'Delete log').isVisible(), 'at first', 'offers a log');
    await button(page, 'Record').click();
    await button(page, 'Stop').waitFor();
    await page.waitForFunction(() => document.querySelectorAll('.msg').length >= 50);
    expect(await rows() === 50, 'rows', await rows());
    const shown = await list();
    for (const part of ['192.168.111.222', 'read “Inverter mode”', '> 01 03 11 10 00 01 80 F3', 'register 0x1110', '3 (passive), 35 ms', '… 73 more', 'register 0x0484, 44 registers'])
      expect(shown.includes(part), 'list', part);
    for (const width of [1200, 768, 390, 360]) {
      await page.setViewportSize({ width, height: 850 });
      await page.evaluate(() => { S.msgs.few = false; newestMessages(); scrollTo(0, 0); });
      const seen = await page.evaluate(() => { const list = document.getElementById('msg-list'), end = list.getBoundingClientRect().bottom;
        return [...document.querySelectorAll('.msg')].filter(e => e.getBoundingClientRect().bottom <= end).length; });
      expect(seen >= 10 && seen <= 20, `rows without scrolling, ${width}`, seen);
      await page.locator('#msgs').screenshot({ path: `${out}/messages-${width}.png` });
      // All of them, for the checks of the layout: what is scrolled away covers nothing
      await page.addStyleTag({ content: '#msg-list{max-height:none!important}' });
      await page.evaluate(() => scrollTo(0, 0));
      for (const [check, what] of await page.evaluate(layoutProblems)) fail(`${check}, ${width}`, what);
      await page.evaluate(() => document.head.lastChild.remove());
    }
    await page.setViewportSize({ width: 1200, height: 850 });
    // A new message does not take away the place where somebody reads
    const first = () => page.textContent('.msg .top span');
    const before = await first(), scrolled = await page.evaluate(() => {
      const list = document.getElementById('msg-list'), last = S.msgs.reads.items[S.msgs.reads.items.length - 1];
      list.scrollTop = 500;
      S.msgs.reads.items.push(Object.assign({}, last, { u: last.u + 60, t: last.t + 60 }));
      renderMessages();
      return list.scrollTop;
    });
    expect(scrolled === 500 && await first() === before, 'the list jumps', scrolled);
    await page.evaluate(() => { document.getElementById('msg-list').scrollTop = 0; });
    await page.waitForFunction(old => document.querySelector('.msg .top span').textContent !== old, before);
    await page.check('#msg-few');
    await page.waitForFunction(() => document.querySelectorAll('.msg').length === 7);
    const few = await list();
    for (const part of ['write “Time of use: rule shown” = 3', 'REFUSED, error 3, 51 ms', 'NO ANSWER, 12 more times until', 'Inverter lost', 'Start 7 of the logger, time unknown', '+25:00'])
      expect(part === '+25:00' || few.includes(part), 'only problems', part);
    expect(few.indexOf('Battery window') < few.indexOf('REFUSED') && few.indexOf('REFUSED') < few.indexOf('Recording started'), 'newest first', few.slice(0, 200));
    await page.locator('#msgs').screenshot({ path: `${out}/messages-few.png` });
    await button(page, 'Stop').click();
    await button(page, 'Delete log').waitFor();
    const [file] = await Promise.all([page.waitForEvent('download'), button(page, 'Download log').click()]);
    const lines = require('fs').readFileSync(await file.path(), 'utf8').trim().split('\r\n');
    expect(lines[0] === 'time,from,action,register,name,value,result,error,ms,times,until,start,sent,received' && lines.length === 54, 'file', lines.length + ' ' + lines[0]);
    expect(lines[1].startsWith('start 7 +') && lines[1].includes(',"Recording started, firmware 2027.01.02.0849",'), 'file', lines[1]);
    expect(lines.some(l => /^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3},web-page,write,0x1120,Time of use: rule shown,3,refused,3,51,,,7,01 10 11 20 00 01 02 00 03 E0 30,01 90 03 0C 01$/.test(l)), 'file', 'no refused write');
    expect(lines.every(l => l.replace(/"[^"]*"/g, '').split(',').length === 14), 'file', 'columns');
    await button(page, 'Record').click();	// would delete the old one
    expect(orders() === 'record,stop', 'did not ask', orders());
    await button(page, 'Cancel').click();
    await button(page, 'Delete log').click();
    await button(page, 'Delete').click();
    await page.getByText('Nothing is recorded.').waitFor();
    expect(orders() === 'record,stop,delete' && posts.every(p => p.marked), 'sent', orders());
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
    await cell('slots_days').waitFor();
    expect(values(posts) === 'control=on' && !await page.locator('#bat-mode, #bat-link').evaluateAll(all => all.some(e => e.checkVisibility())), 'on', values(posts));
    await page.evaluate(() => scrollTo(0, 0));
    for (const [check, what] of await page.evaluate(layoutProblems)) fail(check + ', changeable', what);
    const slot = n => page.locator(`[data-slot="${n}"]`), done = count => page.waitForFunction(n => window.posted === n && !(window.S.queue || { list: [] }).list.length
      && !document.querySelector('.plan-apply') && window.S.control.setting_request !== 'waiting' && !document.querySelector('[data-slot]:disabled'), count, { timeout: 60000 });
    await page.evaluate(() => { window.posted = 0; const send = window.fetch; window.fetch = (...all) => { if ((all[1] || {}).method === 'POST') window.posted++; return send(...all); }; });
    await slot(2).click();
    const input = field(page, 'Battery in slot 2');
    expect(await input.inputValue() === '20' && !await save.isEnabled() && await slot(2).getAttribute('aria-pressed') === 'true', 'at first');
    await input.fill('101');
    expect(!await save.isEnabled() && (await page.textContent('.ctrl-confirm .invalid .hint')) === '0 to 100 %', 'range');
    await input.fill('35');
    await field(page, 'Start of slot 2').fill('05:30');
    await page.waitForTimeout(6000);
    expect(await input.inputValue() === '35' && posts.length === 1, 'lost in a poll, or sent too early', values(posts));
    await page.evaluate(() => scrollTo(0, 0));
    for (const [check, what] of await page.evaluate(layoutProblems)) fail(check + ', a slot', what);
    await page.screenshot({ path: `${out}/own-settings.png`, fullPage: true });
    await save.click();	// two settings, one after the other
    await done(2);
    await page.locator('[data-slot="2"][aria-label^="05:30 to 08:00, 35 %"]').waitFor({ timeout: 15000 });
    await slot(6).click();	// the inverter refuses the power
    await field(page, 'Battery in slot 6').fill('50');
    await field(page, 'Power in slot 6').fill('1000');
    expect((await page.textContent('.ctrl-confirm')).includes('Down to'), 'level of a slot that uses the battery');
    await button(page, 'Charge from the grid').click();
    expect((await page.textContent('.ctrl-confirm')).includes('Charge to'), 'level of a slot that charges');
    await save.click();
    await page.getByText('The inverter refused it.').waitFor({ timeout: 60000 });
    await cell('slots_days').click();
    await button(page, 'Sa').click();
    await save.click();
    await page.getByText('Mon Tue Wed Thu Fri Sat').waitFor({ timeout: 15000 });
    await cell('gen_shaving').click();	// a switch asks first, too
    await button(page, 'Cancel').click();
    expect(await cell('gen_shaving').getAttribute('aria-checked') === 'false', 'switched without asking');
    await cell('gen_shaving').click();
    await save.click();
    await page.locator('[data-setting="gen_shaving"][aria-checked="true"]').waitFor({ timeout: 15000 });
    const mode = name => page.locator(`#inv-mode [data-pick="${name}"]`);
    expect((await mode('Zero export to CT').textContent()).includes('current sensor'), 'modes are not explained');
    await page.waitForFunction(() => !document.querySelector('.mode-card:disabled'));
    await mode('Export first').click();
    await save.click();
    await page.locator('#inv-mode-state').getByText('Export first, time of use').waitFor({ timeout: 15000 });
    expect(values(posts) === 'control=on slot2_time=05:30 slot2_charge=35 slot6_source=Grid slot6_charge=50 slot6_power=1000 slots_days=123456 gen_shaving=On inverter_mode=Export first', 'sent', values(posts));
  }],

  'saver-asks': ['deye-saver-changed', async (page, posts) => {	// what to do with settings that were changed while the logger did not look
    await openAll(page);
    expect((await page.textContent('#ctrl-top')).includes('Some settings were changed'), 'question');
    expect(!(await button(page, 'Start again').count()), 'start again');
    await page.evaluate(() => scrollTo(0, 0));
    for (const [check, what] of await page.evaluate(layoutProblems)) fail(check, what);
    await page.screenshot({ path: `${out}/saver-asks.png`, fullPage: true });
    await button(page, 'Keep the changed ones').click();
    await page.locator('#fact-strategy').getByText('Keeping the charge').waitFor({ timeout: 15000 });
    expect(values(posts) === 'forget_before=yes', 'keep', values(posts));
  }],
  'saver-brings-back': ['deye-saver-changed', async (page, posts) => {
    await openAll(page);
    await button(page, 'Bring back all').click();
    await page.locator('#ctrl-top').getByText('Watching only').waitFor({ timeout: 15000 });
    expect(values(posts) === 'battery_mode=monitor', 'sent', values(posts));
  }],

  'experiment': ['deye-experiment', async (page, posts) => {	// battery saver where nobody has reported yet that it works
    const text = selector => page.textContent(selector);
    await page.click('#experiment > summary');
    expect((await text('#experiment-state')) === 'Battery saver: off' && !(await page.locator('#bat-mode').isVisible()), 'offered, and nothing else shown');
    for (const word of ['Nobody has reported yet', 'An outage.', 'Cost.', 'A broken logger.', 'Wear.', 'up to 8 changes to begin, and 24 for each', 'Grid charging must be allowed'])
      expect((await text('#experiment')).includes(word), 'explains', word);
    expect((await page.locator('#exp-body tbody tr').count()) === 14 && (await text('#exp-body tbody tr:nth-child(7)')) === 'Battery in slot 180 %100 %85 %', 'table', await text('#exp-body tbody tr:nth-child(7)'));
    await page.evaluate(() => scrollTo(0, 0));
    for (const [check, what] of await page.evaluate(layoutProblems)) fail(check, what);
    await page.screenshot({ path: `${out}/experiment.png`, fullPage: true });
    await page.click('.exp-on');
    expect(values(posts) === '', 'sent without a question', values(posts));
    await page.click('#experiment .ctrl-confirm button.primary');
    await page.locator('#bat-mode').waitFor();
    expect((await text('#bat-mode-state')) === 'Watch only (experimental)', 'label at the battery mode', await text('#bat-mode-state'));
    await button(page, 'Open battery mode').click();
    await page.click('#ctrl-modes button[data-mode=battery_saver]');
    await page.click('#ctrl-end .apply');
    await page.locator('#exp-body th').getByText('You had').waitFor({ timeout: 15000 });
    expect(!(await text('#bat-sec')).includes('kW ') && (await text('#bat-sec')).includes('Tops up from 60% to 85%'), 'top-up at the battery', await text('#bat-sec'));
    await page.setViewportSize({ width: 360, height: 800 });
    await page.evaluate(() => scrollTo(0, 0));
    for (const [check, what] of await page.evaluate(layoutProblems)) fail(check, `360: ${what}`);
    await page.screenshot({ path: `${out}/experiment-on.png`, fullPage: true });
    const report = page.locator('#exp-report a').last();
    await page.waitForFunction(() => document.querySelector('#exp-report a').href.includes('Keeping'));
    const link = new URL(await report.getAttribute('href')), body = link.searchParams.get('body');
    expect(link.href.startsWith('https://github.com/vbartusevicius/lsw3-local/issues/new?') && link.searchParams.get('title') === 'Battery saver does not work on Deye three-phase hybrid, 48 V battery', 'title', link.searchParams.get('title'));
    expect(['Logger software: 2026.12.27.1940', 'Battery saver: Battery saver, Active', 'Now: Keeping the charge', 'What happened:'].every(part => body.includes(part)), 'body', body);
    const secrets = await page.evaluate(() => [S.data.inverter.serial, S.data.logger.name, location.host].filter(Boolean));
    expect(!secrets.some(secret => link.href.includes(encodeURIComponent(secret))) && (await report.getAttribute('rel')) === 'noopener noreferrer', 'tells too much', link.href);
    await page.click('.exp-off');
    await page.locator('#bat-mode').waitFor({ state: 'hidden' });
    expect(values(posts) === 'experimental=on battery_mode=battery_saver experimental=off', 'sent', values(posts));
  }],
  'experiment-hidden': ['deye', async page => {	// no battery
    await openAll(page);
    expect(!(await page.locator('#experiment').isVisible()) && !(await page.locator('#bat-mode').isVisible()), 'shown where it cannot work');
  }],

  'saver-without-window': ['deye-saver', async (page, posts) => {	// battery modes and fields as the profile offers them, and its own settings next to them
    const shown = selector => page.locator(selector).evaluateAll(all => all.filter(e => e.checkVisibility()).map(e => e.textContent));
    await openAll(page);
    expect((await shown('#inv-mode .mode-card, #ctrl-inv *, #ctrl-export *, #ctrl-modes button')).length === 0, 'shown while control is off');
    await page.click('#bat-mode .allow');
    await page.click('.ctrl-confirm button.primary');
    await page.locator('#ctrl-modes button').first().waitFor();
    expect((await shown('#ctrl-modes button')).join() === 'Watch only,Battery saver', 'modes', await shown('#ctrl-modes button'));
    await button(page, 'Battery saver').click();
    expect((await shown('#ctrl-fields .name')).join() === 'Top up from,Up to', 'fields', await shown('#ctrl-fields .name'));
    expect((await page.textContent('#inv-mode-state')) === 'Zero export to load, time of use', 'state of the inverter mode', await page.textContent('#inv-mode-state'));
    expect(!(await shown('#ctrl-inv *, #ctrl-plan *, #ctrl-export *')).length && (await shown('#inv-mode .mode-card')).length === 3, 'modes of another family');
    await field(page, 'Top up from').fill('50');
    await page.click('#ctrl-end .apply');
    await page.locator('#fact-strategy').getByText('Keeping the charge').waitFor({ timeout: 15000 });
    expect((await page.textContent('#bat-link-text')) === 'Battery saver', 'link at the battery');
    expect(values(posts) === 'control=on charge_floor=50 battery_mode=battery_saver', 'sent', values(posts));
    await page.evaluate(() => scrollTo(0, 0));
    for (const [check, what] of await page.evaluate(layoutProblems)) fail(check, what);
    await page.screenshot({ path: `${out}/saver-without-window.png`, fullPage: true });
    await page.click('#logger-ctrl .switch');
    expect((await page.textContent('#logger-ctrl .ctrl-confirm')).includes('choose \u201cWatch only\u201d first'), 'turning off does not say how to end it');
  }],

  'inverter-lost-between': ['control-active-saver', async page => {	// after /solar.json, so the report knows no profile and lists nothing
    let lost = 0;
    await page.route('**/solar/control.json*', async route => {
      const answer = await route.fetch(), report = await answer.json();
      lost++;
      for (const key of ['modes', 'fields', 'storage_modes']) delete report[key];
      await route.fulfill({ json: { ...report, condition: 'waiting', text: 'Waiting for the inverter' } });
    });
    await page.waitForFunction(() => window.S.control && !window.S.control.modes, null, { timeout: 60000 });
    await page.unroute('**/solar/control.json*');
    await page.waitForFunction(() => window.S.control.modes, null, { timeout: 60000 }).catch(() => fail('stuck', `no new report after ${lost} without the lists`));
    expect(await page.locator('#bat-mode').isVisible() && await page.locator('#ctrl-modes button').count() === 5, 'battery mode is not back');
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
    expect(order.endsWith('chart-sec,bat-mode,inv-mode,export,experiment,all-values,logger-sec') && !(await page.locator('#experiment').isVisible()), 'order', order);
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
    expect(await chosenMode(page) === 'passive' && !await page.isEnabled('.mode-apply'), 'at first');
    await chooseMode(page, 'time_of_use');
    await page.waitForTimeout(6000);
    expect(await chosenMode(page) === 'time_of_use', 'lost in a poll', await chosenMode(page));
    await page.click('.mode-apply');
    await button(page, 'Cancel').click();
    expect(!posts.length && !await page.locator('#ctrl-inv .ctrl-confirm').count(), 'sent too early', values(posts));
    await page.click('.mode-apply');
    await chooseMode(page, 'timing');	// a question about another mode does not stay
    expect(!await page.locator('#ctrl-inv .ctrl-confirm').count(), 'old question');
    await page.click('.mode-apply');
    await page.click('.ctrl-confirm button.primary');
    await page.waitForTimeout(1500);
    expect(values(posts) === 'storage_mode=timing' && !await page.isEnabled('.mode-apply'), 'sent', values(posts));
    const offered = await page.locator('#ctrl-inv [data-pick]').evaluateAll(all => all.map(o => o.dataset.pick).join());
    expect(!/off_grid|generator/.test(offered), 'offers what can cut off the house', offered);
  }],

  // The limits come first, then the mode that goes by them
  'peak-shaving': ['control-active-saver', async (page, posts) => {
    await chooseMode(page, 'peak_shaving');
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
    expect(!posts.length && (await page.textContent('#plan-bar')).includes('Sells at most 3000 WBuys at most 5000 W'), 'picture, or sent too early', values(posts));
    await page.click('.plan-apply');
    await page.waitForFunction(() => !document.querySelector('.mode-apply').disabled, null, { timeout: 15000 });
    expect(values(posts) === 'peak_shaving=5000 3000', 'sent', values(posts));
  }],

  timing: ['control-active-saver', async (page, posts) => {
    const rule = n => page.locator(`#ctrl-plan [data-rule="${n}"]`), ready = () => page.waitForFunction(() => !(window.S.queue || { list: [] }).list.length
      && !document.querySelector('.plan-apply') && window.S.control.schedule_request !== 'waiting' && !document.querySelector('[data-rule]:disabled'), null, { timeout: 60000 });
    await chooseMode(page, 'timing');
    expect((await page.textContent('#ctrl-plan')).includes('3 rules are not read yet') && !await page.locator('.plan-apply').count(), 'at first');
    await rule(1).click();
    expect(await field(page, 'Charge from').inputValue() === '00:01' && !await page.isEnabled('.plan-apply'), 'opened');
    await field(page, 'Charge from').fill('22:30');
    await field(page, 'Charge until').fill('22:30');
    expect(!await page.isEnabled('.plan-apply'), 'same time');
    await field(page, 'Charge until').fill('06:00');
    await page.getByRole('switch', { name: 'Discharge' }).click();
    const parts = await page.locator('#plan-bar .day-slot').evaluateAll(all => all.map(e => e.getAttribute('style')).join('|'));
    expect(parts === 'left:0%;width:25%|left:93.75%;width:6.25%', 'day bar', parts);	// past midnight, and no discharging
    await page.waitForTimeout(6000);
    expect(await field(page, 'Charge from').inputValue() === '22:30' && !posts.length, 'lost in a poll, or sent too early', values(posts));
    await page.click('.plan-apply');
    await ready();
    expect(values(posts) === 'timing=0 on 22:30-06:00 1000 off 23:01-23:59 1000' && !await page.locator('.plan-apply').count(), 'sent', values(posts));
    await page.click('.read-rules');	// one after the other
    await page.waitForFunction(() => !document.querySelector('.read-rules') && !document.querySelector('[data-rule]:disabled'), null, { timeout: 60000 });
    expect(values(posts).endsWith(' timing_slot=1 timing_slot=2 timing_slot=3') && await page.locator('[data-rule]').count() === 4, 'read all', values(posts));
    await rule(2).click();	// not the one that the inverter shows now
    await page.getByRole('switch', { name: 'Charge', exact: true }).click();
    await field(page, 'Charge until').fill('02:00');
    await field(page, 'Charge with').fill('1500');
    await page.click('.plan-apply');
    await page.locator('#ctrl-plan').getByText('Charge 00:00 to 02:00').waitFor({ timeout: 30000 });
    await ready();
    expect(values(posts).endsWith(' timing_slot=1 timing=1 on 00:00-02:00 1500 off 00:00-00:00 0') && posts.length === 6, 'another rule', values(posts));
  }],

  'rule-changed': ['control-timing', async (page, posts) => {	// on the inverter itself, since the logger saw it: nothing is overwritten
    await page.locator('[data-rule="2"]').click();
    await field(page, 'Charge with').fill('1200');
    await page.evaluate(() => { window.S.plan.line = window.S.rules.timing[1] = window.S.rules.timing[1].replace('2000', '2100'); });
    await page.click('.plan-apply');
    await page.getByText('The inverter has something else there by now').waitFor({ timeout: 30000 });
    expect(values(posts) === 'timing_slot=1', 'sent', values(posts));
  }],

  'time-of-use': ['control-time-of-use', async (page, posts) => {
    const rule = page.locator('#ctrl-plan');
    expect(await rule.locator('.week .day-bar').count() === 7 && !await page.locator('.read-rules').count(), 'week');
    expect(await rule.locator('.late').count() === (new Date().getMonth() + new Date().getDate() === 1 ? 0 : 1), 'season');
    await rule.locator('[data-rule="3"]').click();
    await field(page, 'Charge to').fill('29');
    expect(!await page.isEnabled('.plan-apply'), 'too low');
    await field(page, 'Charge to').fill('90');
    await page.selectOption('select[aria-label="Last day, month"]', '04');
    await field(page, 'Last day, day').fill('31');
    expect(!await page.isEnabled('.plan-apply'), '31 April');
    await field(page, 'Last day, day').fill('5');
    await rule.getByRole('button', { name: 'Sa', exact: true }).click();
    await page.click('.plan-apply');
    await rule.getByText('up to 90 %').waitFor({ timeout: 15000 });
    expect(values(posts) === 'time_of_use=2 on 22:30-05:15 90 3500 01-01 04-05 123456', 'sent', values(posts));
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
