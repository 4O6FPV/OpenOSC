// Typed, allowlisted operations. Each builds fixed SCPI from validated parameters. Browser and MCP
// clients use only these, so the relay never forwards text supplied by a client to the instrument.
import { badReply, RelayError } from './device.mjs';
import { bmpToPng } from './png.mjs';

class InvalidParameter extends RelayError {
  constructor(message) { super(400, 'invalid_parameter', message); }
}

function checkKeys(params, allowed) {
  if (params === null || typeof params !== 'object' || Array.isArray(params)) throw new InvalidParameter('Parameters must be an object');
  for (const key of Object.keys(params)) if (!allowed.includes(key)) throw new InvalidParameter(`Unknown parameter ${key}`);
}
function choice(value, name, options, fallback) {
  if (value === undefined && fallback !== undefined) return fallback;
  if (!options.includes(value)) throw new InvalidParameter(`${name} must be one of ${options.join(', ')}`);
  return value;
}
function number(value, name, min, max, fallback) {
  if (value === undefined && fallback !== undefined) return fallback;
  if (typeof value !== 'number' || !Number.isFinite(value) || value < min || value > max)
    throw new InvalidParameter(`${name} must be a number from ${min} to ${max}`);
  return value;
}
function integer(value, name, min, max, fallback) {
  const n = number(value, name, min, max, fallback);
  if (!Number.isInteger(n)) throw new InvalidParameter(`${name} must be an integer`);
  return n;
}
function bool(value, name) {
  if (typeof value !== 'boolean') throw new InvalidParameter(`${name} must be true or false`);
  return value;
}
const scpiNumber = (n) => (n === 0 ? '0' : Number(n.toPrecision(6)).toExponential().toUpperCase());
const num = (text) => (/^[+-]?(\d+\.?\d*|\.\d+)([eE][+-]?\d+)?$/.test(text) ? Number(text) : null);
const MaxFrameTimeoutSeconds = 260; // The instrument can wait up to 251 s for a fresh record.

const ChannelSchema = { type: 'integer', enum: [1, 2], description: 'Scope input' };

// IEEE block payload of WAV:FRAM? and WAV:VIEW?: "sequence,channels\n", one "CHANn,<preamble>\n"
// per channel, then each channel's bytes. Preamble: format,type,points,count,xinc,xorig,xref,yinc,yorig,yref.
export function parseWaveBlock(data) {
  let at = 0;
  const line = () => {
    const end = data.indexOf(10, at);
    if (end < 0 || end - at > 512) throw badReply('Malformed waveform block');
    const text = data.toString('latin1', at, end);
    at = end + 1;
    return text;
  };
  const [sequenceText, countText] = line().split(',');
  const count = Number(countText);
  if (!Number.isInteger(count) || count < 0 || count > 2) throw badReply('Malformed waveform header');
  const channels = [];
  for (let i = 0; i < count; ++i) {
    const fields = line().split(',');
    const channel = /^CHAN([12])$/.exec(fields[0]);
    const p = fields.slice(1).map(Number);
    if (!channel || p.length !== 10 || p.some((v) => !Number.isFinite(v))) throw badReply('Malformed waveform preamble');
    const [, type, points, , xIncrement, xOrigin, , yIncrement, yOrigin, yReference] = p;
    channels.push({ channel: Number(channel[1]), peak: type === 1, points, xIncrement, xOrigin, yIncrement, yOrigin, yReference });
  }
  for (const c of channels) {
    const bytes = c.points * (c.peak ? 2 : 1);
    if (!Number.isInteger(c.points) || c.points < 0 || at + bytes > data.length) throw badReply('Truncated waveform data');
    const volts = (b) => Number(((b - c.yReference - c.yOrigin) * c.yIncrement).toPrecision(5));
    if (c.peak) {
      c.min = []; c.max = [];
      for (let i = 0; i < c.points; ++i) { c.min.push(volts(data[at + 2 * i])); c.max.push(volts(data[at + 2 * i + 1])); }
    } else {
      c.volts = [];
      for (let i = 0; i < c.points; ++i) c.volts.push(volts(data[at + i]));
    }
    at += bytes;
    delete c.yReference; delete c.yOrigin; delete c.yIncrement;
  }
  if (at !== data.length) throw badReply('Unexpected bytes after the waveform data');
  return { sequence: Number(sequenceText), channels };
}

