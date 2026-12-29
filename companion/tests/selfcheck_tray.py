# -*- coding: utf-8 -*-
"""#COMP-02 automated self-check for VFD_Companion_Tray.exe + UDP 4211 integration.

Covers:
 1. PE header subsystem == 2 (Windows GUI, zero console window) for VFD_Companion_Tray.exe;
    services deliverables exist (pc_monitor_sender.py, vfd_audio_sender.exe, vfd_sensors.exe).
 2. Static contract checks on Tray C# (single-instance Mutex, config bootstrap, WindowsApps-skip
    real Python detection order, 3-service tray menu, autostart registry, Job object cleanup,
    --smoke-udp/--target-host/--target-port/--smoke-sec/--dry-run, UDP 4211 HB/CMD protocol).
 3. Real headless tray run against local Mock UDP 4211 server:
    - receives all 3 valid-CRC8 PKT_AGENT_HB heartbeats (svc=1/2/3);
    - sends PKT_AGENT_CMD(svc=3, START) -> tray really launches notification child, reports running=1;
    - sends STOP -> stops child, reports running=0 and child PID exits;
    - starts again, lets tray exit normally, verifies 0 leftover child processes (Job tree kill).
 4. Re-runs tests/selfcheck_companion.py (all green).
 5. firmware/ & old reference repo 0 modifications vs baseline; credential scan 0 hits.
"""
from __future__ import annotations

import ctypes
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FIRMWARE_DIR = ROOT.parent / "firmware"
OLD_REPO_DIR = Path("unused_legacy_repo")
TRAY_EXE = ROOT / "VFD_Companion_Tray.exe"

passed = 0
failed = 0


def check(name, cond, detail=""):
    global passed, failed
    if cond:
        passed += 1
        print("PASS  {}{}".format(name, ("  " + str(detail)) if detail else ""))
    else:
        failed += 1
        print("FAIL  {}{}".format(name, ("  " + str(detail)) if detail else ""))


def crc8(data):
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if (crc & 0x80) else (crc << 1) & 0xFF
    return crc


def build_cmd(svc, start, seq):
    p = bytearray(11)
    p[0] = 0xAA
    p[1] = 0x55
    p[2] = 0x21
    p[3] = 5
    p[4] = 0
    p[5] = svc & 0xFF
    p[6] = 1 if start else 0
    p[7] = seq & 0xFF
    p[8] = (seq >> 8) & 0xFF
    p[9] = 0x5A
    p[10] = crc8(bytes(p[2:10]))
    return bytes(p)


def parse_hb(pkt):
    if len(pkt) != 20:
        return None
    if pkt[0] != 0xAA or pkt[1] != 0x55 or pkt[2] != 0x20:
        return None
    if pkt[3] != 14 or pkt[4] != 0:
        return None
    if crc8(pkt[2:19]) != pkt[19]:
        return None
    return {
        "svc": pkt[5],
        "running": pkt[6] != 0,
        "reply_port": pkt[7] | (pkt[8] << 8),
        "pid": struct.unpack_from("<I", pkt, 9)[0],
        "flags": pkt[13],
        "seq": pkt[14],
        "epoch": struct.unpack_from("<I", pkt, 15)[0],
    }


def pe_subsystem(path):
    b = Path(path).read_bytes()
    if len(b) < 0x100 or b[:2] != b"MZ":
        return None
    pe_off = struct.unpack_from("<I", b, 0x3C)[0]
    if pe_off + 24 + 70 > len(b) or b[pe_off:pe_off + 4] != b"PE\x00\x00":
        return None
    opt_off = pe_off + 24
    return struct.unpack_from("<H", b, opt_off + 68)[0]


def bind_udp_ephemeral(sock, label="udp"):
    last_err = None
    for i in range(120):
        try:
            sock.bind(("127.0.0.1", 0))
            return sock.getsockname()[1]
        except OSError as e:
            last_err = e
            time.sleep(0.03 + 0.01 * (i % 5))
    raise RuntimeError("cannot bind {} mock UDP socket: {}".format(label, last_err))


def proc_cmdline(pid):
    if not pid:
        return ""
    try:
        r = subprocess.run(
            ["powershell", "-NoProfile", "-Command",
             "(Get-CimInstance Win32_Process -Filter 'ProcessId={}').CommandLine".format(int(pid))],
            capture_output=True, timeout=6)
        return (r.stdout or b"").decode("utf-8", "replace").strip()
    except Exception:
        return ""


def pid_alive(pid):
    if not pid:
        return False
    k32 = ctypes.windll.kernel32
    h = k32.OpenProcess(0x1000, False, int(pid))  # PROCESS_QUERY_LIMITED_INFORMATION
    if not h:
        return False
    try:
        code = ctypes.c_ulong(0)
        ok = k32.GetExitCodeProcess(h, ctypes.byref(code))
        return bool(ok) and code.value == 259  # STILL_ACTIVE
    finally:
        k32.CloseHandle(h)


def wait_for(pred, timeout=4.0, step=0.05):
    end = time.time() + timeout
    while time.time() < end:
        v = pred()
        if v:
            return v
        time.sleep(step)
    return None


