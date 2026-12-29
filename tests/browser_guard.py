#!/usr/bin/env python3
"""The guard of the logger's web pages against real browsers: Chromium, Firefox and WebKit, without a network.

  python3 tests/browser_guard.py

Not part of the unit tests: needs Docker with the images lsw3-tester (compiler) and lsw3-webshots (Playwright). A small web
server stands in for the logger. It lets the logger's own code (lsw3_guard.c) judge every request, and answers with the
headers of our build. Other names on the same machine play the other websites.
"""
import ctypes
import json
import socketserver
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LOGGER, EVIL = 8080, 8081

FORMS = """<!DOCTYPE html><title>page</title>
<form id=wifi action="/cfg_wifi_set"><input name=ssid value=x><input type=submit></form>
<form id=channel action="index"><input name=set value=1></form>
<form id=model method=post><button id=choose formaction="/inverter_all?use=auto">x</button></form>
<form id=app action="/app" target=_blank><input type=submit></form>
<a id=cfg href="cfg">Config</a>
<script>history.replaceState(null, "", window.location.pathname.slice(1))</script>"""    # as OpenBeken's own pages do
WEB_APP = "fetch('http://' + location.host + '/api/cmnd', {method: 'POST', body: 'webapp'})"


def head(request):
    lines = request.split(b"\r\n\r\n")[0].decode("latin1").split("\r\n")
    return lines[0].split(" ")[:2], {l.split(":", 1)[0].lower(): l.split(":", 1)[1].strip() for l in lines[1:]}


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = daemon_threads = True


class Logger(socketserver.BaseRequestHandler):
    judge, seen = None, []

    def handle(self):
        request = self.request.recv(2046)
        while b"\r\n\r\n" not in request:
            part = self.request.recv(2046)
            if not part:
                return
            request += part
        (method, target), headers = head(request)
        if target == "/__seen":     # for the test itself
            answer, self.seen[:] = json.dumps(self.seen).encode(), []
            self.request.sendall(b"HTTP/1.1 200 OK\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n" + answer)
            return
        allowed = self.judge(request, len(request), False) == 0
        self.seen.append([method, target, allowed, headers.get("origin"), headers.get("referer")])
        body = FORMS + ("<script src='http://webapp.example:%d/startup.js'></script>" % EVIL if target.startswith("/app") else "")
        self.request.sendall((f"HTTP/1.1 {'200 OK' if allowed else '403 Forbidden'}\r\nContent-type: text/html\r\n"
                              f"X-Frame-Options: SAMEORIGIN\r\nConnection: close\r\n\r\n{body if allowed else 'Blocked'}").encode())


class Evil(socketserver.BaseRequestHandler):
    def handle(self):
        (_, target), _ = head(self.request.recv(8192))
        script = target == "/startup.js"
        policy = "Referrer-Policy: no-referrer\r\n" if "quiet" in target else "Referrer-Policy: unsafe-url\r\n" if "loud" in target else ""
        self.request.sendall((f"HTTP/1.1 200 OK\r\nContent-Type: {'text/javascript' if script else 'text/html'}\r\n{policy}"
                              f"Connection: close\r\n\r\n{WEB_APP if script else '<!DOCTYPE html><title>evil</title><p>evil'}").encode())


