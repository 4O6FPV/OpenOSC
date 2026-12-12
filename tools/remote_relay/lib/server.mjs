import http from 'node:http';
import https from 'node:https';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { bearer, findByToken } from './config.mjs';
import { acceptUpgrade, deviceSockets, refuseUpgrade } from './websocket.mjs';
import { DeviceHub, DeviceLink, RelayError, Subprotocol, ChunkBytes } from './device.mjs';
import { prepare } from './operations.mjs';
import { handleMcp } from './mcp.mjs';

const publicFile = (name) => readFileSync(fileURLToPath(new URL(`../public/${name}`, import.meta.url)));
const Static = {
  '/': ['index.html', 'text/html; charset=utf-8'],
  '/app.js': ['app.js', 'text/javascript; charset=utf-8'],
  '/app.css': ['app.css', 'text/css; charset=utf-8'],
};
const SecurityHeaders = {
  'X-Content-Type-Options': 'nosniff',
  'Referrer-Policy': 'no-referrer',
  'X-Frame-Options': 'DENY',
  'Content-Security-Policy': "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' blob:; connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'",
};

export function defaultLog(level, message, fields = {}) {
  process.stdout.write(JSON.stringify({ time: new Date().toISOString(), level, message, ...fields }) + '\n');
}

// Counts failed authentications per client address to slow down token guessing.
class Throttle {
  constructor(limit = 20, windowMs = 60000) { this.limit = limit; this.windowMs = windowMs; this.entries = new Map(); }
  blocked(key) {
    const e = this.entries.get(key);
    if (!e || Date.now() - e.start > this.windowMs) return false;
    return e.count >= this.limit;
  }
  fail(key) {
    const now = Date.now();
    const e = this.entries.get(key);
    if (!e || now - e.start > this.windowMs) this.entries.set(key, { start: now, count: 1 });
    else ++e.count;
    if (this.entries.size > 10000) this.entries.clear();
  }
}

