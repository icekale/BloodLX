#!/usr/bin/env node
// Local Chromium host for the official bdms security page. Uses only Node built-ins and
// Chrome DevTools Protocol; does not vendor any official security JS into BloodLX.
import http from 'node:http'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawn } from 'node:child_process'
import { fileURLToPath } from 'node:url'

const HERE = path.resolve(path.dirname(fileURLToPath(import.meta.url)))
const argv = process.argv.slice(2)
function argValue(flag) {
  const i = argv.indexOf(flag)
  return i >= 0 && i + 1 < argv.length ? argv[i + 1] : ''
}
const PORT = Number(argValue('--port') || process.env.PORT || 8799)
const TOKEN = (argValue('--token') || process.env.QISHUI_SIGNER_TOKEN || '').trim()
const SECURITY_DIR = path.resolve(argValue('--security-dir') || process.env.QISHUI_SECURITY_DIR || '/nonexistent-qishui-security')
const SESSION_IDLE_MS = Number(process.env.QISHUI_SESSION_IDLE_MS || 5 * 60 * 1000)
const UA = process.env.QISHUI_BROWSER_UA || 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) SodaMusic/3.2.1 Chrome/136.0.7103.59 Electron/36.4.0 Safari/537.36'
const ASSETS = new Set(['security_host.html', 'sdk-glue.js', 'bdms.js', 'react.js', 'react-dom.js'])
const TARGET_HOSTS = new Set(['api.qishui.com', 'bff-pc.qishui.com', 'auth.zijieapi.com'])

if (!SECURITY_DIR.startsWith('/') || SECURITY_DIR.startsWith(HERE + path.sep) || SECURITY_DIR === HERE) {
  console.error('QISHUI_SECURITY_DIR must be an external runtime directory, never inside tools/qishui-signer')
  process.exit(2)
}
if (typeof WebSocket !== 'function') {
  console.error('Node 22+ with global WebSocket is required')
  process.exit(2)
}

const sleep = ms => new Promise(r => setTimeout(r, ms))

function findChromium() {
  const explicit = argValue('--chrome') || process.env.QISHUI_CHROMIUM_PATH || process.env.CHROMIUM_PATH || ''
  const candidates = [
    explicit,
    process.platform === 'darwin' && '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
    process.platform === 'darwin' && '/Applications/Chromium.app/Contents/MacOS/Chromium',
    process.platform === 'darwin' && '/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge',
    process.platform === 'darwin' && '/Applications/Brave Browser.app/Contents/MacOS/Brave Browser',
    process.platform === 'win32' && process.env.PROGRAMFILES && path.join(process.env.PROGRAMFILES, 'Google', 'Chrome', 'Application', 'chrome.exe'),
    process.platform === 'win32' && process.env['PROGRAMFILES(X86)'] && path.join(process.env['PROGRAMFILES(X86)'], 'Microsoft', 'Edge', 'Application', 'msedge.exe'),
    process.platform === 'win32' && process.env.LOCALAPPDATA && path.join(process.env.LOCALAPPDATA, 'Google', 'Chrome', 'Application', 'chrome.exe'),
    'chromium', 'chromium-browser', 'google-chrome', 'google-chrome-stable',
  ].filter(Boolean)
  for (const c of candidates) {
    if (path.isAbsolute(c) && fs.existsSync(c)) return c
    if (!path.isAbsolute(c)) {
      for (const dir of String(process.env.PATH || '').split(path.delimiter)) {
        const p = path.join(dir, process.platform === 'win32' ? c + '.exe' : c)
        if (fs.existsSync(p)) return p
      }
    }
  }
  throw new Error('找不到本地 Chromium/Chrome；设置 QISHUI_CHROMIUM_PATH 或 --chrome')
}

