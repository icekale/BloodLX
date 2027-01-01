#!/usr/bin/env node
// Fails if official ByteDance security assets (non-AGPL) or their known reference hashes
// were copied into BloodLX's repository or release directories.
import fs from 'node:fs'
import path from 'node:path'
import crypto from 'node:crypto'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const FORBIDDEN_NAMES = new Set(['bdms.js', 'sdk-glue.js', 'react.js', 'react-dom.js', 'security_host.html'])
const FORBIDDEN_HASHES = new Set([
  'dd918a8d2028d68b47407e205eae01d9d674daa51013bc6c5efc0573e4b0a8e0',
  '9db33292007ab6c38527b39d5663e976a305564e19b2a5a8713ea2b2c00f505d',
  '229bbf4d0e7488209564152c6723497f1ac3934136ca1684233d2fa88fa4146f',
  '42f03c3d8f25c3b4f8c499b456999377b1a9d7c5238a0a95d252d6a64ae91b13',
  '6ccd76ea5e9a7f65c923015927aecdb7d31715731a1f239962c3f698c022b6cf',
])

const bad = []
function walk(dir) {
  for (const ent of fs.readdirSync(dir, { withFileTypes: true })) {
    if (ent.name === '.git' || ent.name === 'node_modules') continue
    const p = path.join(dir, ent.name)
    if (ent.isDirectory()) {
      if (ent.name === 'security' && path.basename(dir).includes('qishui')) bad.push(`${p}: security/ directory is not allowed`)
      walk(p)
    } else if (ent.isFile()) {
      if (FORBIDDEN_NAMES.has(ent.name)) bad.push(`${p}: forbidden official filename ${ent.name}`)
      const st = fs.statSync(p)
      if (st.size > 0 && st.size <= 2 * 1024 * 1024) {
        const h = crypto.createHash('sha256').update(fs.readFileSync(p)).digest('hex')
        if (FORBIDDEN_HASHES.has(h)) bad.push(`${p}: matches official non-AGPL security asset SHA-256`)
      }
    }
  }
}
walk(ROOT)
if (bad.length) {
  console.error(bad.join('\n'))
  process.exit(1)
}
console.log('ok: no vendored official Soda security JS/assets found in BloodLX')
