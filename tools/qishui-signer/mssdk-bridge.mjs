#!/usr/bin/env node
// Reads one SignRequest JSON from stdin and calls the official client's local bdms.node.
// With --profile, prints the signer runtime profile (platform/version/device id) for soda-cli import-signer.
// The official binaries are never copied or redistributed; they are loaded from the user's install.
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { gunzipSync } from 'node:zlib'
import { createRequire } from 'node:module'
import { fileURLToPath } from 'node:url'

const require = createRequire(import.meta.url)

const BDMS_RELS = [
  ['Contents', 'Resources', 'app.asar.unpacked', 'bdms.node'],
  ['resources', 'app.asar.unpacked', 'bdms.node'],
  ['resources', 'app.asar.unpacked', 'mssdk', 'bdms.node'],
]

export function bdmsUnder(dir) {
  if (!dir || !fs.existsSync(dir)) return ''
  for (const rel of BDMS_RELS) {
    const p = path.join(dir, ...rel)
    if (fs.existsSync(p)) return p
  }
  return ''
}

function versionSubdirs(dir) {
  try {
    return fs.readdirSync(dir)
      .filter(n => /^\d+\.\d+\.\d+/.test(n) && fs.statSync(path.join(dir, n)).isDirectory())
      .sort((a, b) => b.localeCompare(a, undefined, { numeric: true }))
  } catch {
    return []
  }
}

export function clientDir(env = process.env, home = os.homedir()) {
  const explicit = String(env.QISHUI_CLIENT_DIR || '').trim()
  if (explicit) return explicit
  const localApp = String(env.LOCALAPPDATA || '').trim()
  const roots = [
    localApp && path.join(localApp, 'Programs', 'Soda Music'),
    localApp && path.join(localApp, 'Programs', '汽水音乐'),
    localApp && path.join(localApp, 'Programs'),
    path.join(home, 'Applications'),
    '/Applications',
  ].filter(Boolean)
  for (const root of roots) {
    if (!fs.existsSync(root)) continue
    const dirs = [root]
    if (/Soda|汽水|qishui/i.test(path.basename(root))) {
      for (const v of versionSubdirs(root)) dirs.push(path.join(root, v))
    }
    for (const name of fs.readdirSync(root).filter(n => /Soda|汽水|qishui/i.test(n))) {
      const full = path.join(root, name)
      dirs.push(full)
      for (const v of versionSubdirs(full)) dirs.push(path.join(full, v))
    }
    for (const d of dirs) if (bdmsUnder(d)) return d
  }
  return ''
}

export function bdmsPath(env = process.env, home = os.homedir()) {
  const explicit = String(env.QISHUI_BDMS_PATH || '').trim()
  if (explicit) return explicit
  const dir = clientDir(env, home)
  const direct = bdmsUnder(dir)
  if (direct) return direct
  for (const v of versionSubdirs(dir)) {
    const p = bdmsUnder(path.join(dir, v))
    if (p) return p
  }
  return ''
}

export function versionCodeOf(version) {
  const parts = String(version || '').split('.').map(x => parseInt(x, 10) || 0)
  return String(parts[0] * 10000000 + (parts[1] || 0) * 10000 + (parts[2] || 0) * 100)
}

export function readDeviceV1(filePath) {
  if (!filePath || !fs.existsSync(filePath)) return null
  try {
    const raw = fs.readFileSync(filePath)
    const gz = raw[0] === 0x1f && raw[1] === 0x8b ? raw : raw.subarray(4)
    const j = JSON.parse(gunzipSync(gz).toString('utf8'))
    const device_id = String(j.did || j.device_id || '').trim()
    if (!device_id) return null
    return { device_id, iid: String(j.iid || j.install_id || '').trim() }
  } catch {
    return null
  }
}

export function signerProfile(env = process.env, home = os.homedir()) {
  const p = bdmsPath(env, home)
  if (!p) return { ok: false, error: '找不到 bdms.node；请先安装官方汽水音乐客户端，或设置 QISHUI_BDMS_PATH / QISHUI_CLIENT_DIR' }
  const macBundle = p.includes(`${path.sep}Contents${path.sep}Resources${path.sep}`)
  const device_platform = macBundle ? 'mac' : 'windows'
  let version_name = '3.3.0'
  if (macBundle) {
    const bundleRoot = p.split(`${path.sep}Contents${path.sep}Resources`)[0]
    try {
      const plist = fs.readFileSync(path.join(bundleRoot, 'Contents', 'Info.plist'), 'utf8')
      const m = /<key>CFBundleShortVersionString<\/key>\s*<string>([^<]+)<\/string>/.exec(plist)
      if (m && m[1]) version_name = m[1].trim()
    } catch {}
  } else {
    const seg = p.split(/[\\/]/).find(x => /^\d+\.\d+\.\d+$/.test(x))
    if (seg) version_name = seg
  }
  const devDirs = [path.join(home, 'Library', 'Application Support', 'SodaMusic'), path.join(home, 'Library', 'Application Support', '汽水音乐')]
  if (env.APPDATA) devDirs.push(path.join(env.APPDATA, 'SodaMusic'), path.join(env.APPDATA, '汽水音乐'))
  let dev = null
  for (const d of devDirs) {
    dev = readDeviceV1(path.join(d, 'DeviceV1'))
    if (dev) break
  }
  return {
    ok: true,
    profile: {
      device_platform,
      device_type: device_platform === 'mac' ? 'MacOS' : 'Windows',
      version_name,
      version_code: versionCodeOf(version_name),
      user_agent: `LunaPC/${version_name}`,
      device_id: dev ? dev.device_id : '',
      iid: dev ? dev.iid : '',
    },
  }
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

const isMain = process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)
if (isMain) {
  if (process.argv.includes('--profile')) {
    const out = signerProfile()
    process.stdout.write(JSON.stringify(out))
    if (!out.ok) process.exitCode = 1
  } else {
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
  }
}