function insideExternalSecurityDir() {
  const files = [...ASSETS]
  for (const f of files) {
    const p = path.join(SECURITY_DIR, f)
    if (!fs.existsSync(p)) throw new Error(`缺少外部官方安全组件文件: ${p}（由用户自行提供，不随 BloodLX 分发）`)
    const st = fs.statSync(p)
    if (!st.isFile() || st.size <= 0 || st.size > 20 * 1024 * 1024) throw new Error(`无效安全组件文件: ${f}`)
  }
}

class CDP {
  constructor(url) {
    this.url = url
    this.next = 1
    this.pending = new Map()
    this.closed = false
  }
  async open() {
    this.ws = new WebSocket(this.url)
    this.ws.addEventListener('message', ev => {
      let msg
      try { msg = JSON.parse(String(ev.data)) } catch { return }
      if (msg.id && this.pending.has(msg.id)) {
        const { resolve, reject, timer } = this.pending.get(msg.id)
        this.pending.delete(msg.id)
        clearTimeout(timer)
        if (msg.error) reject(new Error(`${msg.error.code}: ${msg.error.message}`))
        else resolve(msg.result || {})
      }
    })
    this.ws.addEventListener('close', () => {
      this.closed = true
      for (const [, p] of this.pending) {
        clearTimeout(p.timer)
        p.reject(new Error('Chromium CDP connection closed'))
      }
      this.pending.clear()
    })
    await new Promise((resolve, reject) => {
      const timer = setTimeout(() => reject(new Error('CDP WebSocket timeout')), 10000)
      this.ws.addEventListener('open', () => { clearTimeout(timer); resolve() }, { once: true })
      this.ws.addEventListener('error', () => { clearTimeout(timer); reject(new Error('CDP WebSocket error')) }, { once: true })
    })
    return this
  }
  send(method, params = {}, sessionId) {
    if (this.closed) return Promise.reject(new Error('CDP connection is closed'))
    const id = this.next++
    const payload = { id, method, params }
    if (sessionId) payload.sessionId = sessionId
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id)
        reject(new Error(`CDP timeout: ${method}`))
      }, 200000)
      this.pending.set(id, { resolve, reject, timer })
      this.ws.send(JSON.stringify(payload))
    })
  }
  close() { try { this.ws?.close() } catch {} }
}

let chromeProcess = null
let profileDir = ''
let cdpPromise = null
const sessions = new Map()
let starting = null

async function getCDP() {
  if (cdpPromise) {
    const c = await cdpPromise
    if (!c.closed && chromeProcess && chromeProcess.exitCode === null) return c
  }
  if (starting) return starting
  starting = (async () => {
    insideExternalSecurityDir()
    const exe = findChromium()
    profileDir = fs.mkdtempSync(path.join(os.tmpdir(), 'bloodlx-qishui-'))
    const flags = [
      `--remote-debugging-port=0`,
      `--user-data-dir=${profileDir}`,
      '--no-first-run', '--no-default-browser-check', '--disable-dev-shm-usage',
      '--disable-background-networking', '--disable-background-timer-throttling',
      '--disable-renderer-backgrounding', '--disable-backgrounding-occluded-windows',
      '--disable-sync', '--disable-extensions', '--disable-default-apps', '--disable-component-update',
      '--disable-features=IsolateOrigins,site-per-process,BlockThirdPartyCookies,ThirdPartyStoragePartitioning',
      '--disable-third-party-cookies', '--disable-web-security', '--no-sandbox', '--disable-setuid-sandbox',
    ]
    if (process.env.QISHUI_HEADLESS !== '0') flags.push('--headless=new')
    flags.push('about:blank')
    chromeProcess = spawn(exe, flags, { stdio: ['ignore', 'ignore', 'pipe'] })
    let stderr = ''
    chromeProcess.stderr.on('data', b => { stderr = (stderr + b.toString('utf8')).slice(-16000) })
    const portFile = path.join(profileDir, 'DevToolsActivePort')
    const deadline = Date.now() + 25000
    while (Date.now() < deadline) {
      if (chromeProcess.exitCode !== null) throw new Error(`Chromium exited (${chromeProcess.exitCode}): ${stderr.slice(-800)}`)
      if (fs.existsSync(portFile)) {
        const lines = fs.readFileSync(portFile, 'utf8').trim().split(/\r?\n/)
        const port = Number(lines[0])
        if (port > 0) {
          const info = await fetch(`http://127.0.0.1:${port}/json/version`).then(r => r.json())
          const c = await new CDP(info.webSocketDebuggerUrl).open()
          cdpPromise = Promise.resolve(c)
          return c
        }
      }
      await sleep(100)
    }
    throw new Error(`Chromium DevTools did not start: ${stderr.slice(-800)}`)
  })().catch(e => { starting = null; throw e })
  return starting
}

