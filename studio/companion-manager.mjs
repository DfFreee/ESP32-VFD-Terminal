// ============================================================================
// GP1247AI Studio — Integrated Companion Process Manager (#STUDIO-05)
//   - Zero external npm deps (Node built-ins only: child_process, fs, path, os)
//   - Auto-resolves companion directory: ./resources/companion -> ../companion
//   - Manages 4 services with windowsHide: true & 60-line ring log buffers:
//       pcmon  -> services/pc_monitor_sender.py
//       audio  -> services/vfd_audio_sender.exe
//       lyrics -> services/smtc_lyrics.py
//       notify -> vfd_companion.py
//   - Detects legacy VFD_Companion_Tray.exe conflict (never kills without explicit user action)
//   - Optional explicit user-triggered UAC elevation for vfd_sensors.exe
// ============================================================================
import { spawn, execFile } from 'node:child_process';
import dns from 'node:dns/promises';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import zlib from 'node:zlib';

const SERVICE_KEYS = ['pcmon', 'audio', 'lyrics', 'notify'];
const MAX_LOGS = 60;

export function resolveCompanionDir(studioRoot) {
  const candidates = [
    path.join(studioRoot, 'resources', 'companion'),
    path.resolve(studioRoot, '..', 'companion'),
  ];
  for (const dir of candidates) {
    if (fs.existsSync(path.join(dir, 'services'))) {
      return { dir, bundled: dir.includes(`${path.sep}resources${path.sep}`) };
    }
  }
  return { dir: candidates[1], bundled: false, missing: true };
}

export function findPythonBin() {
  const localAppData = process.env.LOCALAPPDATA || '';
  const userProfile = process.env.USERPROFILE || os.homedir();
  const candidates = [
    process.env.VFD_PYTHON,
    path.join(userProfile, '.dsh', 'dsh-runtimes', 'dsh-primary-runtime', 'dependencies', 'python', 'python.exe'),
    path.join(localAppData, 'Programs', 'Python', 'Python312', 'python.exe'),
    path.join(localAppData, 'Programs', 'Python', 'Python311', 'python.exe'),
    'python',
  ].filter(Boolean);

  for (const c of candidates) {
    if (c === 'python' || fs.existsSync(c)) return c;
  }
  return 'python';
}

export function readSensorsStatus() {
  const localAppData = process.env.LOCALAPPDATA || path.join(os.homedir(), 'AppData', 'Local');
  const jsonPath = path.join(localAppData, 'VFD_Terminal', 'sensors.json');
  try {
    if (!fs.existsSync(jsonPath)) {
      return { fresh: false, source: 'NVIDIA GPU / WMI', ageSec: null, path: jsonPath };
    }
    const stat = fs.statSync(jsonPath);
    const ageSec = Math.max(0, Math.round((Date.now() - stat.mtimeMs) / 1000));
    const fresh = ageSec <= 10;
    let cpuTemp = null;
    let fanRpm = null;
    try {
      const data = JSON.parse(fs.readFileSync(jsonPath, 'utf8'));
      cpuTemp = typeof data.cpu_temp === 'number' ? data.cpu_temp : null;
      fanRpm = typeof data.fan_rpm === 'number' ? data.fan_rpm : null;
    } catch {
      // ignore parse race
    }
    const hasCpu = typeof cpuTemp === 'number' && cpuTemp > 1.0;
    const hasFan = typeof fanRpm === 'number' && fanRpm > 0.0;
    const lhmReal = fresh && (hasCpu || hasFan);
    return {
      fresh,
      lhmReal,
      source: lhmReal
        ? 'LibreHardwareMonitor 真值'
        : fresh
          ? '仅 GPU 真值（CPU 温度未提权）'
          : 'NVIDIA GPU / WMI（LHM 待提权）',
      ageSec,
      cpuTemp,
      fanRpm,
      path: jsonPath,
    };
  } catch {
    return { fresh: false, source: 'NVIDIA GPU / WMI', ageSec: null, path: jsonPath };
  }
}

export function detectLegacyTray() {
  if (process.platform !== 'win32') return Promise.resolve(false);
  return new Promise((resolve) => {
    execFile(
      'tasklist',
      ['/FI', 'IMAGENAME eq VFD_Companion_Tray.exe', '/NH'],
      { windowsHide: true, timeout: 3000 },
      (err, stdout) => {
        if (err || !stdout) return resolve(false);
        resolve(stdout.toLowerCase().includes('vfd_companion_tray.exe'));
      },
    );
  });
}