export function createRelay(config, { log = defaultLog } = {}) {
  const hub = new DeviceHub(config, log);
  const sockets = deviceSockets(Subprotocol, ChunkBytes);
  const throttle = new Throttle();
  const files = Object.fromEntries(Object.entries(Static).map(([path, [name, type]]) => [path, { body: publicFile(name), type }]));

  const address = (req) => (config.trustProxy && req.headers['x-forwarded-for']
    ? String(req.headers['x-forwarded-for']).split(',')[0].trim() : req.socket.remoteAddress) || 'unknown';

  function authenticateUser(req) {
    const ip = address(req);
    if (throttle.blocked(ip)) throw new RelayError(429, 'too_many_attempts', 'Too many failed sign-in attempts. Wait a minute.');
    const user = findByToken(config.users, bearer(req.headers.authorization));
    if (!user) {
      throttle.fail(ip);
      throw new RelayError(401, 'unauthorized', 'A valid user token is required.');
    }
    return user;
  }

  function devicesFor(user) {
    return [...user.grants].map(([id, permissions]) => ({ id, name: config.devices.get(id).name,
      permissions: [...permissions], ...hub.status(id) }));
  }

  async function runFor(user, deviceId, name, params) {
    const grants = user.grants.get(deviceId);
    if (!grants) throw new RelayError(404, 'unknown_device', 'Unknown device.');
    const operation = prepare(name, params);
    if (!grants.has(operation.permission))
      throw new RelayError(403, 'forbidden', `The ${operation.permission} permission is required for ${name}.`);
    const started = Date.now();
    try {
      const result = await hub.run(deviceId, operation);
      log('info', 'operation', { user: user.id, device: deviceId, operation: name, ms: Date.now() - started });
      return result;
    } catch (error) {
      log('info', 'operation failed', { user: user.id, device: deviceId, operation: name, code: error.code || 'error' });
      throw error;
    }
  }

  function send(res, status, body, type = 'application/json; charset=utf-8', extra = {}) {
    const data = Buffer.isBuffer(body) ? body : Buffer.from(typeof body === 'string' ? body : JSON.stringify(body));
    res.writeHead(status, { ...SecurityHeaders, 'Cache-Control': 'no-store', 'Content-Type': type, 'Content-Length': data.length, ...extra });
    res.end(data);
  }
  function sendError(res, error) {
    if (!(error instanceof RelayError)) {
      log('error', 'internal error', { error: String(error?.stack || error) });
      error = new RelayError(500, 'internal', 'Internal relay error.');
    }
    send(res, error.status, { error: { code: error.code, message: error.message } }, undefined,
      error.status === 401 ? { 'WWW-Authenticate': 'Bearer' } : {});
  }

  function readJson(req, limit = 16384) {
    return new Promise((resolve, reject) => {
      const type = String(req.headers['content-type'] || '');
      if (!type.startsWith('application/json')) return reject(new RelayError(415, 'unsupported_media_type', 'Send application/json.'));
      let size = 0;
      const parts = [];
      req.on('data', (chunk) => {
        size += chunk.length;
        if (size > limit) { reject(new RelayError(413, 'too_large', 'Request body too large.')); req.destroy(); }
        else parts.push(chunk);
      });
      req.on('end', () => {
        if (size > limit) return;
        try { resolve(size ? JSON.parse(Buffer.concat(parts).toString('utf8')) : {}); }
        catch { reject(new RelayError(400, 'invalid_json', 'Invalid JSON.')); }
      });
      req.on('error', reject);
    });
  }

  function originAllowed(req) {
    const origin = req.headers.origin;
    if (!origin) return true;
    const host = req.headers['x-forwarded-host'] && config.trustProxy ? req.headers['x-forwarded-host'] : req.headers.host;
    try { if (new URL(origin).host === host) return true; } catch { return false; }
    return config.allowedOrigins.includes(origin);
  }

  async function handle(req, res) {
    const url = new URL(req.url, 'http://relay');
    const path = url.pathname;
    if (req.method === 'GET' && files[path]) return send(res, 200, files[path].body, files[path].type, { 'Cache-Control': 'no-cache' });
    if (req.method === 'GET' && path === '/healthz') return send(res, 200, 'ok\n', 'text/plain');
    if (path === '/mcp') {
      if (!config.mcp) return sendError(res, new RelayError(404, 'not_found', 'MCP is disabled.'));
      if (!originAllowed(req)) return sendError(res, new RelayError(403, 'forbidden_origin', 'Origin not allowed.'));
      return handleMcp(req, res, { authenticateUser, devicesFor, runFor, readJson, send, sendError });
    }
    if (!path.startsWith('/api/')) return sendError(res, new RelayError(404, 'not_found', 'Not found.'));
    if (!originAllowed(req)) return sendError(res, new RelayError(403, 'forbidden_origin', 'Origin not allowed.'));
    const user = authenticateUser(req);
    if (req.method === 'GET' && path === '/api/devices') return send(res, 200, { user: user.id, devices: devicesFor(user) });
    const match = /^\/api\/devices\/([^/]+)\/operations\/([a-z_]+)$/.exec(path);
    if (match && req.method === 'POST') {
      let deviceId;
      try { deviceId = decodeURIComponent(match[1]); }
      catch { throw new RelayError(400, 'invalid_parameter', 'Malformed device ID encoding.'); }
      const params = await readJson(req);
      const result = await runFor(user, deviceId, match[2], params);
      if (result.image) return send(res, 200, result.image, result.mime);
      return send(res, 200, { result: result.json });
    }
    throw new RelayError(404, 'not_found', 'Not found.');
  }

  function upgrade(req, socket, head) {
    socket.on('error', () => {});
    const [path, query] = req.url.split('?', 2);
    if (path !== config.devicePath) return refuseUpgrade(socket, 404, 'Not found.');
    if (query !== undefined) return refuseUpgrade(socket, 400, 'Query strings are not accepted. Send the token in the Authorization header.');
    const protocols = String(req.headers['sec-websocket-protocol'] || '').split(',').map((part) => part.trim());
    if (!protocols.includes(Subprotocol)) return refuseUpgrade(socket, 400, `Subprotocol ${Subprotocol} is required.`);
    const ip = address(req);
    if (throttle.blocked(ip)) return refuseUpgrade(socket, 429, 'Too many failed attempts.');
    const device = findByToken(config.devices, bearer(req.headers.authorization));
    if (!device) {
      throttle.fail(ip);
      log('warn', 'device authentication failed', { ip });
      return refuseUpgrade(socket, 401, 'Invalid device token.');
    }
    acceptUpgrade(sockets, req, socket, head, (ws) => {
      const link = new DeviceLink(ws, device, config, log);
      hub.attach(link);
      log('info', 'device connected', { device: device.id, ip });
      link.on('online', () => log('info', 'device online', { device: device.id, ...link.info }));
      link.on('gone', (code) => log('info', 'device disconnected', { device: device.id, code }));
    });
  }

  const listener = (req, res) => handle(req, res).catch((error) => sendError(res, error));
  const server = config.tls
    ? https.createServer({ cert: readFileSync(config.tls.cert), key: readFileSync(config.tls.key) }, listener)
    : http.createServer(listener);
  server.headersTimeout = 15000;
  server.requestTimeout = 180000; // Receipt of the request; the handler's wait for the device is not bounded by it.
  server.on('upgrade', upgrade);
  return {
    server, hub,
    listen: (port = config.port, host = config.host) => new Promise((resolve) => server.listen(port, host, () => resolve(server.address()))),
    close() {
      for (const link of hub.links.values()) { link.drop('Relay stopping'); link.ws.terminate(); }
      server.closeAllConnections?.();
      return new Promise((resolve) => server.close(() => resolve()));
    },
  };
}