def snapshot_tree(root):
    out = {}
    if not Path(root).is_dir():
        return out
    for dp, dn, fn in os.walk(root):
        dn[:] = [d for d in dn if d not in ("__pycache__", ".git")]
        for f in fn:
            p = os.path.join(dp, f)
            try:
                st = os.stat(p)
                out[os.path.relpath(p, root).replace("\\", "/")] = [st.st_size, st.st_mtime_ns]
            except OSError:
                pass
    return out


def main():
    tmp = Path(tempfile.mkdtemp(prefix="comp02_selfcheck_"))
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    mock_port = bind_udp_ephemeral(sock, "mock4211")
    sock.settimeout(0.05)
    tray_proc = None
    tray_proc2 = None
    sock2 = None
    child_pids = set()
    all_hbs = []
    try:
        # ---------------- 1) PE / deliverables ----------------
        check("VFD_Companion_Tray.exe exists", TRAY_EXE.exists(),
              "{} B".format(TRAY_EXE.stat().st_size if TRAY_EXE.exists() else 0))
        sub = pe_subsystem(TRAY_EXE) if TRAY_EXE.exists() else None
        check("VFD_Companion_Tray.exe PE subsystem == 2 (Windows GUI / winexe, zero black console)",
              sub == 2, "subsystem={}".format(sub))
        for rel, min_size in [("services/pc_monitor_sender.py", 20000),
                              ("services/vfd_audio_sender.exe", 10000),
                              ("services/vfd_sensors.exe", 5000),
                              ("services/vfd_sensors.cs", 3000),
                              ("services/vfd_audio_sender.cs", 10000),
                              ("build_tray.ps1", 1000),
                              ("src/VFD_Companion_Tray.cs", 10000)]:
            p = ROOT / rel
            check("deliverable present: " + rel, p.exists() and p.stat().st_size >= min_size,
                  "{} B".format(p.stat().st_size if p.exists() else 0))

        # ---------------- 2) static contract checks ----------------
        cs = (ROOT / "src" / "VFD_Companion_Tray.cs").read_text(encoding="utf-8")
        check("Tray single-instance Mutex + duplicate-run tray prompt",
              'Mutex(true, "Local\\\\VFD_Companion_Tray_Single"' in cs and
              'VFD_Companion_Tray_Show' in cs and 'ShowBalloonTip' in cs and
              '已在系统托盘运行' in cs)
        check("Tray config bootstrap from config.example.json + dynamic vfd_ip reload",
              'config.example.json' in cs and 'ReadVfdIp' in cs and
              'RefreshConfigIfChanged' in cs and 'vfd_ip' in cs)
        # Python detection order must match start_companion.bat (check Find() body order)
        find_a = cs.find('public static string Find(')
        find_b = cs.find('public static void Invalidate()', find_a)
        find_body = cs[find_a:find_b] if find_a >= 0 and find_b > find_a else ''
        order_keys = ['VFD_PYTHON', 'RunCapture("py", "-3', 'Environment.GetEnvironmentVariable("PATH")',
                      '.dsh', '.platformio', 'GetDirectories(pyRoot, "Python3*")', 'WindowsApps']
        positions = [find_body.find(k) for k in order_keys]
        check("Tray real Python 3 detection priority matches start_companion.bat & skips WindowsApps",
              all(x >= 0 for x in positions) and positions[:6] == sorted(positions[:6]) and
              'sys.version_info[0]==3' in cs,
              positions)
        check("Tray right-click menu: 3 services start/stop labels + gray status + console/config/log/autostart/exit",
              all(s in cs for s in [
                  '▶ 启动通用通知监听（Antigravity / ReadyFor）', '■ 停止通用通知监听',
                  '▶ 启动 PC 性能监控', '■ 停止 PC 性能监控',
                  '▶ 启动音频频谱 / 歌词', '■ 停止音频频谱 / 歌词',
                  '状态: ', '打开 VFD 控制台 (http://', '编辑配置 (config.json)',
                  '查看运行日志 (companion_tray.log)', '开机自启动', '退出托盘守护',
                  'Software\\Microsoft\\Windows\\CurrentVersion\\Run', 'VFD_Companion_Tray'])
              and '_miStatus.Enabled = false' in cs)
        check("Tray 505nm cyan-green pixel tray icon + Job object tree cleanup",
              'Color.FromArgb(112, 255, 224)' in cs and 'CreateJobObject' in cs and
              'AssignProcessToJobObject' in cs and 'KILL_ON_JOB_CLOSE' in cs and
              '0x2000' in cs and 'taskkill /PID ' in cs)
        check("Tray UDP 4211 protocol constants & packet builders match FW-11",
              'PktAgentHb = 0x20' in cs and 'PktAgentCmd = 0x21' in cs and
              'SvcPcmon = 1' in cs and 'SvcAudio = 2' in cs and 'SvcNotify = 3' in cs and
              'p[3] = 14' in cs and 'Crc8(p, 2, 17)' in cs and 'Crc8(pkt, 2, 8)' in cs and
              'pkt[9] != 0x5A' in cs and 'TotalSeconds >= 2.0' in cs)
        check("Tray smoke args --smoke-udp / --target-host / --target-port / --smoke-sec / --dry-run",
              all(s in cs for s in ['"--smoke-udp"', '"--target-host"', '"--target-port"',
                                    '"--smoke-sec"', '"--dry-run"', 'RunHeadless']))

        # ---------------- 2b) COMP-03 static checks ----------------
        audio_src = (ROOT / "services" / "vfd_audio_sender.cs").read_text(encoding="utf-8")
        check("COMP-03 audio: async ThreadPool lyrics load + trackGen guard + non-blocking 30FPS loop",
              "ThreadPool.QueueUserWorkItem" in audio_src and
              "myGen = ++trackGen;" in audio_src and
              "if (myGen == trackGen)" in audio_src and
              "Lyrics.Load(\"\", fetchTitle, true)" in audio_src and
              "lyrics = Lyrics.Load(" not in audio_src and
              "bool lyricsReady = false;" in audio_src and
              "lock (lyricLock)" in audio_src)
        check("COMP-03 audio: LRC parses ALL leading [mm:ss.xx] timestamps into separate lines + title bitmap fallback",
              "while (pos < line.Length && line[pos] == '[')" in audio_src and
              "times.Add(mm * 60.0 + ss);" in audio_src and
              "for (int ti = 0; ti < times.Count; ti++)" in audio_src and
              "line = lastTrack;" in audio_src and
              "else if (!lyricsReady || lyrics == null || lyrics.Lines.Count == 0)" in audio_src)
        check("COMP-03 tray: PythonFinder async stdout/stderr drain + WaitForExit(timeout) + Kill (no pipe deadlock)",
              "private static bool RunHidden(" in cs and
              "p.BeginOutputReadLine();" in cs and "p.BeginErrorReadLine();" in cs and
              "bool exited = p.WaitForExit(timeoutMs);" in cs and
              "if (!exited)" in cs and "p.Kill();" in cs and
              "StandardOutput.ReadToEnd()" not in cs[cs.find("internal static class PythonFinder"):cs.find("internal sealed class ServiceState")])
        check("COMP-03 tray: per-service StartLock + duplicate process/Job cleanup in StartService/StopService",
              "public readonly object StartLock = new object();" in cs and
              "lock (st.StartLock)" in cs and
              "bool duplicate = false;" in cs and
              "if (duplicate)" in cs and
              "ServiceState.CloseHandle(job);" in cs and
              ("lock (st.StartLock)" in cs[cs.find("public void StopService"):cs.find("private void StopAllServices")]))
        check("COMP-03 tray: DNS state lock + pure IPv4 only (no IPv6 fallback) + config URL/port normalize",
              "private readonly object _dnsLock = new object();" in cs and
              "lock (_dnsLock)" in cs and
              "AddressFamily.InterNetwork" in cs and
              "pick = addrs[0]" not in cs and
              'ip.StartsWith("http://"' in cs and
              "int.TryParse(portPart, out portNum)" in cs and
              "if (ValidateHost(ip)) return ip;" in cs)
        check("COMP-03 tray: config hot-reload restarts running services for new vfd_ip",
              "byte restartMask = 0;" in cs and
              "if (IsRunning(svc)) restartMask |= (byte)(1 << (svc - 1));" in cs and
              "StopService(svc);" in cs and
              "StartService(svc);" in cs and
              "目标地址已变更，重启受管子服务 svc=" in cs)
        check("COMP-03 tray: GDI using brushes + ExitTray/Dispose release timer/icons",
              "using (Brush darkBr" in cs and
              "using (Brush cyanBr" in cs and
              "FillRectangle(running ? runBr : dimBr" in cs and
              "_timer.Stop(); _timer.Dispose();" in cs and
              ("if (_iconIdle != null) _iconIdle.Dispose();" in cs[cs.find("private void ExitTray"):cs.find("internal static class Program")]) and
              ("if (_iconRun != null) _iconRun.Dispose();" in cs[cs.find("protected override void Dispose"):cs.find("internal static class Program")]))

        # ---------------- 2c) COMP-04 static checks ----------------
        check("COMP-04 tray: DefaultIp=vfd.local + audio dual-process --no-lyrics + smtc_lyrics.py + UTF-8 env + same Job",
              'public const string DefaultIp = "vfd.local";' in cs and
              "public Process AuxProc = null;" in cs and
              'args = "--host \\"" + _targetHost + "\\" --fps 30 --no-lyrics";' in cs and
              'Path.Combine(_servicesDir, "smtc_lyrics.py")' in cs and
              'apsi.EnvironmentVariables["PYTHONIOENCODING"] = "utf-8";' in cs and
              'Log("smtc OUT: " + e.Data)' in cs and 'Log("smtc ERR: " + e.Data)' in cs and
              "AssignProcessToJobObject(job, aux.Handle)" in cs and
              "st.AuxProc = aux;" in cs and
              "仅启动频谱发送器" in cs)
        check("COMP-04 tray: AuxProc cleaned on duplicate/STOP/main-exit/StopAll + legacy agent warning + build checks smtc",
              "TerminateAndDispose(aux, null);" in cs and
              "deadAux = st.AuxProc;" in cs and 'TerminateAndDispose(deadAux, "停止 音频歌词伴随进程");' in cs and
              "auxDead = st.AuxProc;" in cs and 'TerminateAndDispose(auxDead, "清理音频歌词伴随进程");' in cs and
              "StopService handles main Proc + AuxProc" in cs and
              "Process.GetProcessesByName(\"vfd_companion_agent\")" in cs and
              "旧版 vfd_companion_agent.exe 正在运行" in cs and
              "VFD_Companion_Agent" in cs and "smtc_lyrics.py" in (ROOT / "build_tray.ps1").read_text(encoding="utf-8"))
        check("COMP-04 companion defaults: config.example/common vfd.local + smtc_lyrics.py deliverable present",
              json.loads((ROOT / "config.example.json").read_text(encoding="utf-8")).get("vfd_ip") == "vfd.local" and
              ' "vfd_ip": "vfd.local",' in (ROOT / "common.py").read_text(encoding="utf-8") and
              (ROOT / "services" / "smtc_lyrics.py").exists() and
              (ROOT / "services" / "smtc_lyrics.py").stat().st_size > 50000)

        # ---------------- 2d) COMP-07 static checks (async DNS + lyric protocol cap) ----------------
        pcmon_src = (ROOT / "services" / "pc_monitor_sender.py").read_text(encoding="utf-8")
        smtc_src = (ROOT / "services" / "smtc_lyrics.py").read_text(encoding="utf-8")
        check("COMP-07 tray: SendHeartbeatsNow/EnsureTargetIp never call DNS; background _dnsWorker keeps last IP + wake event",
              "private Thread _dnsWorker;" in cs and
              "new Thread(DnsRefreshLoop)" in cs and
              "Dns.GetHostAddresses(host)" in cs and
              "return (_resolvedHost == host) ? _targetIp : null;" in cs and
              "保留上次 IP" in cs and
              "Dns.GetHostAddresses(host)" not in cs[cs.find("private IPAddress EnsureTargetIp()"):cs.find("private void DnsRefreshLoop()")] and
              "Dns.GetHostAddresses(host)" not in cs[cs.find("private void SendHeartbeatsNow()"):cs.find("private void HandleCommand")] and
              "_dnsWake.Set()" in cs)
        check("COMP-07 audio sender: 30FPS loop reads cachedIp only; ThreadPool DNS refresh + Interlocked CompareExchange + keep old IP",
              "static volatile IPAddress cachedIp" in audio_src and
              "static void RequestTargetRefresh()" in audio_src and
              "ThreadPool.QueueUserWorkItem" in audio_src and
              "Interlocked.CompareExchange(ref refreshInFlight, 1, 0)" in audio_src and
              "IPAddress dst = cachedIp;" in audio_src and
              "resolvePeriod = (cachedIp == null) ? 2000 : 30000;" in audio_src and
              "IPAddress dst = Resolve(host)" not in audio_src and
              "IPAddress again = Resolve(host)" not in audio_src and
              "Resolution failure/timeout: deliberately keep the last cachedIp." in audio_src)
        pcmon_send = pcmon_src[pcmon_src.rfind("def send_fn(data):"):pcmon_src.find("banner = args.lyrics.strip()")]
        check("COMP-07 pc_monitor_sender: background daemon DNS with lock/in-flight + literal IP zero DNS + failure keeps cached IP + send_fn non-blocking",
              "def _dns_refresh_loop():" in pcmon_src and
              'threading.Thread(target=_dns_refresh_loop, name="pcmon-dns", daemon=True).start()' in pcmon_src and
              "net_lock = threading.Lock()" in pcmon_src and
              "_is_ipv4_literal" in pcmon_src and
              "gethostbyname" not in pcmon_send and
              "with net_lock:" in pcmon_send and
              "failure: keep previous net_state" in pcmon_src)
        check("COMP-07 smtc_lyrics protocol: VINYL_MAX_TOTAL_H=44 + active/neighbor font hierarchy + ellipsis truncate",
              "VINYL_MAX_TOTAL_H = 44" in smtc_src and
              all(k in smtc_src for k in ["FONT_SEMI16", "FONT_BOLD14", "FONT_BOLD12", "FONT_TINY9"]) and
              'ell = "…"' in smtc_src and
              "if prev_h + cur_h + next_h > VINYL_MAX_TOTAL_H:" in smtc_src)

        # ---------------- 3) real headless tray + Mock UDP server ----------------
        cfg = {
            "vfd_ip": "127.0.0.1",
            "timeout_sec": 1.0,
            "notify_bridge": {
                "enabled": True,
                "poll_interval_sec": 0.5,
                "cooldown_sec": 1.0,
                "allow_apps": ["__comp02_selfcheck_no_such_app__"],
                "ignore_apps": [],
                "ai_done_keywords": ["完成"],
                "alert_keywords": ["失败"],
            },
            "dorm_power": {"enabled": False},
        }
        cfg_path = tmp / "tray_selfcheck_config.json"
        cfg_path.write_text(json.dumps(cfg, ensure_ascii=False, indent=2), encoding="utf-8")
        log_path = ROOT / "companion_tray.log"
        log_before = log_path.stat().st_size if log_path.exists() else 0

        def wait_hb(pred, timeout=4.0):
            nonlocal reply_port
            end_t = time.time() + timeout
            while time.time() < end_t:
                try:
                    data, _ = sock.recvfrom(2048)
                except socket.timeout:
                    continue
                hb = parse_hb(data)
                if not hb:
                    continue
                all_hbs.append(hb)
                latest[hb["svc"]] = hb
                if hb["reply_port"]:
                    reply_port = hb["reply_port"]
                if pred(hb):
                    return hb
            return None

        args = [str(TRAY_EXE), "--smoke-udp", str(mock_port), "--smoke-sec", "14", "--dry-run",
                "--config", str(cfg_path), "--reply-port", "0"]
        tray_proc = subprocess.Popen(args, cwd=str(ROOT), stdout=subprocess.DEVNULL,
                                     stderr=subprocess.DEVNULL)
        deadline = time.time() + 4.0
        latest = {}
        reply_port = 0
        while time.time() < deadline:
            try:
                data, addr = sock.recvfrom(2048)
            except socket.timeout:
                if len(latest) >= 3:
                    break
                continue
            hb = parse_hb(data)
            if hb:
                all_hbs.append(hb)
                latest[hb["svc"]] = hb
                if hb["reply_port"]:
                    reply_port = hb["reply_port"]
            if len(latest) >= 3:
                break
        check("Mock UDP received all 3 valid CRC8 PKT_AGENT_HB heartbeats (svc=1/2/3)",
              set(latest.keys()) == {1, 2, 3} and
              all(hb["running"] is False and hb["pid"] == 0 for hb in latest.values()) and
              all(hb["reply_port"] > 0 and hb["epoch"] > 1704067200 for hb in latest.values()),
              "svcs={} replyPort={} seqs={}".format(sorted(latest.keys()), reply_port,
                                                    [latest[k]["seq"] for k in sorted(latest)]))
        check("Mock UDP handshake: replyPort advertised and non-zero", reply_port > 0, reply_port)

        # START notify (svc=3)
        seq = 1
        sock.sendto(build_cmd(3, True, seq), ("127.0.0.1", reply_port))
        started = wait_hb(lambda hb: hb["svc"] == 3 and hb["running"] and hb["pid"] > 0, timeout=4.0)
        if started:
            child_pids.add(started["pid"])
        check("PKT_AGENT_CMD(svc=3, START) -> tray launches real child service & reports running=1 with PID",
              started is not None and started["pid"] > 0 and pid_alive(started["pid"]),
              "pid={}".format(started["pid"] if started else 0))

        # COMP-03: duplicate START while already running must not spawn a second child (same PID)
        seq += 1
        sock.sendto(build_cmd(3, True, seq), ("127.0.0.1", reply_port))
        dup_hb = wait_hb(lambda hb: hb["svc"] == 3 and hb["running"] and hb["pid"] > 0, timeout=2.5)
        check("COMP-03 tray: duplicate START while running is guarded (same PID, no double-launch)",
              dup_hb is not None and started is not None and dup_hb["pid"] == started["pid"] and
              pid_alive(started["pid"]),
              "pid1={} pid2={}".format(started["pid"] if started else 0, dup_hb["pid"] if dup_hb else 0))

        # STOP notify
        seq += 1
        sock.sendto(build_cmd(3, False, seq), ("127.0.0.1", reply_port))
        stopped = wait_hb(lambda hb: hb["svc"] == 3 and (not hb["running"]) and hb["pid"] == 0, timeout=3.0)
        old_pid = started["pid"] if started else 0
        gone = wait_for(lambda: not pid_alive(old_pid), timeout=3.0) if old_pid else False
        check("PKT_AGENT_CMD(svc=3, STOP) -> tray stops child, reports running=0, child PID gone",
              stopped is not None and (old_pid == 0 or bool(gone)),
              "oldPid={} alive={}".format(old_pid, pid_alive(old_pid) if old_pid else False))

        # COMP-04: SVC_AUDIO dual-process START -> vfd_audio_sender --no-lyrics + smtc_lyrics.py sidecar
        seq += 1
        sock.sendto(build_cmd(2, True, seq), ("127.0.0.1", reply_port))
        audio_hb = wait_hb(lambda hb: hb["svc"] == 2 and hb["running"] and hb["pid"] > 0, timeout=6.0)
        audio_main = audio_hb["pid"] if audio_hb else 0
        if audio_main:
            child_pids.add(audio_main)
        aux_pid = 0
        if log_path.exists():
            def find_aux():
                txt = log_path.read_text(encoding="utf-8", errors="replace")
                ms = re.findall(r"开始 音频频谱 / 歌词 \(svc=2, PID=(\d+), auxPID=(\d+), target=", txt)
                return int(ms[-1][1]) if ms and int(ms[-1][0]) == audio_main else 0
            aux_pid = int(wait_for(find_aux, timeout=4.0) or 0)
        if aux_pid:
            child_pids.add(aux_pid)
        time.sleep(0.35)
        main_cmd = proc_cmdline(audio_main) if audio_main else ""
        aux_cmd = proc_cmdline(aux_pid) if aux_pid else ""
        check("COMP-04 tray: SVC_AUDIO START launches BOTH vfd_audio_sender --no-lyrics + smtc_lyrics.py",
              audio_hb is not None and audio_main > 0 and aux_pid > 0 and aux_pid != audio_main and
              pid_alive(audio_main) and pid_alive(aux_pid) and
              "--no-lyrics" in main_cmd and "vfd_audio_sender" in main_cmd.lower() and
              "smtc_lyrics.py" in aux_cmd and "--host" in aux_cmd,
              "main={} aux={} main_cmd={!r} aux_cmd={!r}".format(audio_main, aux_pid, main_cmd[-90:], aux_cmd[-110:]))
        # STOP audio -> both main + aux gone, HB running=0
        seq += 1
        sock.sendto(build_cmd(2, False, seq), ("127.0.0.1", reply_port))
        audio_stop = wait_hb(lambda hb: hb["svc"] == 2 and (not hb["running"]) and hb["pid"] == 0, timeout=4.0)
        audio_gone = bool(wait_for(lambda: (not pid_alive(audio_main)) and (not pid_alive(aux_pid)), timeout=4.0)) \
            if (audio_main and aux_pid) else False
        check("COMP-04 tray: SVC_AUDIO STOP kills both main + smtc_lyrics sidecar (0 residue)",
              audio_stop is not None and audio_gone,
              "main_alive={} aux_alive={}".format(pid_alive(audio_main), pid_alive(aux_pid)))
        # START audio again and leave running until smoke exit -> exit cleanup kills main + aux
        time.sleep(0.05)
        seq += 1
        sock.sendto(build_cmd(2, True, seq), ("127.0.0.1", reply_port))
        audio_hb2 = wait_hb(lambda hb: hb["svc"] == 2 and hb["running"] and hb["pid"] > 0 and
                            hb["pid"] != audio_main, timeout=6.0)
        audio_main2 = audio_hb2["pid"] if audio_hb2 else 0
        if audio_main2:
            child_pids.add(audio_main2)
        aux_pid2 = 0
        if log_path.exists():
            def find_aux2():
                txt = log_path.read_text(encoding="utf-8", errors="replace")
                ms = re.findall(r"开始 音频频谱 / 歌词 \(svc=2, PID=(\d+), auxPID=(\d+), target=", txt)
                return int(ms[-1][1]) if ms and int(ms[-1][0]) == audio_main2 else 0
            aux_pid2 = int(wait_for(find_aux2, timeout=4.0) or 0)
        if aux_pid2:
            child_pids.add(aux_pid2)
        check("COMP-04 tray: SVC_AUDIO restarted with new main + new smtc_lyrics PID before smoke exit",
              audio_hb2 is not None and audio_main2 > 0 and aux_pid2 > 0 and aux_pid2 != audio_main2 and
              pid_alive(audio_main2) and pid_alive(aux_pid2),
              "main2={} aux2={}".format(audio_main2, aux_pid2))

        # START again and leave it running until smoke-sec exits -> tray must clean up child tree
        seq += 1
        sock.sendto(build_cmd(3, True, seq), ("127.0.0.1", reply_port))
        restarted = wait_hb(lambda hb: hb["svc"] == 3 and hb["running"] and hb["pid"] > 0, timeout=3.0)
        if restarted:
            child_pids.add(restarted["pid"])
        check("PKT_AGENT_CMD(svc=3, START) again -> running=1 before tray smoke exit",
              restarted is not None and pid_alive(restarted["pid"]),
              "pid={}".format(restarted["pid"] if restarted else 0))

        # Wait for tray natural smoke exit (smoke-sec=14)
        try:
            rc = tray_proc.wait(timeout=20.0)
        except subprocess.TimeoutExpired:
            tray_proc.kill()
            rc = -99
        check("Tray headless smoke exits cleanly with return code 0", rc == 0, "rc={}".format(rc))
        cleanup_ok = True
        for pid in sorted(child_pids):
            if not wait_for(lambda p=pid: not pid_alive(p), timeout=3.0):
                cleanup_ok = False
        check("After tray exit: 0 leftover managed child processes (Job tree kill)",
              cleanup_ok and all((not pid_alive(p)) for p in child_pids),
              "tracked_pids={} alive={}".format(sorted(child_pids), [p for p in child_pids if pid_alive(p)]))
        check("COMP-04 tray: audio main + smtc_lyrics sidecar both 0 residue after smoke exit",
              all((not pid_alive(p)) for p in [audio_main, aux_pid, audio_main2, aux_pid2] if p),
              "main1={} aux1={} main2={} aux2={}".format(audio_main, aux_pid, audio_main2, aux_pid2))
        # Also check heartbeat history observed running 0->1->0->1 and multiple svc=1/2/3
        seq_runs = {}
        for hb in all_hbs:
            seq_runs.setdefault(hb["svc"], []).append(int(hb["running"]))
        raw3 = seq_runs.get(3, [])
        compact3 = [v for i, v in enumerate(raw3) if i == 0 or v != raw3[i - 1]]
        check("Heartbeat history shows svc=3 state transitions 0->1->0->1 and svc=1/2 healthy",
              compact3 == [0, 1, 0, 1] and 1 in seq_runs and 2 in seq_runs,
              "svc3={} compact={}".format(raw3, compact3))
        log_txt = ""
        if log_path.exists():
            with open(log_path, "r", encoding="utf-8", errors="replace") as f:
                f.seek(log_before)
                log_txt = f.read()
        check("companion_tray.log records startup, CMD start/stop, PID and clean shutdown",
              "Headless smoke" in log_txt and "收到远程命令" in log_txt and
              "开始 通用通知监听" in log_txt and "停止 通用通知监听" in log_txt and
              "0 僵尸进程" in log_txt,
              "{} chars".format(len(log_txt)))
        check("COMP-04 tray: log records dual-process audio auxPID, smtc OUT lines + smtc sidecar stop",
              "开始 音频频谱 / 歌词" in log_txt and "auxPID=" in log_txt and
              "smtc OUT:" in log_txt and "停止 音频歌词伴随进程" in log_txt,
              "log={} chars".format(len(log_txt)))

        # ---------------- 3b) COMP-03 hot reload + IPv4-only + config URL normalize ----------------
        sock2 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        mock_port2 = bind_udp_ephemeral(sock2, "mock4211_hot")
        sock2.settimeout(0.05)
        hot_cfg = dict(cfg)
        hot_cfg["vfd_ip"] = "http://127.0.0.1:54321"  # must strip http:// + :port -> 127.0.0.1
        hot_cfg_path = tmp / "tray_hot_config.json"
        hot_cfg_path.write_text(json.dumps(hot_cfg, ensure_ascii=False, indent=2), encoding="utf-8")
        latest2 = {}
        hbs2 = []
        reply2 = [0]
        def wait_hb2(pred, timeout=5.0):
            end_t = time.time() + timeout
            while time.time() < end_t:
                try:
                    data, _ = sock2.recvfrom(2048)
                except socket.timeout:
                    continue
                hb = parse_hb(data)
                if not hb:
                    continue
                hbs2.append(hb)
                latest2[hb["svc"]] = hb
                if hb["reply_port"]:
                    reply2[0] = hb["reply_port"]
                if pred(hb):
                    return hb
            return None
        args2 = [str(TRAY_EXE), "--target-port", str(mock_port2), "--smoke-sec", "10",
                 "--dry-run", "--config", str(hot_cfg_path), "--reply-port", "0"]
        tray_proc2 = subprocess.Popen(args2, cwd=str(ROOT), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        hb_init = wait_hb2(lambda hb: len(latest2) >= 3, timeout=4.0)
        check("COMP-03 tray: vfd_ip http://ip:port normalized + IPv4 target receives 3 heartbeats (no IPv6 error)",
              len(latest2) == 3 and reply2[0] > 0 and set(latest2.keys()) == {1, 2, 3},
              "svcs={} replyPort={}".format(sorted(latest2.keys()), reply2[0]))
        seq2 = 1
        sock2.sendto(build_cmd(3, True, seq2), ("127.0.0.1", reply2[0]))
        hb_start2 = wait_hb2(lambda hb: hb["svc"] == 3 and hb["running"] and hb["pid"] > 0, timeout=4.0)
        pid1 = hb_start2["pid"] if hb_start2 else 0
        if pid1:
            child_pids.add(pid1)
        # hot rewrite config vfd_ip -> localhost (hostname resolves IPv4 + triggers running service restart)
        time.sleep(0.05)
        hot_cfg["vfd_ip"] = "localhost"
        hot_cfg_path.write_text(json.dumps(hot_cfg, ensure_ascii=False, indent=2), encoding="utf-8")
        hb_restart = wait_hb2(lambda hb: hb["svc"] == 3 and hb["running"] and hb["pid"] > 0 and
                              pid1 > 0 and hb["pid"] != pid1, timeout=6.0)
        pid2 = hb_restart["pid"] if hb_restart else 0
        if pid2:
            child_pids.add(pid2)
        old_gone = wait_for(lambda: not pid_alive(pid1), timeout=3.0) if pid1 else False
        check("COMP-03 tray: config hot reload (vfd_ip 127.0.0.1 -> localhost) restarts running service with new PID + IPv4 DNS",
              pid1 > 0 and pid2 > 0 and pid2 != pid1 and bool(old_gone) and pid_alive(pid2),
              "pid1={} pid2={} old_gone={} ipv4_hb={}".format(pid1, pid2, old_gone, len(hbs2)))
        try:
            rc2 = tray_proc2.wait(timeout=14.0)
        except subprocess.TimeoutExpired:
            tray_proc2.kill()
            rc2 = -99
        cleanup2 = True
        for pid in [pid1, pid2]:
            if pid and not wait_for(lambda p=pid: not pid_alive(p), timeout=3.5):
                cleanup2 = False
        check("COMP-03 tray: hot-reload smoke exits 0 with 0 residual child processes",
              rc2 == 0 and cleanup2 and all((not pid_alive(p)) for p in [pid1, pid2] if p),
              "rc={} pid1_alive={} pid2_alive={}".format(rc2, pid_alive(pid1), pid_alive(pid2)))
        hot_log_tail = ""
        if log_path.exists():
            with open(log_path, "r", encoding="utf-8", errors="replace") as f:
                hot_log_tail = f.read()
        check("COMP-03 tray: log records config hot reload + running service restart",
              "配置已重读: vfd_ip -> localhost" in hot_log_tail and
              "目标地址已变更，重启受管子服务 svc=3" in hot_log_tail)
        check("COMP-07 tray: background DNS worker resolves hot-reloaded localhost to IPv4 without blocking heartbeat loop",
              "已解析目标 localhost -> 127.0.0.1" in hot_log_tail,
              "log_has_localhost_resolve={}".format("已解析目标 localhost -> 127.0.0.1" in hot_log_tail))

        # ---------------- 4) rerun selfcheck_companion.py ----------------
        env = os.environ.copy()
        env["PYTHONIOENCODING"] = "utf-8"
        rcomp = subprocess.run([sys.executable, str(ROOT / "tests" / "selfcheck_companion.py")],
                               cwd=str(ROOT), env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               text=True, encoding="utf-8", errors="replace", timeout=90)
        check("tests/selfcheck_companion.py still all PASS",
              rcomp.returncode == 0 and "0 failed" in (rcomp.stdout or ""),
              (rcomp.stdout or "").strip().splitlines()[-1] if rcomp.stdout else "")

        # ---------------- 5) zero-mod repos + credential scan ----------------
        manifest = json.loads((ROOT / "tests" / "repo_baseline.json").read_text(encoding="utf-8"))
        cur_fw = snapshot_tree(FIRMWARE_DIR)
        cur_ui = snapshot_tree(ROOT.parent / "ui_preview")
        cur_old = snapshot_tree(OLD_REPO_DIR) if OLD_REPO_DIR.is_dir() else {}
        fw_changed = [k for k in set(cur_fw) | set(manifest.get("firmware", {}))
                      if cur_fw.get(k) != manifest.get("firmware", {}).get(k)]
        ui_changed = [k for k in set(cur_ui) | set(manifest.get("ui_preview", {}))
                      if cur_ui.get(k) != manifest.get("ui_preview", {}).get(k)]
        old_changed = [k for k in set(cur_old) | set(manifest.get("old_repo", {}))
                       if cur_old.get(k) != manifest.get("old_repo", {}).get(k)] if OLD_REPO_DIR.is_dir() else []
        check("firmware/ zero modifications vs task baseline ({} files)".format(len(cur_fw)),
              len(fw_changed) == 0, "changed={}".format(fw_changed[:5]))
        if manifest.get("ui_preview") is not None:
            check("ui_preview/ zero modifications vs task baseline ({} files)".format(len(cur_ui)),
                  len(ui_changed) == 0, "changed={}".format(ui_changed[:5]))
        check("old reference repo zero modifications vs task baseline ({} files)".format(len(cur_old)),
              len(old_changed) == 0, "changed={}".format(old_changed[:5]))

        bad_secret = []
        secret_re = re.compile(
            r"(?i)(sessdata|openid|authcode|accesstoken|refresh_token)\s*[=:]\s*[\"']?[A-Za-z0-9_\-\.]{8,}")
        for f in ROOT.rglob("*"):
            if f.is_file() and f.suffix.lower() in (".py", ".json", ".md", ".js", ".bat", ".txt", ".cs", ".ps1"):
                if f.name == "repo_baseline.json":
                    continue
                try:
                    txt = f.read_text(encoding="utf-8", errors="replace")
                except Exception:
                    continue
                if secret_re.search(txt):
                    bad_secret.append(str(f.relative_to(ROOT)))
        check("Credential scan: 0 real-looking openid/authCode/SESSDATA/token in companion files",
              len(bad_secret) == 0, ",".join(bad_secret))
    finally:
        for _p in (tray_proc, tray_proc2):
            if _p is not None and _p.poll() is None:
                try:
                    _p.kill()
                    _p.wait(timeout=3)
                except Exception:
                    pass
        for pid in child_pids:
            if pid_alive(pid):
                try:
                    subprocess.run(["taskkill", "/PID", str(pid), "/T", "/F"],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=3)
                except Exception:
                    pass
        for _sk in (sock, sock2):
            try:
                if _sk is not None:
                    _sk.close()
            except Exception:
                pass
        shutil.rmtree(tmp, ignore_errors=True)

    print("\n==== COMP-02/03 tray self-check: {} passed, {} failed ====".format(passed, failed))
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