export function createCompanionManager(studioRoot) {
  const resolved = resolveCompanionDir(studioRoot);
  const statePath = path.join(studioRoot, '.companion-state.json');
  let targetHost = process.env.VFD_HOST || 'vfd.local';

  try {
    if (fs.existsSync(statePath)) {
      const saved = JSON.parse(fs.readFileSync(statePath, 'utf8'));
      if (typeof saved.host === 'string' && saved.host.trim()) targetHost = saved.host.trim();
    }
  } catch {
    // ignore corrupt state file
  }

  const services = Object.fromEntries(
    SERVICE_KEYS.map((k) => [
      k,
      { proc: null, pid: null, startedAt: null, lastLine: '', logs: [], exitCode: null },
    ]),
  );

  const persistState = () => {
    try {
      fs.writeFileSync(statePath, JSON.stringify({ host: targetHost, updatedAt: new Date().toISOString() }, null, 2));
    } catch {
      // ignore disk write issues
    }
  };

  const pushLog = (key, raw) => {
    const s = services[key];
    if (!s) return;
    const lines = String(raw)
      .split(/\r?\n/)
      .map((l) => l.trimEnd())
      .filter(Boolean);
    const ts = new Date().toLocaleTimeString('zh-CN', { hour12: false });
    for (const line of lines) {
      const entry = `[${ts}] ${line}`;
      s.lastLine = line.slice(0, 140);
      s.logs.push(entry);
      if (s.logs.length > MAX_LOGS) s.logs.shift();
    }
  };

  const buildCommand = (key, host) => {
    const py = findPythonBin();
    const svcDir = path.join(resolved.dir, 'services');
    if (key === 'pcmon') {
      const script = path.join(svcDir, 'pc_monitor_sender.py');
      return { file: py, args: ['-u', script, '--host', host, '--fps', '20'], cwd: svcDir, checkFile: script };
    }
    if (key === 'audio') {
      const exe = path.join(svcDir, 'vfd_audio_sender.exe');
      return { file: exe, args: ['--host', host, '--fps', '30', '--no-lyrics'], cwd: svcDir, checkFile: exe };
    }
    if (key === 'lyrics') {
      const script = path.join(svcDir, 'smtc_lyrics.py');
      return { file: py, args: ['-u', script, '--host', host], cwd: svcDir, checkFile: script };
    }
    if (key === 'notify') {
      const script = path.join(resolved.dir, 'vfd_companion.py');
      const cfg = path.join(resolved.dir, 'config.json');
      const args = ['-u', script];
      if (fs.existsSync(cfg)) args.push('--config', cfg);
      return { file: py, args, cwd: resolved.dir, checkFile: script };
    }
    return null;
  };

  const tryOpportunisticSensors = () => {
    const sensInfo = readSensorsStatus();
    if (sensInfo.fresh) return;
    const exe = path.join(resolved.dir, 'services', 'vfd_sensors.exe');
    if (!fs.existsSync(exe)) return;
    try {
      const p = spawn(exe, [], { cwd: path.dirname(exe), windowsHide: true, detached: true, stdio: 'ignore' });
      p.unref();
      pushLog('pcmon', '已尝试后台静默拉起 vfd_sensors.exe（若无管理员权限自动使用 NVIDIA 真值）');
    } catch {
      // ignore
    }
  };

  const startOne = (key, host) => {
    const s = services[key];
    if (!s) return { ok: false, error: `unknown_service:${key}` };
    if (s.proc && !s.proc.killed && s.proc.exitCode === null) {
      return { ok: true, alreadyRunning: true, pid: s.pid };
    }
    const spec = buildCommand(key, host);
    if (!spec || !fs.existsSync(spec.checkFile)) {
      const msg = `缺少服务文件: ${spec?.checkFile || key}`;
      pushLog(key, msg);
      return { ok: false, error: msg };
    }
    if (key === 'pcmon') tryOpportunisticSensors();
    try {
      const child = spawn(spec.file, spec.args, {
        cwd: spec.cwd,
        windowsHide: true,
        stdio: ['ignore', 'pipe', 'pipe'],
        env: { ...process.env, PYTHONIOENCODING: 'utf-8', PYTHONUTF8: '1' },
      });
      s.proc = child;
      s.pid = child.pid ?? null;
      s.startedAt = Date.now();
      s.exitCode = null;
      pushLog(key, `已启动 PID=${child.pid} -> ${host}`);
      child.stdout?.on('data', (buf) => pushLog(key, buf.toString('utf8')));
      child.stderr?.on('data', (buf) => pushLog(key, buf.toString('utf8')));
      child.on('exit', (code, signal) => {
        if (s.proc === child) {
          s.proc = null;
          s.pid = null;
          s.startedAt = null;
          s.exitCode = code ?? signal ?? -1;
        }
        pushLog(key, `已退出 (code=${code ?? signal})`);
      });
      child.on('error', (err) => {
        pushLog(key, `进程启动错误: ${err.message}`);
      });
      return { ok: true, pid: child.pid };
    } catch (err) {
      pushLog(key, `启动失败: ${err.message}`);
      return { ok: false, error: err.message };
    }
  };

  const stopOne = (key) => {
    const s = services[key];
    if (!s) return { ok: false, error: `unknown_service:${key}` };
    const child = s.proc;
    if (!child) return { ok: true, alreadyStopped: true };
    try {
      if (process.platform === 'win32' && child.pid) {
        spawn('taskkill', ['/PID', String(child.pid), '/T', '/F'], { windowsHide: true, stdio: 'ignore' });
      } else {
        child.kill('SIGTERM');
      }
      pushLog(key, `正在停止 PID=${child.pid}`);
    } catch {
      try { child.kill(); } catch { /* ignore */ }
    }
    s.proc = null;
    s.pid = null;
    s.startedAt = null;
    return { ok: true };
  };

  const start = (service, host) => {
    const cleanHost = (typeof host === 'string' && host.trim()) ? host.trim().split(':')[0] : targetHost;
    targetHost = cleanHost;
    persistState();
    const targets = service === 'all' ? SERVICE_KEYS : [service];
    const results = {};
    for (const k of targets) results[k] = startOne(k, targetHost);
    return { ok: true, host: targetHost, results };
  };

  const stop = (service) => {
    const targets = service === 'all' ? SERVICE_KEYS : [service];
    const results = {};
    for (const k of targets) results[k] = stopOne(k);
    return { ok: true, results };
  };

  const stopAll = () => {
    for (const k of SERVICE_KEYS) stopOne(k);
  };

  const elevateSensors = () => {
    const exe = path.join(resolved.dir, 'services', 'vfd_sensors.exe');
    if (!fs.existsSync(exe)) return { ok: false, error: 'missing_vfd_sensors_exe' };
    if (process.platform !== 'win32') return { ok: false, error: 'windows_only' };
    const escaped = exe.replace(/'/g, "''");
    const wd = path.dirname(exe).replace(/'/g, "''");
    spawn(
      'powershell.exe',
      ['-NoProfile', '-WindowStyle', 'Hidden', '-Command', `Start-Process -FilePath '${escaped}' -WorkingDirectory '${wd}' -Verb RunAs`],
      { windowsHide: true, detached: true, stdio: 'ignore' },
    ).unref();
    pushLog('pcmon', '已请求管理员提权启动 vfd_sensors.exe（请在 UAC 窗口确认）');
    return { ok: true };
  };

  const getStatus = async () => {
    const legacyTrayRunning = await detectLegacyTray();
    const svcOut = {};
    for (const k of SERVICE_KEYS) {
      const s = services[k];
      const running = Boolean(s.proc && !s.proc.killed && s.proc.exitCode === null);
      svcOut[k] = {
        running,
        pid: running ? s.pid : null,
        uptimeSec: running && s.startedAt ? Math.max(0, Math.round((Date.now() - s.startedAt) / 1000)) : 0,
        lastLine: s.lastLine,
        exitCode: s.exitCode,
      };
    }
    return {
      engine: 'integrated',
      companionDir: resolved.dir,
      bundled: resolved.bundled,
      missing: Boolean(resolved.missing),
      host: targetHost,
      legacyTrayRunning,
      sensors: readSensorsStatus(),
      services: svcOut,
    };
  };

  const getLogs = (service) => {
    if (service && services[service]) {
      return { service, lines: [...services[service].logs] };
    }
    return {
      service: 'all',
      logs: Object.fromEntries(SERVICE_KEYS.map((k) => [k, [...services[k].logs]])),
    };
  };

  return { start, stop, stopAll, elevateSensors, getStatus, getLogs };
}

// Built-in offline fallback list (40+ major Chinese cities) when Geocoding API is unreachable
export const CHINA_CITIES_FALLBACK = [
  { name: '上海', adm1: '上海市', adm2: '上海', country: '中国', lat: 31.2304, lon: 121.4737, locId: '101020100' },
  { name: '北京', adm1: '北京市', adm2: '北京', country: '中国', lat: 39.9042, lon: 116.4074, locId: '101010100' },
  { name: '广州', adm1: '广东省', adm2: '广州', country: '中国', lat: 23.1291, lon: 113.2644, locId: '101280101' },
  { name: '深圳', adm1: '广东省', adm2: '深圳', country: '中国', lat: 22.5431, lon: 114.0579, locId: '101280601' },
  { name: '杭州', adm1: '浙江省', adm2: '杭州', country: '中国', lat: 30.2741, lon: 120.1551, locId: '101210101' },
  { name: '南京', adm1: '江苏省', adm2: '南京', country: '中国', lat: 32.0603, lon: 118.7969, locId: '101190101' },
  { name: '苏州', adm1: '江苏省', adm2: '苏州', country: '中国', lat: 31.2989, lon: 120.5853, locId: '101190401' },
  { name: '成都', adm1: '四川省', adm2: '成都', country: '中国', lat: 30.5728, lon: 104.0668, locId: '101270101' },
  { name: '重庆', adm1: '重庆市', adm2: '重庆', country: '中国', lat: 29.5630, lon: 106.5516, locId: '101040100' },
  { name: '武汉', adm1: '湖北省', adm2: '武汉', country: '中国', lat: 30.5928, lon: 114.3055, locId: '101200101' },
  { name: '西安', adm1: '陕西省', adm2: '西安', country: '中国', lat: 34.3416, lon: 108.9398, locId: '101110101' },
  { name: '天津', adm1: '天津市', adm2: '天津', country: '中国', lat: 39.3434, lon: 117.3616, locId: '101030100' },
  { name: '长沙', adm1: '湖南省', adm2: '长沙', country: '中国', lat: 28.2282, lon: 112.9388, locId: '101250101' },
  { name: '郑州', adm1: '河南省', adm2: '郑州', country: '中国', lat: 34.7466, lon: 113.6253, locId: '101180101' },
  { name: '青岛', adm1: '山东省', adm2: '青岛', country: '中国', lat: 36.0671, lon: 120.3826, locId: '101120201' },
  { name: '济南', adm1: '山东省', adm2: '济南', country: '中国', lat: 36.6512, lon: 117.1201, locId: '101120101' },
  { name: '市中区', adm1: '山东省', adm2: '济南', country: '中国', lat: 36.6512, lon: 117.1201, locId: '101120102' },
  { name: '枣庄', adm1: '山东省', adm2: '枣庄', country: '中国', lat: 34.8105, lon: 117.3238, locId: '101121401' },
  { name: '市中区', adm1: '山东省', adm2: '枣庄', country: '中国', lat: 34.8632, lon: 117.5562, locId: '101121402' },
  { name: '薛城区', adm1: '山东省', adm2: '枣庄', country: '中国', lat: 34.7985, lon: 117.2623, locId: '101121403' },
  { name: '滕州', adm1: '山东省', adm2: '枣庄', country: '中国', lat: 35.1079, lon: 117.1666, locId: '101121405' },
  { name: '西湖区', adm1: '浙江省', adm2: '杭州', country: '中国', lat: 30.2593, lon: 120.1302, locId: '101210101' },
  { name: '烟台', adm1: '山东省', adm2: '烟台', country: '中国', lat: 37.4638, lon: 121.4479, locId: '101120501' },
  { name: '潍坊', adm1: '山东省', adm2: '潍坊', country: '中国', lat: 36.7067, lon: 119.1619, locId: '101120601' },
  { name: '临沂', adm1: '山东省', adm2: '临沂', country: '中国', lat: 35.1047, lon: 118.3564, locId: '101120901' },
  { name: '济宁', adm1: '山东省', adm2: '济宁', country: '中国', lat: 35.4149, lon: 116.5871, locId: '101120701' },
  { name: '厦门', adm1: '福建省', adm2: '厦门', country: '中国', lat: 24.4798, lon: 118.0894, locId: '101230201' },
  { name: '福州', adm1: '福建省', adm2: '福州', country: '中国', lat: 26.0745, lon: 119.2965, locId: '101230101' },
  { name: '合肥', adm1: '安徽省', adm2: '合肥', country: '中国', lat: 31.8206, lon: 117.2272, locId: '101220101' },
  { name: '宁波', adm1: '浙江省', adm2: '宁波', country: '中国', lat: 29.8683, lon: 121.5440, locId: '101210401' },
  { name: '无锡', adm1: '江苏省', adm2: '无锡', country: '中国', lat: 31.4912, lon: 120.3119, locId: '101190201' },
  { name: '沈阳', adm1: '辽宁省', adm2: '沈阳', country: '中国', lat: 41.8057, lon: 123.4315, locId: '101070101' },
  { name: '大连', adm1: '辽宁省', adm2: '大连', country: '中国', lat: 38.9140, lon: 121.6147, locId: '101070201' },
  { name: '哈尔滨', adm1: '黑龙江省', adm2: '哈尔滨', country: '中国', lat: 45.8038, lon: 126.5350, locId: '101050101' },
  { name: '长春', adm1: '吉林省', adm2: '长春', country: '中国', lat: 43.8171, lon: 125.3235, locId: '101060101' },
  { name: '昆明', adm1: '云南省', adm2: '昆明', country: '中国', lat: 25.0389, lon: 102.7183, locId: '101290101' },
  { name: '贵阳', adm1: '贵州省', adm2: '贵阳', country: '中国', lat: 26.6470, lon: 106.6302, locId: '101260101' },
  { name: '南宁', adm1: '广西', adm2: '南宁', country: '中国', lat: 22.8170, lon: 108.3665, locId: '101300101' },
  { name: '海口', adm1: '海南省', adm2: '海口', country: '中国', lat: 20.0440, lon: 110.1983, locId: '101310101' },
  { name: '三亚', adm1: '海南省', adm2: '三亚', country: '中国', lat: 18.2528, lon: 109.5119, locId: '101310201' },
  { name: '兰州', adm1: '甘肃省', adm2: '兰州', country: '中国', lat: 36.0611, lon: 103.8343, locId: '101160101' },
  { name: '太原', adm1: '山西省', adm2: '太原', country: '中国', lat: 37.8706, lon: 112.5489, locId: '101100101' },
  { name: '石家庄', adm1: '河北省', adm2: '石家庄', country: '中国', lat: 38.0428, lon: 114.5149, locId: '101090101' },
  { name: '南昌', adm1: '江西省', adm2: '南昌', country: '中国', lat: 28.6820, lon: 115.8579, locId: '101240101' },
  { name: '珠海', adm1: '广东省', adm2: '珠海', country: '中国', lat: 22.2710, lon: 113.5767, locId: '101280701' },
  { name: '东莞', adm1: '广东省', adm2: '东莞', country: '中国', lat: 23.0207, lon: 113.7518, locId: '101281601' },
  { name: '佛山', adm1: '广东省', adm2: '佛山', country: '中国', lat: 23.0215, lon: 113.1214, locId: '101280800' },
  { name: '乌鲁木齐', adm1: '新疆', adm2: '乌鲁木齐', country: '中国', lat: 43.8256, lon: 87.6168, locId: '101130101' },
  { name: '拉萨', adm1: '西藏', adm2: '拉萨', country: '中国', lat: 29.6500, lon: 91.1000, locId: '101140101' },
  { name: '呼和浩特', adm1: '内蒙古', adm2: '呼和浩特', country: '中国', lat: 40.8424, lon: 111.7490, locId: '101080101' },
  { name: '香港', adm1: '香港', adm2: '香港', country: '中国', lat: 22.3193, lon: 114.1694, locId: '101320101' },
  { name: '台北', adm1: '台湾', adm2: '台北', country: '中国', lat: 25.0330, lon: 121.5654, locId: '101340101' },
];

export function splitCnCityQuery(raw) {
  let s = String(raw || '').trim().replace(/[\s,，　]+/g, '');
  let prov = '';
  for (const suffix of ['省', '自治区', '特别行政区']) {
    const idx = s.indexOf(suffix);
    if (idx > 0 && idx + suffix.length < s.length) {
      prov = s.slice(0, idx + suffix.length);
      s = s.slice(idx + suffix.length);
      break;
    }
  }
  let adm = '';
  let loc = s;
  for (const sep of ['市', '盟', '地区']) {
    const idx = s.indexOf(sep);
    if (idx > 0 && idx + sep.length < s.length) {
      adm = s.slice(0, idx);
      loc = s.slice(idx + sep.length);
      break;
    }
  }
  if (!adm && loc.endsWith('市') && loc.length > 2) loc = loc.slice(0, -1);
  return { prov, adm, loc };
}

export function searchCitiesOffline(q) {
  const query = String(q || '').trim();
  if (!query) return [];
  const { prov, adm, loc } = splitCnCityQuery(query);
  const locShort = loc.replace(/[区县市]$/, '');
  const qLow = query.toLowerCase();
  const scored = [];
  for (const c of CHINA_CITIES_FALLBACK) {
    let score = 0;
    if (c.locId === qLow) score = 100;
    else if (adm && c.adm2.includes(adm) && (c.name === loc || c.name.includes(loc) || (locShort && c.name.includes(locShort)))) score = 95;
    else if (c.name === query || c.name === loc) score = 90;
    else if (loc && c.name.includes(loc)) score = 70;
    else if (adm && c.adm2.includes(adm)) score = 50;
    else if (locShort && locShort.length >= 2 && (c.name.includes(locShort) || c.adm2.includes(locShort))) score = 45;
    else if (c.name.includes(query) || c.adm1.includes(query) || c.adm2.includes(query)) score = 30;
    if (score > 0) {
      if (prov && c.adm1.includes(prov.replace(/省$/, ''))) score += 10;
      scored.push({ score, item: c });
    }
  }
  scored.sort((a, b) => b.score - a.score || a.item.locId.localeCompare(b.item.locId));
  return scored.slice(0, 8).map((x) => x.item);
}

export async function searchCitiesOnline({ q, source = 0, qwHost = '', qwKey = '' }) {
  const query = String(q || '').trim();
  if (!query) return { ok: true, source: 'empty', error: null, results: [] };
  const { prov, adm, loc } = splitCnCityQuery(query);
  let lastErr = null;
  void source;

  // 1) Try QWeather GeoAPI when host + key are provided (compound-query aware!)
  if (qwHost && qwKey) {
    const cleanHost = qwHost.replace(/^https?:\/\//i, '').replace(/\/.*$/, '').trim();
    const cands = [];
    if (adm && loc) {
      cands.push({ loc, adm });
      const shortLoc = loc.replace(/[区县]$/, '');
      if (shortLoc !== loc && shortLoc.length >= 2) cands.push({ loc: shortLoc, adm });
    }
    cands.push({ loc: query, adm: '' });
    if (adm) cands.push({ loc: adm, adm: '' });
    for (const c of cands) {
      try {
        let url = `https://${cleanHost}/geo/v2/city/lookup?location=${encodeURIComponent(c.loc)}&number=8&lang=zh`;
        if (c.adm) url += `&adm=${encodeURIComponent(c.adm)}`;
        const res = await fetch(url, {
          headers: { 'X-QW-Api-Key': qwKey },
          signal: AbortSignal.timeout(5000),
        });
        if (!res.ok) {
          lastErr = `和风 HTTP ${res.status}`;
          break;
        }
        const rawBuf = Buffer.from(await res.arrayBuffer());
        if (rawBuf.length > 512 * 1024) {
          lastErr = '和风响应超出 512KB 安全上限';
          break;
        }
        const jsonBuf = rawBuf.length >= 2 && rawBuf[0] === 0x1f && rawBuf[1] === 0x8b
          ? zlib.gunzipSync(rawBuf, { maxOutputLength: 512 * 1024 })
          : rawBuf;
        const j = JSON.parse(jsonBuf.toString('utf8'));
        if (j.code !== '200') {
          lastErr = `和风错误码 ${j.code}`;
          break;
        }
        if (Array.isArray(j.location) && j.location.length > 0) {
          return {
            ok: true,
            source: 'qweather',
            error: null,
            queryUsed: c.adm ? `${c.adm} / ${c.loc}` : c.loc,
            results: j.location.map((it) => ({
              name: it.name || '',
              adm1: it.adm1 || '',
              adm2: it.adm2 || '',
              country: it.country || '中国',
              lat: Number(it.lat || 0),
              lon: Number(it.lon || 0),
              locId: it.id || '',
            })),
          };
        }
      } catch (e) {
        lastErr = `和风网络错误: ${e.message}`;
        break;
      }
    }
  }

  // 2) Try Open-Meteo Geocoding API (keyless, compound-query aware!)
  const names = adm && loc ? [loc, adm, query] : [loc, query].filter((v, i, a) => v && a.indexOf(v) === i);
  const provShort = prov.replace(/(省|自治区)$/, '');
  for (const name of names) {
    try {
      const url = `https://geocoding-api.open-meteo.com/v1/search?name=${encodeURIComponent(name)}&count=10&language=zh&format=json`;
      const res = await fetch(url, { signal: AbortSignal.timeout(5000) });
      if (!res.ok) {
        if (!lastErr) lastErr = `Open-Meteo HTTP ${res.status}`;
        continue;
      }
      const j = await res.json();
      if (Array.isArray(j.results) && j.results.length > 0) {
        const items = j.results.map((it) => ({
          name: it.name || '',
          adm1: it.admin1 || '',
          adm2: it.admin2 || '',
          country: it.country || '',
          lat: Number(it.latitude || 0),
          lon: Number(it.longitude || 0),
          locId: '',
        }));
        if (adm || provShort) {
          items.sort((a, b) => {
            const ah = adm && (a.adm2.includes(adm) || a.name.includes(adm)) ? 0 : 1;
            const bh = adm && (b.adm2.includes(adm) || b.name.includes(adm)) ? 0 : 1;
            const ap = provShort && a.adm1.includes(provShort) ? 0 : 1;
            const bp = provShort && b.adm1.includes(provShort) ? 0 : 1;
            return ah - bh || ap - bp;
          });
        }
        return { ok: true, source: 'open-meteo', error: lastErr, queryUsed: name, results: items.slice(0, 8) };
      }
    } catch (e) {
      if (!lastErr) lastErr = `Open-Meteo 网络错误: ${e.message}`;
    }
  }

  // 3) Honest offline fallback (NEVER returns unrelated Beijing/Shanghai/Guangzhou/Shenzhen!)
  const offline = searchCitiesOffline(query);
  if (offline.length > 0) {
    return { ok: true, source: 'offline-fallback', error: lastErr, queryUsed: query, results: offline };
  }
  return { ok: false, source: 'not-found', error: lastErr || `未找到「${query}」`, queryUsed: query, results: [] };
}

// ============================================================================
// #EXE-01B: 4-tier browser-mode GP1247AI device discovery (mDNS + lastIp/AP + ARP)
// ============================================================================
const ESP_OUIS_JS = [
  '44-7b-30', '24-0a-c4', '30-ae-a4', '34-85-18', '3c-61-05', '40-22-d8', '48-27-e2',
  '68-b6-b3', '70-04-1d', '7c-df-a1', '80-65-99', '84-cc-a8', '94-b9-7e', '98-cd-ac',
  'a0-76-4e', 'b4-e6-2d', 'c8-f0-9e', 'cc-db-a7', 'dc-54-75', 'dc-da-0c', 'e8-db-84',
  'ec-62-60', 'ec-da-3b', 'f4-12-fa', 'fc-b4-67',
];

const APP_NAMES_JS = {
  0: '时序终端', 2: '声学监测', 3: '主机遥测', 4: '复古视频', 5: '专注计时',
  6: '系统自检', 7: '护屏洗屏', 8: '每日档案', 9: '讯息调度', 10: '3D实验室',
  11: '音乐盒', 12: '拨轮游戏',
};

function isValidLanIp(ip) {
  const parts = String(ip || '').split('.').map(Number);
  if (parts.length !== 4 || parts.some((n) => !Number.isInteger(n) || n < 0 || n > 255)) return false;
  const [a, b, , d] = parts;
  if (a === 0 || a === 127 || a >= 224 || d === 0 || d === 255) return false;
  if (a === 169 && b === 254) return false;
  return a === 10 || (a === 192 && b === 168) || (a === 172 && b >= 16 && b <= 31);
}

export function parseArpTableText(raw) {
  const entries = [];
  const seen = new Set();
  let hasHotspotGw = false;
  for (const line of String(raw || '').split(/\r?\n/)) {
    const t = line.trim();
    if (!t) continue;
    if (t.includes('192.168.137.1')) hasHotspotGw = true;
    if (t.startsWith('Interface:') || t.startsWith('接口:') || t.includes('---')) continue;
    const toks = t.split(/\s+/);
    const ip = toks[0];
    if (!isValidLanIp(ip) || ip === '192.168.137.1' || seen.has(ip)) continue;
    const macTok = toks[1] && (toks[1].includes('-') || toks[1].includes(':'))
      ? toks[1].toLowerCase().replace(/:/g, '-')
      : '';
    if (macTok === 'ff-ff-ff-ff-ff-ff') continue;
    seen.add(ip);
    const isEsp = macTok ? ESP_OUIS_JS.some((p) => macTok.startsWith(p)) : false;
    entries.push({ ip, mac: macTok, isEspressif: isEsp });
  }
  entries.sort((a, b) => {
    const aHs = a.ip.startsWith('192.168.137.') ? 1 : 0;
    const bHs = b.ip.startsWith('192.168.137.') ? 1 : 0;
    if (a.isEspressif !== b.isEspressif) return a.isEspressif ? -1 : 1;
    if (aHs !== bHs) return bHs - aHs;
    return a.ip.localeCompare(b.ip);
  });
  return { entries, hasHotspotGw };
}

function readArpTableAsync() {
  return new Promise((resolve) => {
    execFile('arp', ['-a'], { windowsHide: true, timeout: 2000 }, (err, stdout) => {
      if (err || !stdout) return resolve({ entries: [], hasHotspotGw: false });
      resolve(parseArpTableText(stdout));
    });
  });
}

async function resolveMdnsVfd() {
  try {
    const res = await Promise.race([
      dns.lookup('vfd.local', { family: 4, all: true }),
      new Promise((_, rej) => setTimeout(() => rej(new Error('mdns_timeout')), 650)),
    ]);
    return Array.isArray(res) ? res.map((r) => r.address).filter(isValidLanIp) : [];
  } catch {
    return [];
  }
}

async function probeVfdStatus(ip, source, timeoutMs = 650) {
  const t0 = Date.now();
  try {
    const res = await fetch(`http://${ip}/api/status`, {
      cache: 'no-store',
      signal: AbortSignal.timeout(timeoutMs),
    });
    if (!res.ok) return null;
    const v = await res.json();
    if (typeof v?.uiTheme !== 'number') return null;
    if (!('heap' in v) && !('wheelSwap' in v) && !('ahtOk' in v)) return null;
    return {
      ip,
      host: source === 'mdns' ? 'vfd.local' : ip,
      source,
      rttMs: Math.max(1, Date.now() - t0),
      uiTheme: v.uiTheme,
      wifiSsid: typeof v.ssid === 'string' ? v.ssid : '',
      appName: APP_NAMES_JS[v.app] || 'GP1247AI',
      apMode: Boolean(v.ap) || ip === '192.168.4.1',
    };
  } catch {
    return null;
  }
}

async function runBatch(targets, concurrency, timeoutMs, stopOnFirst) {
  const found = [];
  let idx = 0;
  let stopped = false;
  const worker = async () => {
    while (!stopped && idx < targets.length) {
      const item = targets[idx++];
      const dev = await probeVfdStatus(item.ip, item.source, timeoutMs);
      if (dev) {
        found.push(dev);
        if (stopOnFirst) stopped = true;
      }
    }
  };
  await Promise.all(Array.from({ length: Math.min(concurrency, targets.length) }, worker));
  return found;
}

const VIRTUAL_ADAPTER_RE =
  /(vmware|virtualbox|vbox|hyper-v|vethernet|wsl|docker|tap|tun|tailscale|zerotier|radmin|hamachi|loopback|bluetooth|npcap|tunnel|virtual|teredo|isatap|clash|wireguard|wintun)/i;

export function getActivePhysicalSubnets(ifacesObj = os.networkInterfaces()) {
  const seen = new Set();
  const out = [];
  for (const [name, addrs] of Object.entries(ifacesObj || {})) {
    if (VIRTUAL_ADAPTER_RE.test(name) || !Array.isArray(addrs)) continue;
    for (const a of addrs) {
      if (!a || a.internal || (a.family !== 'IPv4' && a.family !== 4)) continue;
      if (!isValidLanIp(a.address)) continue;
      const parts = a.address.split('.');
      const pref = `${parts[0]}.${parts[1]}.${parts[2]}`;
      if (!seen.has(pref)) {
        seen.add(pref);
        out.push(pref);
      }
    }
  }
  out.sort((a, b) => {
    const rank = (p) => (p === '192.168.137' ? 0 : p.startsWith('192.168.') ? 1 : p.startsWith('10.') ? 2 : 3);
    return rank(a) - rank(b) || a.localeCompare(b);
  });
  return out;
}

export async function discoverVfdDevices({ lastIp = '' } = {}) {
  const [mdnsIps, arp] = await Promise.all([resolveMdnsVfd(), readArpTableAsync()]);
  const map = new Map();
  const add = (ip, source, pri) => {
    if (!isValidLanIp(ip)) return;
    const prev = map.get(ip);
    if (!prev || prev.pri > pri) map.set(ip, { ip, source, pri });
  };
  for (const ip of mdnsIps) add(ip, 'mdns', 0);
  const cleanLast = String(lastIp || '').trim().split(':')[0];
  if (isValidLanIp(cleanLast)) add(cleanLast, 'last', 1);
  for (const e of arp.entries) {
    const isHs = e.ip.startsWith('192.168.137.');
    add(e.ip, e.isEspressif ? 'arp-esp' : 'arp', e.isEspressif ? 2 : (isHs ? 3 : 5));
  }
  add('192.168.4.1', 'ap', 4);
  const list = [...map.values()].sort((a, b) => a.pri - b.pri || a.ip.localeCompare(b.ip));
  let found = await runBatch(list, 24, 650, false);

  // Tier 4: concurrent sweep across ALL active physical private /24 subnets (hotspot + home routers!)
  if (found.length === 0) {
    const subnets = getActivePhysicalSubnets();
    if (arp.hasHotspotGw && !subnets.includes('192.168.137')) subnets.unshift('192.168.137');
    const sweep = [];
    const seenSweep = new Set();
    for (const pref of subnets.slice(0, 3)) {
      const src = pref === '192.168.137' ? 'hotspot-scan' : 'lan-scan';
      for (let i = 1; i <= 254; i++) {
        if (pref === '192.168.137' && i === 1) continue;
        const ip = `${pref}.${i}`;
        if (!seenSweep.has(ip)) {
          seenSweep.add(ip);
          sweep.push({ ip, source: src });
        }
      }
    }
    if (sweep.length > 0) {
      found = await runBatch(sweep, 64, 350, true);
    }
  }
  const dedup = new Map();
  for (const d of found) {
    const old = dedup.get(d.ip);
    if (!old || d.rttMs < old.rttMs) dedup.set(d.ip, d);
  }
  return [...dedup.values()].sort((a, b) => a.rttMs - b.rttMs || a.ip.localeCompare(b.ip));
}