PLAYWRIGHT = r"""
const playwright = require('playwright');
const [LOGGER, EVIL] = [process.argv[2], process.argv[3]].map(Number);
const logger = 'http://logger.lan:' + LOGGER, evil = 'http://evil.example:' + EVIL;
let failures = 0;
const check = (good, text) => { if(!good) { failures++; console.log('FAIL ' + text); } };
const wait = time => new Promise(done => setTimeout(done, time));

// Everything a page can do to send something to another address. Each gets a target of its own.
const attacks = {
	image: url => { new Image().src = url; },
	script: url => { const s = document.createElement('script'); s.src = url; document.body.append(s); },
	style: url => { const l = document.createElement('link'); l.rel = 'stylesheet'; l.href = url; document.head.append(l); },
	formGet: url => { const f = document.createElement('form'); f.target = 'other'; f.action = url; const i = document.createElement('input');
		i.name = 'cmd'; i.value = 'reboot'; f.append(i); document.body.append(f); f.submit(); },
	formPost: url => { const f = document.createElement('form'); f.target = 'other2'; f.method = 'post'; f.action = url; document.body.append(f); f.submit(); },
	fetchNoCors: url => { fetch(url, { mode: 'no-cors' }).catch(() => {}); },
	fetchNoCorsPost: url => { fetch(url, { mode: 'no-cors', method: 'POST', body: 'x' }).catch(() => {}); },
	fetchNoReferrer: url => { fetch(url, { mode: 'no-cors', method: 'POST', body: 'x', referrerPolicy: 'no-referrer' }).catch(() => {}); },
	fetchCors: url => { fetch(url).catch(() => {}); },
	fetchCorsPost: url => { fetch(url, { method: 'POST', body: 'x' }).catch(() => {}); },
	fetchOtherAgent: url => { fetch(url, { method: 'POST', body: 'x', headers: { 'User-Agent': 'curl/8' } }).catch(() => {}); },
	fetchAgentNoCors: url => { fetch(url, { mode: 'no-cors', headers: { 'User-Agent': 'curl/8' } }).catch(() => {}); },
	fetchHeader: url => { fetch(url, { method: 'POST', body: 'x', headers: { 'X-Requested-With': 'solar' } }).catch(() => {}); },
	fetchFalseOrigin: url => { fetch(url, { mode: 'no-cors', method: 'POST', headers: { Origin: 'http://logger.lan', Referer: 'http://logger.lan/' } }).catch(() => {}); },
	beacon: url => { navigator.sendBeacon(url, 'x'); },
	frame: url => { const f = document.createElement('iframe'); f.src = url; document.body.append(f); },
	sandboxedFrame: url => { const f = document.createElement('iframe'); f.sandbox = 'allow-scripts allow-forms';
		f.srcdoc = '<form method=post action="' + url + '"></form><script>document.forms[0].submit()</' + 'script>'; document.body.append(f); },
	open: url => { window.open(url); },
	openNoReferrer: url => { window.open(url, '_blank', 'noreferrer'); },
	link: url => { const a = document.createElement('a'); a.href = url; a.target = '_blank'; document.body.append(a); a.click(); },
};

async function seen(page) { return JSON.parse(await (await page.request.get(logger + '/__seen')).text()); }

async function foreign(context, name) {
	for(const start of [evil + '/', evil + '/quiet', evil + '/loud', 'http://rebind.example:' + LOGGER + '/']) {
		const rebind = start.includes('rebind'), target = rebind ? 'http://rebind.example:' + LOGGER : logger;
		const page = await context.newPage();
		await page.goto(start);
		if(rebind)	// the logger itself refuses the page, so nothing could run there; try it all the same
			check((await page.content()).includes('Blocked'), name + ' page by another name is shown');
		await seen(page);
		for(const [attack, run] of Object.entries(attacks)) {
			const url = target + '/cmd_tool?cmd=' + attack;
			await page.evaluate('(' + run.toString() + ')(' + JSON.stringify(url) + ')').catch(e => check(false, name + ' ' + attack + ' ' + e));
			let requests = [];
			for(let i = 0; i < 20 && !requests.length; i++) { await wait(50); requests = await seen(page); }
			requests = requests.filter(r => r[1] !== '/favicon.ico');
			check(requests.length, name + ' ' + start + ' ' + attack + ': nothing arrived, so nothing was tested');
			for(const r of requests)
				check(!r[2], name + ' ' + start + ' ' + attack + ' was allowed: ' + JSON.stringify(r));
		}
		await page.close();
		for(const other of context.pages()) await other.close();
	}
	// Harmless pages may be opened, but not framed or read
	const page = await context.newPage();
	await page.goto(evil + '/');
	const read = await page.evaluate(url => fetch(url).then(r => r.text()).catch(() => 'no'), logger + '/cfg_mqtt');
	check(read === 'no', name + ' read a page: ' + read);
	await page.evaluate(url => { const f = document.createElement('iframe'); f.src = url; document.body.append(f); }, logger + '/index');
	await wait(700);
	const shown = await Promise.all(page.frames().slice(1).map(f => f.content().catch(() => '')));
	check(page.frames().length === 2 && !shown.some(text => text.includes('cfg_wifi_set')), name + ' showed our page in a frame');
	const [opened] = await Promise.all([context.waitForEvent('page'), page.evaluate(url => { window.open(url); }, logger + '/')]);
	await opened.waitForLoadState();
	check((await opened.title()) === 'page', name + ' link to the first page');
	for(const other of context.pages()) await other.close();
}

async function own(context, name, base) {
	const page = await context.newPage();
	let requests = [];
	const step = async (what, run, expected) => {
		await seen(page);
		await run();
		// At least 400 ms, so that a request that should not come is seen too; longer while an expected one is missing,
		// because a new window can take seconds on a busy computer
		requests = [];
		const missing = () => expected.some(target => !requests.some(r => r[0] + ' ' + r[1] === target));
		for(let i = 0; i < 25 && (!i || missing()); i++) {
			await wait(400);
			requests.push(...(await seen(page)).filter(r => r[1] !== '/favicon.ico'));
		}
		for(const target of expected)
			check(requests.some(r => r[0] + ' ' + r[1] === target && r[2]), name + ' ' + base + ' ' + what + ' ' + target + ': ' + JSON.stringify(requests));
		check(requests.every(r => r[2]), name + ' ' + base + ' ' + what + ' refused: ' + JSON.stringify(requests));
	};
	const start = () => page.goto(base + '/index');
	await step('typed', start, ['GET /index']);
	await step('reload', () => page.reload(), ['GET /index']);
	await step('state refresh', () => page.evaluate(() => { const r = new XMLHttpRequest(); r.open('GET', 'index?state=1', true); r.send(); }), ['GET /index?state=1']);
	await step('synchronous discovery', () => page.evaluate(() => { const r = new XMLHttpRequest(); r.open('GET', '/ha_discovery?prefix=x', false); r.send(); }),
		['GET /ha_discovery?prefix=x']);
	await step('update', () => page.evaluate(() => fetch('/api/ota', { method: 'POST', body: new Blob(['x'.repeat(300000)]) }).then(() => fetch('/index?restart=1')).catch(() => fetch('/index?restart=1'))),
		['POST /api/ota', 'GET /index?restart=1']);
	await step('control', () => page.evaluate(() => fetch('/solar/control?key=control&value=on', { method: 'POST', headers: { 'X-Requested-With': 'solar' }, body: '' }).then(r => r.text())),
		['POST /solar/control?key=control&value=on']);
	await step('details', () => page.evaluate(() => fetch('/solar/details.json?from=5').then(r => r.text())), ['GET /solar/details.json?from=5']);
	await step('clock', () => page.evaluate(() => { location.href = '/pmntp?EPOCH=1&OFFSET=2'; }), ['GET /pmntp?EPOCH=1&OFFSET=2']);
	await page.goto(base + '/index');
	await step('settings with a query', () => page.evaluate(() => { location.href = '/cfg_name?name=x'; }), ['GET /cfg_name?name=x']);
	await step('reload of it', () => page.reload(), []);
	await start();
	await step('form GET', () => page.click('#wifi input[type=submit]'), ['GET /cfg_wifi_set?ssid=x']);
	await start();
	await step('form by script', () => page.evaluate(() => document.getElementById('channel').submit()), ['GET /index?set=1']);
	await start();
	await step('form POST', () => page.click('#choose'), ['POST /inverter_all?use=auto']);
	await start();
	await step('link', () => page.click('#cfg'), ['GET /cfg']);
	await step('back', () => page.goBack(), []);
	await start();
	await step('Web App started from our page', () => page.click('#app input'), ['GET /app?', 'POST /api/cmnd']);
	await page.goto(base + '/app');
	for(const other of context.pages()) await other.close();
}

(async () => {
	for(const name of ['chromium', 'firefox', 'webkit']) {
		const browser = await playwright[name].launch({ args: name === 'chromium' ? ['--no-sandbox'] : [] });
		const context = await browser.newContext();
		await foreign(context, name);
		await own(context, name, logger);
		await own(context, name, 'http://127.0.0.1:' + LOGGER);
		await own(context, name, 'http://logger:' + LOGGER);
		console.log(name + ' ' + browser.version() + ' done');
		await browser.close();
	}
	console.log(failures ? failures + ' checks FAILED' : 'all checks passed');
	process.exit(failures ? 1 : 0);
})();
"""


