import test from 'node:test'
import assert from 'node:assert/strict'
import { spawn, spawnSync } from 'node:child_process'
import http from 'node:http'
import net from 'node:net'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const DIR = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const sleep = ms => new Promise(r => setTimeout(r, ms))

async function freePort() {
  return new Promise((resolve, reject) => {
    const s = net.createServer()
    s.on('error', reject)
    s.listen(0, '127.0.0.1', () => {
      const p = s.address().port
      s.close(() => resolve(p))
    })
  })
}

async function waitHttp(url, timeoutMs = 8000) {
  const deadline = Date.now() + timeoutMs
  while (Date.now() < deadline) {
    try {
      const r = await fetch(url)
      return r
    } catch {}
    await sleep(60)
  }
  throw new Error(`service did not start: ${url}`)
}

function requestJson(url, body, headers = {}) {
  return new Promise((resolve, reject) => {
    const u = new URL(url)
    const data = Buffer.from(JSON.stringify(body || {}))
    const req = http.request({ hostname: u.hostname, port: u.port, path: u.pathname, method: 'POST', headers: { 'content-type': 'application/json', 'content-length': data.length, ...headers } }, res => {
      const chunks = []
      res.on('data', c => chunks.push(c))
      res.on('end', () => resolve({ status: res.statusCode, body: JSON.parse(Buffer.concat(chunks).toString('utf8')) }))
    })
    req.on('error', reject)
    req.end(data)
  })
}

test('no official non-AGPL security JS is vendored into BloodLX', () => {
  const r = spawnSync(process.execPath, [path.join(DIR, 'check-no-vendored-security.mjs')], { encoding: 'utf8' })
  assert.equal(r.status, 0, r.stderr)
})

test('mssdk signer-service enforces bearer auth and validates requests', async t => {
  const port = await freePort()
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'qishui-bridge-test-'))
  t.after(() => fs.rmSync(tmp, { recursive: true, force: true }))
  const mock = path.join(tmp, 'mock-bridge.mjs')
  fs.writeFileSync(mock, "let s='';for await(const c of process.stdin)s+=c;const j=JSON.parse(s||'{}');process.stdout.write(JSON.stringify({headers:{'X-Helios':'h-'+j.url.length,'X-Medusa':'m'}}))\n")
  const child = spawn(process.execPath, [path.join(DIR, 'signer-service.mjs')], {
    env: { ...process.env, PORT: String(port), BIND: '127.0.0.1', QISHUI_SIGNER_TOKEN: 'secret-token', QISHUI_BRIDGE_PATH: mock },
    stdio: ['ignore', 'pipe', 'pipe'],
  })
  t.after(() => child.kill('SIGKILL'))
  await waitHttp(`http://127.0.0.1:${port}/healthz`)
  const base = `http://127.0.0.1:${port}/sign`
  const noAuth = await requestJson(base, { url: 'https://api.qishui.com/a' })
  assert.equal(noAuth.status, 401)
  assert.equal(noAuth.body.ok, false)
  const noUrl = await requestJson(base, {}, { authorization: 'Bearer secret-token' })
  assert.equal(noUrl.status, 400)
  const ok = await requestJson(base, { url: 'https://api.qishui.com/a', method: 'POST' }, { authorization: 'Bearer secret-token' })
  assert.equal(ok.status, 200)
  assert.equal(ok.body.ok, true)
  assert.ok(ok.body.headers['X-Helios'])
})

test('Chromium signer refuses repo-local security/, requires HTTPS allowlisted hosts, and sign-cli forwards close', async t => {
  // Policy guard: security dir inside the repository is rejected before any Chromium launch.
  const bad = spawnSync(process.execPath, [path.join(DIR, 'signer-server.mjs')], {
    env: { ...process.env, QISHUI_SECURITY_DIR: DIR, PORT: String(await freePort()) },
    encoding: 'utf8',
  })
  assert.notEqual(bad.status, 0)
  assert.match(bad.stderr, /external runtime directory/)

  const port = await freePort()
  const child = spawn(process.execPath, [path.join(DIR, 'signer-server.mjs')], {
    env: { ...process.env, PORT: String(port), QISHUI_SECURITY_DIR: path.join(os.tmpdir(), 'no-security-runtime-here') },
    stdio: ['ignore', 'pipe', 'pipe'],
  })
  t.after(() => child.kill('SIGKILL'))
  const health = await waitHttp(`http://127.0.0.1:${port}/health`)
  assert.equal(await health.text(), 'ok')

  // Unsafe URL is rejected before browser launch, so no Chromium binary is needed for this assertion.
  const unsafe = await requestJson(`http://127.0.0.1:${port}/request`, { sessionKey: 's', method: 'GET', url: 'https://evil.example/passport/web/get_qrcode/' })
  assert.equal(unsafe.status, 502)
  assert.equal(unsafe.body.ok, false)

  // CommandRequester thin client reads stdin to EOF and closes a context via the server.
  const out = await new Promise((resolve, reject) => {
    const cli = spawn(process.execPath, [path.join(DIR, 'sign-cli.mjs')], { env: { ...process.env, QISHUI_SIGNER_URL: `http://127.0.0.1:${port}/request` } })
    const chunks = []
    cli.stdout.on('data', c => chunks.push(c))
    cli.on('error', reject)
    cli.on('close', code => code === 0 ? resolve(Buffer.concat(chunks).toString('utf8')) : reject(new Error(`exit ${code}`)))
    cli.stdin.end(JSON.stringify({ op: 'close', sessionKey: 'qr-test' }))
  })
  assert.deepEqual(JSON.parse(out), { ok: true, closed: true })
})

test('signer-service refuses non-loopback bind without token', () => {
  const r = spawnSync(process.execPath, [path.join(DIR, 'signer-service.mjs')], {
    env: { ...process.env, BIND: '0.0.0.0', QISHUI_SIGNER_TOKEN: '' },
    encoding: 'utf8',
  })
  assert.equal(r.status, 2)
})