const MeasureFields = ['frequency_Hz', 'peak_to_peak_V', 'rms_V', 'period_s', 'mean_V', 'min_V', 'max_V', 'ac_rms_V',
  'duty_pct', 'rising_edges', 'reserved', 'counter_Hz', 'amplitude_V', 'top_V', 'bottom_V', 'clipped', 'frequency_source'];

const StatusFields = ['trigger_status', 'sweep', 'sample_rate', 'interleave_state', 'progress', 'ch1_counter_Hz',
  'ch2_counter_Hz', 'counter_quality', 'remote'];
const SettingsFields = ['timebase_s_div', 'timebase_offset_s', 'trigger_source', 'trigger_slope', 'trigger_level_V',
  'trigger_noise_reject', 'trigger_position', 'memory_depth', 'roll', 'interleave',
  'ch1_display', 'ch1_coupling', 'ch1_probe', 'ch1_scale_V_div', 'ch1_offset_V',
  'ch2_display', 'ch2_coupling', 'ch2_probe', 'ch2_scale_V_div', 'ch2_offset_V',
  'trigger_mode', 'trigger_when', 'trigger_time_lower', 'trigger_time_upper', 'trigger_level_low', 'trigger_level_high'];

function fields(line, names, separator) {
  const values = line.split(separator);
  const out = {};
  names.forEach((name, i) => {
    const text = values[i];
    if (text === undefined) return;
    const n = num(text);
    out[name] = text === 'NAN' ? null : n !== null ? n : text;
  });
  return out;
}

