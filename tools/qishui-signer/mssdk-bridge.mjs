#!/usr/bin/env node
// Reads one SignRequest JSON from stdin and calls the official client's local bdms.node.
// The official binary is never copied or redistributed; it is loaded from the user's install.
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { createRequire } from 'node:module'

const require = createRequire(import.meta.url)

function clientDir() {
  const explicit = (process.env.QISHUI_CLIENT_DIR || '').trim()
  if (explicit) return explicit
  const roots = [
    process.env.LOCALAPPDATA && path.join(process.env.LOCALAPPDATA, 'Programs', 'Soda Music'),
    process.env.LOCALAPPDATA && path.join(process.env.LOCALAPPDATA, 'Programs', '汽水音乐'),
    path.join(os.homedir(), 'Applications'),
    '/Applications',
  ].filter(Boolean)
  for (const root of roots) {
    if (!fs.existsSync(root)) continue
    const names = fs.readdirSync(root).filter(n => /Soda|汽水|qishui/i.test(n))
    for (const name of names) {
      const full = path.join(root, name)
      if (fs.existsSync(path.join(full, 'resources', 'app.asar.unpacked', 'bdms.node'))) return full
    }
    if (fs.existsSync(path.join(root, 'resources', 'app.asar.unpacked', 'bdms.node'))) return root
  }
  return ''
}

function bdmsPath() {
  const explicit = (process.env.QISHUI_BDMS_PATH || '').trim()
  if (explicit) return explicit
  const dir = clientDir()
  if (!dir) return ''
  for (const rel of [
    ['resources', 'app.asar.unpacked', 'bdms.node'],
    ['resources', 'app.asar.unpacked', 'mssdk', 'bdms.node'],
    ['Contents', 'Resources', 'app.asar.unpacked', 'bdms.node'],
  ]) {
    const p = path.join(dir, ...rel)
    if (fs.existsSync(p)) return p
  }
  return ''
}

let moduleRef = null
let initializedFor = ''

function deviceIdOf(req) {
  try {
    const u = new URL(String(req.url || ''))
    for (const k of ['device_id', 'fp', 'did']) {
      const v = u.searchParams.get(k)
      if (v && v.trim()) return v.trim()
    }
  } catch {}
  return String(req.device_id || req.did || process.env.QISHUI_DEVICE_ID || '').trim()
}

function sign(req) {
  const p = bdmsPath()
  if (!p) throw new Error('找不到 bdms.node；设置 QISHUI_BDMS_PATH 或 QISHUI_CLIENT_DIR')
  if (!moduleRef) moduleRef = require(p)
  if (typeof moduleRef.init !== 'function' || typeof moduleRef.generateHttpSignatureHeaders !== 'function') {
    throw new Error('bdms.node 缺少 init/generateHttpSignatureHeaders 导出')
  }
  const did = deviceIdOf(req)
  if (!did) throw new Error('缺少 device_id：在 URL/headers 提供，或设置 QISHUI_DEVICE_ID')
  if (initializedFor !== did) {
    moduleRef.init({ deviceId: did })
    initializedFor = did
  }
  const pairs = Object.entries(req.headers || {}).filter(([k, v]) => k && v !== null && v !== undefined)
  // Official contract: header names and values are flattened as consecutive lines.
  const lines = []
  for (const [k, v] of pairs) lines.push(String(k), String(v))
  const raw = String(moduleRef.generateHttpSignatureHeaders(String(req.url || ''), lines.join('\r\n')) || '')
  const parts = raw.split('\r\n').filter(Boolean)
  const headers = {}
  for (let i = 0; i + 1 < parts.length; i += 2) headers[parts[i]] = parts[i + 1]
  const helios = headers['X-Helios'] || headers['x-helios']
  const medusa = headers['X-Medusa'] || headers['x-medusa']
  if (!helios || !medusa) throw new Error(`签名不完整（收到 ${Object.keys(headers).length} 个头）`)
  return { headers: { 'X-Helios': helios, 'X-Medusa': medusa } }
}

try {
  const chunks = []
  for await (const c of process.stdin) chunks.push(c)
  const req = JSON.parse(Buffer.concat(chunks).toString('utf8') || '{}')
  if (!req.url) throw new Error('url 不能为空')
  process.stdout.write(JSON.stringify(sign(req)))
} catch (e) {
  process.stderr.write(String(e && e.message ? e.message : e))
  process.exitCode = 1
}