async function evaluate(sessionId, expression) {
  const cdp = await getCDP()
  const r = await cdp.send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true }, sessionId)
  if (r.exceptionDetails) {
    const e = r.exceptionDetails.exception
    throw new Error(e?.description || e?.value || r.exceptionDetails.text || 'Runtime.evaluate failed')
  }
  return r.result?.value
}

async function createSession(key) {
  const cdp = await getCDP()
  const { browserContextId } = await cdp.send('Target.createBrowserContext', { disposeOnDetach: true })
  let targetId = ''
  try {
    const t = await cdp.send('Target.createTarget', { url: 'about:blank', browserContextId, width: 1000, height: 760 })
    targetId = t.targetId
    const { sessionId } = await cdp.send('Target.attachToTarget', { targetId, flatten: true })
    await cdp.send('Page.enable', {}, sessionId)
    await cdp.send('Runtime.enable', {}, sessionId)
    await cdp.send('Network.enable', {}, sessionId)
    await cdp.send('Network.setUserAgentOverride', { userAgent: UA }, sessionId)
    await cdp.send('Page.navigate', { url: `http://127.0.0.1:${PORT}/security_host.html` }, sessionId)
    const deadline = Date.now() + 35000
    while (Date.now() < deadline) {
      const ready = await evaluate(sessionId, `({ bdms: typeof window.bdms, req: typeof window.__qishuiRequest, ready: document.readyState })`).catch(() => null)
      if (ready && (ready.bdms === 'object' || ready.bdms === 'function') && ready.req === 'function') {
        const entry = { browserContextId, targetId, sessionId, lastUsed: Date.now(), ready: true }
        sessions.set(key, entry)
        return entry
      }
      await sleep(200)
    }
    throw new Error('官方 bdms 在本地 Chromium 中初始化超时')
  } catch (e) {
    if (browserContextId) await cdp.send('Target.disposeBrowserContext', { browserContextId }).catch(() => {})
    throw e
  }
}

async function getSession(key) {
  const id = String(key || 'default')
  const cur = sessions.get(id)
  if (cur && cur.ready) {
    cur.lastUsed = Date.now()
    return cur
  }
  if (cur?.promise) return cur.promise
  const promise = createSession(id).finally(() => {
    const latest = sessions.get(id)
    if (latest && latest.promise === promise) delete latest.promise
  })
  sessions.set(id, { promise, lastUsed: Date.now(), ready: false })
  return promise
}

async function closeSession(key) {
  const id = String(key || '')
  const entry = sessions.get(id)
  sessions.delete(id)
  if (!entry) return false
  const resolved = entry.ready ? entry : await entry.promise.catch(() => null)
  if (resolved && cdpPromise) {
    const cdp = await cdpPromise
    await cdp.send('Target.disposeBrowserContext', { browserContextId: resolved.browserContextId }).catch(() => {})
  }
  return true
}

function safeTarget(raw) {
  if (typeof raw !== 'string' || raw.includes('\\')) throw new Error('invalid request URL')
  const u = new URL(raw)
  if (u.protocol !== 'https:' || u.username || u.password || !TARGET_HOSTS.has(u.hostname)) {
    throw new Error(`refused target URL (allowed HTTPS hosts: ${[...TARGET_HOSTS].join(', ')})`)
  }
  return u
}