export const Operations = [
  {
    name: 'identify', permission: 'read',
    description: 'Identity, firmware and current measurement mode of the instrument.',
    schema: {}, keys: [],
    async run(io) {
      const idn = await io.query('*IDN?');
      const parts = idn.split(',');
      if (parts.length < 4) throw badReply('Unexpected *IDN? reply');
      const mode = await io.query('SYST:MODE?');
      await io.check();
      return { json: { manufacturer: parts[0], profile: parts[1], serial: parts[2], firmware: parts.slice(3).join(','),
        mode: { SCOP: 'scope', DMM: 'dmm', GEN: 'generator' }[mode] || mode } };
    },
  },
  {
    name: 'scope_status', permission: 'read',
    description: 'Scope acquisition state and settings (ACQ:STAT? and ACQ:SETT?). Requires the scope profile or parallel mode.',
    schema: {}, keys: [],
    async run(io) {
      const status = await io.query('ACQ:STAT?');
      const settings = await io.query('ACQ:SETT?');
      await io.check();
      return { json: { status: fields(status, StatusFields, '|'), settings: fields(settings, SettingsFields, '|') } };
    },
  },
  {
    name: 'measurements', permission: 'read',
    description: 'Automatic measurements of one scope channel on a new acquisition (WAV:MEAS?).',
    schema: { channel: ChannelSchema, basis: { type: 'string', enum: ['screen', 'record'], description: 'screen: the visible window; record: the whole record' } },
    keys: ['channel', 'basis'],
    parse: (p) => ({ channel: integer(p.channel, 'channel', 1, 2, 1), basis: choice(p.basis, 'basis', ['screen', 'record'], 'screen') }),
    async run(io, p) {
      await io.command(`WAV:SOUR CHAN${p.channel}`);
      await io.command('WAV:SNAP');
      const line = await io.query(`WAV:MEAS? ${p.basis === 'record' ? 'REC' : 'SCR'}`);
      await io.check();
      const values = fields(line, MeasureFields, ',');
      delete values.reserved;
      if (values.clipped !== undefined) values.clipped = values.clipped === 1;
      return { json: { channel: p.channel, basis: p.basis, ...values } };
    },
  },
  {
    name: 'dmm_reading', permission: 'read',
    description: 'The current multimeter function and reading. Requires the DMM profile or parallel mode.',
    schema: {}, keys: [],
    async run(io) {
      const fn = await io.query('DMM:FUNC?');
      const value = await io.query('DMM:READ?');
      await io.check();
      return { json: { function: fn.replace(/"/g, ''), value: value === 'NAN' ? null : num(value) ?? value } };
    },
  },
  {
    name: 'waveform', permission: 'read',
    description: 'Min/max preview of the displayed channels (WAV:VIEW?), in volts.',
    schema: { buckets: { type: 'integer', minimum: 100, maximum: 1024, description: 'Number of min/max pairs (default 320)' } },
    keys: ['buckets'],
    parse: (p) => ({ buckets: integer(p.buckets, 'buckets', 100, 1024, 320) }),
    maxBytes: 8192,
    async run(io, p) { return { json: parseWaveBlock(await io.queryBlock(`WAV:VIEW? ${p.buckets}`)) }; },
  },
  {
    name: 'waveform_frame', permission: 'read',
    description: 'Points of one acquisition for the displayed channels (WAV:FRAM?), in volts. In RUN it waits for a new acquisition.',
    schema: {
      points: { type: 'integer', minimum: 100, maximum: 20000, description: 'Maximum points per channel (default 2000)' },
      mode: { type: 'string', enum: ['stride', 'peak'], description: 'stride: every Nth sample; peak: min/max per bucket' },
      timeout_s: { type: 'number', minimum: 2, maximum: MaxFrameTimeoutSeconds, description: 'Time to wait for the frame (default 30)' },
    },
    keys: ['points', 'mode', 'timeout_s'],
    parse: (p) => ({ points: integer(p.points, 'points', 100, 20000, 2000), mode: choice(p.mode, 'mode', ['stride', 'peak'], 'stride'),
      timeoutMs: number(p.timeout_s, 'timeout_s', 2, MaxFrameTimeoutSeconds, 30) * 1000 }),
    maxBytes: 2 * 2 * 20000 + 1024,
    async run(io, p) {
      await io.command(`WAV:POIN:MODE ${p.mode === 'peak' ? 'PEAK' : 'STR'}`);
      await io.command(`WAV:POIN ${p.points}`);
      return { json: parseWaveBlock(await io.queryBlock('WAV:FRAM?')) };
    },
  },
  {
    name: 'screenshot', permission: 'read',
    description: 'The live 320x240 screen as a PNG image (DISP:DATA?).',
    schema: {}, keys: [],
    maxBytes: 160 * 1024,
    timeoutMs: 60000,
    async run(io) { return { image: bmpToPng(await io.queryBlock('DISP:DATA?')), mime: 'image/png' }; },
  },
  {
    name: 'acquisition', permission: 'control',
    description: 'Run, stop, single-shot, force a trigger or run Auto Setup on the scope.',
    schema: { action: { type: 'string', enum: ['run', 'stop', 'single', 'force_trigger', 'autoscale'] } },
    keys: ['action'], required: ['action'],
    parse: (p) => ({ action: choice(p.action, 'action', ['run', 'stop', 'single', 'force_trigger', 'autoscale']) }),
    async run(io, p) {
      await io.command({ run: 'RUN', stop: 'STOP', single: 'SING', force_trigger: 'TFOR', autoscale: 'AUT' }[p.action]);
      return { json: { done: p.action } };
    },
  },
  {
    name: 'set_timebase', permission: 'control',
    description: 'Horizontal scale in seconds per division. The instrument selects the nearest step.',
    schema: { seconds_per_div: { type: 'number', minimum: 1e-8, maximum: 20 } },
    keys: ['seconds_per_div'], required: ['seconds_per_div'],
    parse: (p) => ({ value: number(p.seconds_per_div, 'seconds_per_div', 1e-8, 20) }),
    async run(io, p) {
      await io.command(`TIM:SCAL ${scpiNumber(p.value)}`);
      return { json: { seconds_per_div: num(await io.query('TIM:SCAL?')) } };
    },
  },
  {
    name: 'set_channel', permission: 'control',
    description: 'Scope channel display, coupling, vertical scale (V/div at the probe tip) and offset in volts.',
    schema: { channel: ChannelSchema, display: { type: 'boolean' }, coupling: { type: 'string', enum: ['AC', 'DC'] },
      volts_per_div: { type: 'number', minimum: 0.001, maximum: 1000 }, offset_V: { type: 'number', minimum: -10000, maximum: 10000 } },
    keys: ['channel', 'display', 'coupling', 'volts_per_div', 'offset_V'], required: ['channel'],
    parse(p) {
      const out = { channel: integer(p.channel, 'channel', 1, 2) };
      if (p.display !== undefined) out.display = bool(p.display, 'display');
      if (p.coupling !== undefined) out.coupling = choice(p.coupling, 'coupling', ['AC', 'DC']);
      if (p.volts_per_div !== undefined) out.scale = number(p.volts_per_div, 'volts_per_div', 0.001, 1000);
      if (p.offset_V !== undefined) out.offset = number(p.offset_V, 'offset_V', -10000, 10000);
      if (Object.keys(out).length === 1) throw new InvalidParameter('Give at least one setting to change');
      return out;
    },
    async run(io, p) {
      const c = `CHAN${p.channel}`;
      if (p.display !== undefined) await io.command(`${c}:DISP ${p.display ? 'ON' : 'OFF'}`);
      if (p.coupling) await io.command(`${c}:COUP ${p.coupling}`);
      if (p.scale !== undefined) await io.command(`${c}:SCAL ${scpiNumber(p.scale)}`);
      if (p.offset !== undefined) await io.command(`${c}:OFFS ${scpiNumber(p.offset)}`);
      return { json: { channel: p.channel, display: (await io.query(`${c}:DISP?`)) === '1', coupling: await io.query(`${c}:COUP?`),
        volts_per_div: num(await io.query(`${c}:SCAL?`)), offset_V: num(await io.query(`${c}:OFFS?`)) } };
    },
  },
  {
    name: 'set_trigger', permission: 'control',
    description: 'Edge trigger source, slope, level in volts and sweep.',
    schema: { source: ChannelSchema, slope: { type: 'string', enum: ['rising', 'falling'] },
      level_V: { type: 'number', minimum: -10000, maximum: 10000 }, sweep: { type: 'string', enum: ['auto', 'normal', 'single'] } },
    keys: ['source', 'slope', 'level_V', 'sweep'],
    parse(p) {
      const out = {};
      if (p.source !== undefined) out.source = integer(p.source, 'source', 1, 2);
      if (p.slope !== undefined) out.slope = choice(p.slope, 'slope', ['rising', 'falling']);
      if (p.level_V !== undefined) out.level = number(p.level_V, 'level_V', -10000, 10000);
      if (p.sweep !== undefined) out.sweep = choice(p.sweep, 'sweep', ['auto', 'normal', 'single']);
      if (!Object.keys(out).length) throw new InvalidParameter('Give at least one setting to change');
      return out;
    },
    async run(io, p) {
      if (p.source) await io.command(`TRIG:EDGE:SOUR CHAN${p.source}`);
      if (p.slope) await io.command(`TRIG:EDGE:SLOP ${p.slope === 'rising' ? 'POS' : 'NEG'}`);
      if (p.level !== undefined) await io.command(`TRIG:EDGE:LEV ${scpiNumber(p.level)}`);
      if (p.sweep) await io.command(`TRIG:SWE ${{ auto: 'AUTO', normal: 'NORM', single: 'SING' }[p.sweep]}`);
      return { json: { source: await io.query('TRIG:EDGE:SOUR?'), slope: await io.query('TRIG:EDGE:SLOP?'),
        level_V: num(await io.query('TRIG:EDGE:LEV?')), sweep: await io.query('TRIG:SWE?') } };
    },
  },
  {
    name: 'set_mode', permission: 'control',
    description: 'Switch the measurement screen between the scope and the multimeter.',
    schema: { mode: { type: 'string', enum: ['scope', 'dmm'] } },
    keys: ['mode'], required: ['mode'],
    parse: (p) => ({ mode: choice(p.mode, 'mode', ['scope', 'dmm']) }),
    async run(io, p) {
      await io.command(`SYST:MODE ${p.mode === 'scope' ? 'SCOP' : 'DMM'}`);
      return { json: { mode: p.mode } };
    },
  },
];

export const OperationsByName = new Map(Operations.map((o) => [o.name, o]));

// Validates parameters and returns an object for DeviceHub.run.
export function prepare(name, params = {}) {
  const op = OperationsByName.get(name);
  if (!op) throw new RelayError(404, 'unknown_operation', `Unknown operation ${name}`);
  checkKeys(params, op.keys);
  for (const key of op.required || []) if (params[key] === undefined) throw new InvalidParameter(`${key} is required`);
  const p = op.parse ? op.parse(params) : {};
  return { name, permission: op.permission, maxBytes: op.maxBytes, timeoutMs: p.timeoutMs ? p.timeoutMs + 5000 : op.timeoutMs,
    run: (io) => op.run(io, p) };
}
