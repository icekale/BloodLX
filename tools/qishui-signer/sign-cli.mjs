#!/usr/bin/env node
// Thin CommandRequester adapter: stdin BrowserRequest JSON -> HTTP signer-server -> stdout JSON.
const rawUrl = process.env.QISHUI_SIGNER_URL || 'http://127.0.0.1:8799/request'
const endpoint = rawUrl.endsWith('/request') ? rawUrl : `${rawUrl.replace(/\/$/, '')}/request`
const closeEndpoint = endpoint.replace(/\/request$/, '/close')
const token = process.env.QISHUI_SIGNER_TOKEN || ''
const headers = { 'content-type': 'application/json', ...(token ? { authorization: `Bearer ${token}` } : {}) }

const chunks = []
for await (const c of process.stdin) chunks.push(c)
try {
  const payload = JSON.parse(Buffer.concat(chunks).toString('utf8') || '{}')
  const closing = String(payload.op || '').toLowerCase() === 'close'
  const res = await fetch(closing ? closeEndpoint : endpoint, {
    method: 'POST', headers,
    body: closing ? JSON.stringify({ sessionKey: payload.sessionKey || '' }) : JSON.stringify(payload),
    signal: AbortSignal.timeout(Number(process.env.QISHUI_REQUESTER_TIMEOUT_MS || 240000)),
  })
  const text = await res.text()
  if (!res.ok) process.stdout.write(JSON.stringify({ ok: false, status: 0, error: `signer HTTP ${res.status}: ${text.slice(0, 300)}`, cookies: [] }))
  else process.stdout.write(closing ? JSON.stringify({ ok: true, closed: true }) : text)
} catch (e) {
  process.stdout.write(JSON.stringify({ ok: false, status: 0, error: `signer unavailable: ${String(e && e.message ? e.message : e)}`, cookies: [] }))
}
