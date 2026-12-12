import { createHash, randomBytes, timingSafeEqual } from 'node:crypto';
import { readFileSync } from 'node:fs';

export const Permissions = ['read', 'control'];

export const Defaults = {
  host: '127.0.0.1',
  port: 8080,
  devicePath: '/device',
  allowedOrigins: [],
  mcp: false,
  helloMs: 10000,       // From the WebSocket upgrade to the device's hello.
  openMs: 10000,        // From open to ready, busy or closed.
  closeMs: 5000,        // From close to closed.
  sessionIdleMs: 15000, // A session stays ready this long after an operation.
  operationMs: 30000,   // Default bound for one operation. Some operations allow longer.
  pingMs: 30000,        // Relay pings an idle device connection.
  silenceMs: 90000,     // No frame from the device for this long ends the connection.
  queueLimit: 4,        // Waiting operations per device.
};

export function hashToken(token) {
  return createHash('sha256').update(token, 'utf8').digest('hex');
}

export function newToken() {
  const token = randomBytes(32).toString('base64url');
  return { token, sha256: hashToken(token) };
}

function tokenHash(entry, where, env, device = false) {
  if (entry.tokenEnv) {
    const value = env[entry.tokenEnv];
    if (!value) throw new Error(`${where}: environment variable ${entry.tokenEnv} is not set`);
    if (device && !/^[A-Za-z0-9_-]{32,127}$/.test(value))
      throw new Error(`${where}: the device token must be 32–127 base64url characters`);
    if (value.length < 20) throw new Error(`${where}: the token in ${entry.tokenEnv} is too short`);
    return hashToken(value);
  }
  if (!/^[0-9a-f]{64}$/.test(entry.tokenSha256 || '')) throw new Error(`${where}: tokenSha256 must be 64 hex digits`);
  return entry.tokenSha256;
}

const IdPattern = /^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$/;

export function loadConfig(path, env = process.env) {
  const raw = path ? JSON.parse(readFileSync(path, 'utf8')) : {};
  return buildConfig(raw, env);
}

export function buildConfig(raw, env = process.env) {
  const config = { ...Defaults, ...(raw.timeouts || {}) };
  config.host = env.OPENOSC_RELAY_HOST || raw.host || Defaults.host;
  config.port = Number(env.OPENOSC_RELAY_PORT || raw.port || Defaults.port);
  config.devicePath = raw.devicePath || Defaults.devicePath;
  if (typeof config.devicePath !== 'string' || !/^\/[A-Za-z0-9._~/%-]+$/.test(config.devicePath) ||
      config.devicePath.startsWith('/api') || config.devicePath === '/mcp')
    throw new Error('devicePath must be an absolute URL path outside /api and /mcp');
  config.allowedOrigins = raw.allowedOrigins || [];
  config.trustProxy = env.OPENOSC_RELAY_TRUST_PROXY ? env.OPENOSC_RELAY_TRUST_PROXY === '1' : Boolean(raw.trustProxy);
  config.mcp = env.OPENOSC_RELAY_MCP ? env.OPENOSC_RELAY_MCP === '1' : Boolean(raw.mcp);
  config.tls = raw.tls || (env.OPENOSC_RELAY_TLS_CERT ? { cert: env.OPENOSC_RELAY_TLS_CERT, key: env.OPENOSC_RELAY_TLS_KEY } : null);

  config.devices = new Map();
  for (const [i, d] of (raw.devices || []).entries()) {
    if (!IdPattern.test(d.id || '')) throw new Error(`devices[${i}]: invalid id`);
    if (config.devices.has(d.id)) throw new Error(`devices[${i}]: duplicate id ${d.id}`);
    config.devices.set(d.id, { id: d.id, name: String(d.name || d.id), hash: tokenHash(d, `devices[${i}]`, env, true) });
  }
  config.users = new Map();
  for (const [i, u] of (raw.users || []).entries()) {
    if (!IdPattern.test(u.id || '')) throw new Error(`users[${i}]: invalid id`);
    if (config.users.has(u.id)) throw new Error(`users[${i}]: duplicate id ${u.id}`);
    const grants = new Map();
    for (const [device, permissions] of Object.entries(u.devices || {})) {
      if (!config.devices.has(device)) throw new Error(`users[${i}]: unknown device ${device}`);
      const list = [...new Set(permissions)];
      for (const p of list) if (!Permissions.includes(p)) throw new Error(`users[${i}]: unknown permission ${p}`);
      if (list.includes('control') && !list.includes('read')) list.push('read');
      grants.set(device, new Set(list));
    }
    config.users.set(u.id, { id: u.id, hash: tokenHash(u, `users[${i}]`, env), grants });
  }
  const hashes = [...config.devices.values(), ...config.users.values()].map((e) => e.hash);
  if (new Set(hashes).size !== hashes.length) throw new Error('Each device and user needs its own token');
  return config;
}

function same(hexA, hexB) {
  const a = Buffer.from(hexA, 'hex'), b = Buffer.from(hexB, 'hex');
  return a.length === b.length && timingSafeEqual(a, b);
}

export function bearer(header) {
  const match = /^Bearer ([A-Za-z0-9._~+/=-]{20,512})$/.exec(String(header || ''));
  return match ? match[1] : null;
}

export function findByToken(entries, token) {
  if (!token) return null;
  const hash = hashToken(token);
  let found = null;
  for (const entry of entries.values()) if (same(entry.hash, hash)) found = entry; // Checks every entry.
  return found;
}