function cookieObjects(payload) {
  const out = []
  if (Array.isArray(payload.cookies)) {
    for (const c of payload.cookies) {
      if (!c) continue
      if (typeof c === 'string') {
        const eq = c.indexOf('=')
        if (eq > 0) out.push({ name: c.slice(0, eq).trim(), value: c.slice(eq + 1).trim(), domain: '.qishui.com', path: '/', secure: true })
      } else if (c.name && c.value !== undefined && c.value !== '') {
        out.push({ name: String(c.name), value: String(c.value), domain: String(c.domain || '.qishui.com'), path: String(c.path || '/'), secure: true })
      }
    }
  }
  for (const [name, value] of Object.entries(payload.headers || {})) {
    if (/^cookie$/i.test(name) && typeof value === 'string') {
      for (const part of value.split(';')) {
        const eq = part.indexOf('=')
        if (eq > 0) out.push({ name: part.slice(0, eq).trim(), value: part.slice(eq + 1).trim(), domain: '.qishui.com', path: '/', secure: true })
      }
    }
  }
  return out
}

async function doRequest(payload) {
  const u = safeTarget(String(payload.url || ''))
  const method = String(payload.method || 'GET').toUpperCase()
  if (!['GET', 'POST'].includes(method)) throw new Error('only GET/POST supported')
  const s = await getSession(payload.sessionKey)
  const cdp = await getCDP()
  const cookies = cookieObjects(payload)
  if (cookies.length) await cdp.send('Storage.setCookies', { cookies, browserContextId: s.browserContextId })
  if (payload.msToken) {
    await evaluate(s.sessionId, `(() => { const t=${JSON.stringify(String(payload.msToken))}; localStorage.setItem('xmst', t); localStorage.setItem('xmsty', t); return true; })()`)
  }
  const headers = {}
  for (const [k, v] of Object.entries(payload.headers || {})) {
    if (!/^cookie$/i.test(k)) headers[k] = String(v)
  }
  const spec = { method, url: u.toString(), headers, body: payload.body ?? null, timeout: Number(payload.timeout || 180000) }
  const result = await evaluate(s.sessionId, `(async () => window.__qishuiRequest(${JSON.stringify(spec)}))()`)
  if (!result || typeof result !== 'object') throw new Error('签名页没有返回响应对象')
  const status = Number(result.status || 0)
  const responseURL = String(result.responseURL || u.toString())
  // A Passport request without the 44-char a_bogus is an unsigned request; fail visibly.
  const ab = new URL(responseURL).searchParams.get('a_bogus') || ''
  if (u.pathname.startsWith('/passport/') && process.env.QISHUI_ALLOW_UNSIGNED !== '1' && ab.length !== 44) {
    throw new Error(`汽水安全签名生成失败：a_bogus 缺失或长度不符（${ab.length} 字符，HTTP ${status}）`)
  }
  const all = await cdp.send('Storage.getCookies', { browserContextId: s.browserContextId })
  s.lastUsed = Date.now()
  return {
    ok: true, status, body: String(result.body ?? ''), responseURL,
    headers: String(result.headers ?? ''), cookies: Array.isArray(all.cookies) ? all.cookies : [],
  }
}

function readBody(req, max = 4 * 1024 * 1024) {
  return new Promise((resolve, reject) => {
    const chunks = []
    let n = 0
    req.on('data', c => {
      n += c.length
      if (n > max) { reject(new Error('request body too large')); req.destroy(); return }
      chunks.push(c)
    })
    req.on('end', () => resolve(Buffer.concat(chunks).toString('utf8')))
    req.on('error', reject)
  })
}

function sendJson(res, status, payload) {
  const body = JSON.stringify(payload)
  res.writeHead(status, { 'content-type': 'application/json; charset=utf-8', 'cache-control': 'no-store' })
  res.end(body)
}