def inside(library):
    """In the browser image"""
    with open("/etc/hosts", "a") as hosts:
        hosts.write("127.0.0.1 logger logger.lan evil.example webapp.example rebind.example\n")
    judge = ctypes.CDLL(library).LSW3_JudgeRequest
    judge.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_bool]
    Logger.judge = staticmethod(judge)
    for port, handler in ((LOGGER, Logger), (EVIL, Evil)):
        threading.Thread(target=Server(("127.0.0.1", port), handler).serve_forever, daemon=True).start()
    script = Path("/tmp/check.js")
    script.write_text(PLAYWRIGHT)
    root = subprocess.run(["npm", "root", "-g"], capture_output=True, text=True, check=True).stdout.strip()
    return subprocess.run(["node", script, str(LOGGER), str(EVIL)], env={"NODE_PATH": root, "PATH": "/usr/bin:/bin:/usr/local/bin",
                          "HOME": "/root", "PLAYWRIGHT_BROWSERS_PATH": "/ms-playwright"}).returncode


def main():
    if len(sys.argv) > 1:
        return inside(sys.argv[1])
    with tempfile.TemporaryDirectory(dir="/tmp") as folder:
        # WebKit finds no names without a network, so it gets one that leads nowhere
        network = Path(folder).name
        run = ["docker", "run", "--rm", "--network", network, "-v", f"{ROOT}:/r:ro", "-v", f"{folder}:/out"]
        subprocess.run(["docker", "network", "create", "--internal", network], check=True, stdout=subprocess.DEVNULL)
        try:
            return check(run)
        finally:
            subprocess.run(["docker", "network", "rm", network], stdout=subprocess.DEVNULL)


def check(run):
    subprocess.run([*run, "lsw3-tester", "cc", "-std=gnu99", "-O1", "-shared", "-fPIC", "/r/firmware/openbeken/lsw3/lsw3_guard.c",
                    "-o", "/out/guard.so"], check=True)
    return subprocess.run([*run, "lsw3-webshots", "python3", "-B", "/r/tests/browser_guard.py", "/out/guard.so"]).returncode


if __name__ == "__main__":
    sys.exit(main())
