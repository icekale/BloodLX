#!/usr/bin/env node
// Small HTTP wrapper around mssdk-bridge.mjs for HttpSignature deployments.
import http from 'node:http'
import path from 'node:path'
import { spawn } from 'node:child_process'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const PORT = Number(process.env.PORT || 8899)
const BIND = process.env.BIND || '127.0.0.1'
const TOKEN = (process.env.QISHUI_SIGNER_TOKEN || '').trim()
const BRIDGE = process.env.QISHUI_BRIDGE_PATH || path.join(HERE, 'mssdk-bridge.mjs')
const TIMEOUT_MS = Number(process.env.QISHUI_SIGNER_TIMEOUT_MS || 8000)
const MAX_BODY = 1024 * 1024
if (!new Set(['127.0.0.1', 'localhost', '::1']).has(BIND) && !TOKEN) {
  console.error('refusing non-loopback BIND without QISHUI_SIGNER_TOKEN')
  process.exit(2)
}

function bridgeSign(payload) {
  return new Promise((resolve, reject) => {
    const child = spawn(process.execPath, [BRIDGE], { shell: false, windowsHide: true, stdio: ['pipe', 'pipe', 'pipe'] })
    const chunks = []
    const errs = []
    let n = 0
    let done = false
    const finish = fn => { if (!done) { done = true; clearTimeout(timer); fn() } }
    const timer = setTimeout(() => {
      child.kill('SIGKILL')
      finish(() => reject(new Error('bridge timed out')))
    }, TIMEOUT_MS)
    child.stdout.on('data', c => { n += c.length; if (n <= 4 * MAX_BODY) chunks.push(c) })
    child.stderr.on('data', c => { if (Buffer.concat(errs).length < 8192) errs.push(c) })
    child.on('error', e => finish(() => reject(e)))
    child.on('close', code => finish(() => {
      const raw = Buffer.concat(chunks).toString('utf8')
      if (code !== 0) return reject(new Error(`bridge exit ${code}: ${Buffer.concat(errs).toString('utf8').slice(0, 400)}`))
      try { resolve(JSON.parse(raw || '{}')) } catch { reject(new Error('bridge output is not JSON')) }
    }))
    child.stdin.on('error', () => {})
    child.stdin.end(JSON.stringify(payload))
  })
}

const server = http.createServer(async (req, res) => {
  const u = new URL(req.url || '/', `http://${BIND}:${PORT}`)
  const send = (status, obj, headers = {}) => {
    res.writeHead(status, { 'content-type': 'application/json; charset=utf-8', 'cache-control': 'no-store', ...headers })
    res.end(JSON.stringify(obj))
  }
  if (u.pathname === '/healthz') { send(200, { ok: true }); return }
  if (u.pathname !== '/sign' || req.method !== 'POST') { send(404, { ok: false, error: 'not found', code: 'NOT_FOUND' }); return }
  if (TOKEN && req.headers.authorization !== `Bearer ${TOKEN}`) { send(401, { ok: false, error: 'unauthorized', code: 'UNAUTHORIZED' }); return }
  let raw = ''
  try {
    for await (const c of req) {
      raw += c.toString('utf8')
      if (Buffer.byteLength(raw) > MAX_BODY) { send(413, { ok: false, error: 'body too large', code: 'INVALID_REQUEST' }); return }
    }
    const payload = JSON.parse(raw || '{}')
    if (!payload.url) { send(400, { ok: false, error: 'url is required', code: 'INVALID_REQUEST' }); return }
    const result = await bridgeSign(payload)
    send(200, { ok: true, ...result })
  } catch (e) {
    const msg = String(e && e.message ? e.message : e).slice(0, 500)
    const code = msg.includes('timed out') ? 'BUSY' : 'SIGN_ERROR'
    send(code === 'BUSY' ? 503 : 500, { ok: false, error: msg, code, ...(code === 'BUSY' ? { retry_after_seconds: 1 } : {}) }, code === 'BUSY' ? { 'retry-after': '1' } : {})
  }
})
server.listen(PORT, BIND, () => {
  console.log(`mssdk HTTP signer listening on http://${BIND}:${PORT}/sign`)
})