const server = http.createServer(async (req, res) => {
  try {
    const u = new URL(req.url || '/', `http://127.0.0.1:${PORT}`)
    if (u.pathname === '/health') { res.writeHead(200); res.end('ok'); return }
    if (TOKEN && req.headers.authorization !== `Bearer ${TOKEN}`) { sendJson(res, 401, { ok: false, error: 'unauthorized' }); return }
    if (req.method === 'POST' && u.pathname === '/request') {
      const payload = JSON.parse((await readBody(req)) || '{}')
      if (String(payload.op || '').toLowerCase() === 'close') {
        const closed = await closeSession(String(payload.sessionKey || ''))
        sendJson(res, 200, { ok: true, closed, cookies: [] })
        return
      }
      try {
        sendJson(res, 200, await doRequest(payload))
      } catch (e) {
        sendJson(res, 502, { ok: false, error: String(e && e.message ? e.message : e), cookies: [] })
      }
      return
    }
    if (req.method === 'POST' && u.pathname === '/close') {
      const payload = JSON.parse((await readBody(req)) || '{}')
      sendJson(res, 200, { ok: true, closed: await closeSession(String(payload.sessionKey || '')) })
      return
    }
    if (u.pathname === '/sessions') {
      sendJson(res, 200, { ok: true, sessions: [...sessions].filter(([k]) => k).map(([key, s]) => ({ key, ready: Boolean(s.ready), idleMs: Date.now() - (s.lastUsed || Date.now()) })) })
      return
    }
    if (u.pathname === '/admin/qr/qishui/verify/status' || u.pathname.startsWith('/admin/qr/qishui/verify')) {
      sendJson(res, 501, { ok: false, error: '第二验证窗口请在浏览器安全配置中完成；当前请求桥未启用二次验证页资产' })
      return
    }
    let name = path.basename(u.pathname || '/')
    if (!name || name === '/') name = 'security_host.html'
    if (!ASSETS.has(name)) { res.writeHead(404); res.end('not found'); return }
    const file = path.join(SECURITY_DIR, name)
    if (!fs.existsSync(file) || path.dirname(fs.realpathSync(file)) !== fs.realpathSync(SECURITY_DIR)) { res.writeHead(404); res.end('not found'); return }
    res.writeHead(200, { 'content-type': name.endsWith('.html') ? 'text/html; charset=utf-8' : 'application/javascript; charset=utf-8', 'cache-control': 'no-store' })
    fs.createReadStream(file).pipe(res)
  } catch (e) {
    sendJson(res, 400, { ok: false, error: String(e && e.message ? e.message : e) })
  }
})

const cleanupTimer = setInterval(() => {
  const now = Date.now()
  for (const [k, s] of [...sessions]) if (s.ready && now - s.lastUsed >= SESSION_IDLE_MS) closeSession(k).catch(() => {})
}, 60000)
cleanupTimer.unref?.()

let stopping = false
async function shutdown() {
  if (stopping) return
  stopping = true
  clearInterval(cleanupTimer)
  try { if (cdpPromise) (await cdpPromise).close() } catch {}
  if (chromeProcess && chromeProcess.exitCode === null) chromeProcess.kill('SIGKILL')
  server.close(() => {
    if (profileDir && profileDir.startsWith(os.tmpdir())) {
      try { fs.rmSync(profileDir, { recursive: true, force: true }) } catch {}
    }
    process.exit(0)
  })
  setTimeout(() => process.exit(0), 3000).unref()
}
process.on('SIGINT', shutdown)
process.on('SIGTERM', shutdown)

server.listen(PORT, '127.0.0.1', () => {
  // Never print tokens/cookies or security dir contents.
  console.log(`qishui local Chromium signer on http://127.0.0.1:${PORT} (external security runtime configured: ${SECURITY_DIR !== '/nonexistent-qishui-security'})`)
})
