// ============================================================================
// VFD_Companion_Tray.cs — GP1247AI V4.0 zero-console 3-in-1 system tray daemon
// Build: csc /target:winexe /optimize+ /out:VFD_Companion_Tray.exe src\VFD_Companion_Tray.cs
//        /r:System.Windows.Forms.dll /r:System.Drawing.dll /r:System.Core.dll
// Services managed (UDP 4211 remote switch matches FW-11 offload_link.cpp):
//   svc=1 PC performance monitor  (services/pc_monitor_sender.py -> UDP 4210)
//   svc=2 Audio spectrum / lyrics (services/vfd_audio_sender.exe -> UDP 4214)
//   svc=3 Universal notification  (vfd_companion.py -> /api/notify)
// Protocol: PKT_AGENT_HB(0x20) 20B every 2s + on state change, PKT_AGENT_CMD(0x21) 11B.
// ============================================================================
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows.Forms;
using Microsoft.Win32;

namespace VfdCompanionTray
{
    internal static class Proto
    {
        public const int VfdPort = 4211;
        public const byte PktAgentHb = 0x20;
        public const byte PktAgentCmd = 0x21;
        public const byte SvcPcmon = 1;
        public const byte SvcAudio = 2;
        public const byte SvcNotify = 3;

        public static byte Crc8(byte[] data, int offset, int len)
        {
            byte crc = 0;
            for (int i = 0; i < len; ++i)
            {
                crc ^= data[offset + i];
                for (int b = 0; b < 8; ++b)
                {
                    crc = (crc & 0x80) != 0 ? (byte)((crc << 1) ^ 0x07) : (byte)(crc << 1);
                }
            }
            return crc;
        }

        // 20 bytes: AA 55 20 0E 00 | svc running replyPort(2) pid(4) flags seq epoch(4) | crc8
        public static byte[] BuildHeartbeat(byte svcId, bool running, ushort replyPort, uint childPid,
                                            byte flags, byte seq, uint unixEpoch)
        {
            byte[] p = new byte[20];
            p[0] = 0xAA;
            p[1] = 0x55;
            p[2] = PktAgentHb;
            p[3] = 14;
            p[4] = 0;
            p[5] = svcId;
            p[6] = running ? (byte)1 : (byte)0;
            p[7] = (byte)(replyPort & 0xFF);
            p[8] = (byte)((replyPort >> 8) & 0xFF);
            p[9] = (byte)(childPid & 0xFF);
            p[10] = (byte)((childPid >> 8) & 0xFF);
            p[11] = (byte)((childPid >> 16) & 0xFF);
            p[12] = (byte)((childPid >> 24) & 0xFF);
            p[13] = flags;
            p[14] = seq;
            p[15] = (byte)(unixEpoch & 0xFF);
            p[16] = (byte)((unixEpoch >> 8) & 0xFF);
            p[17] = (byte)((unixEpoch >> 16) & 0xFF);
            p[18] = (byte)((unixEpoch >> 24) & 0xFF);
            p[19] = Crc8(p, 2, 17);
            return p;
        }

        // 11 bytes: AA 55 21 05 00 | svc cmd seqL seqH 5A | crc8(pkt[2..9])
        public static bool ParseCommand(byte[] pkt, int len, out byte svcId, out byte cmd, out ushort seq)
        {
            svcId = 0;
            cmd = 0;
            seq = 0;
            if (pkt == null || len != 11) return false;
            if (pkt[0] != 0xAA || pkt[1] != 0x55 || pkt[2] != PktAgentCmd) return false;
            if (pkt[3] != 5 || pkt[4] != 0 || pkt[9] != 0x5A) return false;
            if (Crc8(pkt, 2, 8) != pkt[10]) return false;
            if (pkt[5] < SvcPcmon || pkt[5] > SvcNotify) return false;
            svcId = pkt[5];
            cmd = pkt[6];
            seq = (ushort)(pkt[7] | (pkt[8] << 8));
            return true;
        }
    }

    internal sealed class TrayArgs
    {
        public string ConfigPath = null;
        public string TargetHost = null;
        public int TargetPort = 0;
        public int ReplyPort = 4212;
        public int SmokeSec = 0;
        public bool DryRun = false;
        public bool SmokeUdp = false;
        public bool Headless = false;
    }

    internal static class ConfigStore
    {
        public const string DefaultIp = "vfd.local";

        public static void EnsureConfig(string path, string appDir, Action<string> log)
        {
            try
            {
                if (File.Exists(path)) return;
                Directory.CreateDirectory(Path.GetDirectoryName(path));
                string example = Path.Combine(appDir, "config.example.json");
                if (File.Exists(example))
                {
                    File.Copy(example, path);
                    if (log != null) log("已从 config.example.json 引导生成 " + Path.GetFileName(path));
                }
                else
                {
                    File.WriteAllText(path,
                        "{\n  \"vfd_ip\": \"" + DefaultIp + "\",\n  \"timeout_sec\": 3.0\n}\n",
                        new UTF8Encoding(false));
                    if (log != null) log("未找到模板，已写入最小 config.json");
                }
            }
            catch (Exception ex)
            {
                if (log != null) log("引导生成 config.json 失败: " + ex.Message);
            }
        }

        public static string ReadVfdIp(string path)
        {
            try
            {
                if (!File.Exists(path)) return DefaultIp;
                string text = File.ReadAllText(path, Encoding.UTF8);
                Match m = Regex.Match(text, "\"vfd_ip\"\\s*:\\s*\"([^\"]*)\"");
                if (m.Success)
                {
                    string ip = m.Groups[1].Value.Trim();
                    // FW-COMP-03: accept http://ip, https://ip:port, ip:port and plain host (align common.py)
                    if (ip.StartsWith("http://", StringComparison.OrdinalIgnoreCase)) ip = ip.Substring(7);
                    else if (ip.StartsWith("https://", StringComparison.OrdinalIgnoreCase)) ip = ip.Substring(8);
                    int slash = ip.IndexOf('/');
                    if (slash >= 0) ip = ip.Substring(0, slash);
                    int colon = ip.IndexOf(':');
                    if (colon > 0 && ip.IndexOf(':', colon + 1) < 0)
                    {
                        string portPart = ip.Substring(colon + 1);
                        int portNum;
                        if (int.TryParse(portPart, out portNum) && portNum > 0 && portNum <= 65535)
                            ip = ip.Substring(0, colon);
                    }
                    if (ValidateHost(ip)) return ip;
                }
            }
            catch { }
            return DefaultIp;
        }

        public static bool ValidateHost(string host)
        {
            if (string.IsNullOrEmpty(host)) return false;
            if (host.Length > 80) return false;
            return Regex.IsMatch(host, @"^[A-Za-z0-9_\-\.]+$");
        }
    }

    internal static class PythonFinder
    {
        private static readonly object _lock = new object();
        private static string _cached = null;

        private static ProcessStartInfo HiddenPsi(string file, string args)
        {
            ProcessStartInfo psi = new ProcessStartInfo();
            psi.FileName = file;
            psi.Arguments = args;
            psi.UseShellExecute = false;
            psi.CreateNoWindow = true;
            psi.WindowStyle = ProcessWindowStyle.Hidden;
            psi.RedirectStandardOutput = true;
            psi.RedirectStandardError = true;
            psi.StandardOutputEncoding = Encoding.UTF8;
            psi.StandardErrorEncoding = Encoding.UTF8;
            return psi;
        }

        // FW-COMP-03: asynchronous stdout/stderr drain + strict WaitForExit(timeoutMs) + Kill on timeout.
        // Never blocks on ReadToEnd() before waiting (prevents pipe deadlock on chatty/stuck probes).
        private static bool RunHidden(string file, string args, int timeoutMs, out string stdout, out int exitCode)
        {
            stdout = null;
            exitCode = -1;
            try
            {
                ProcessStartInfo psi = HiddenPsi(file, args);
                using (Process p = Process.Start(psi))
                {
                    if (p == null) return false;
                    StringBuilder so = new StringBuilder();
                    StringBuilder se = new StringBuilder();
                    object ioLock = new object();
                    p.OutputDataReceived += delegate(object st, DataReceivedEventArgs e)
                    {
                        if (e.Data != null) { lock (ioLock) { so.AppendLine(e.Data); } }
                    };
                    p.ErrorDataReceived += delegate(object st, DataReceivedEventArgs e)
                    {
                        if (e.Data != null) { lock (ioLock) { se.AppendLine(e.Data); } }
                    };
                    p.BeginOutputReadLine();
                    p.BeginErrorReadLine();
                    bool exited = p.WaitForExit(timeoutMs);
                    if (!exited)
                    {
                        try { p.Kill(); } catch { }
                        try { p.WaitForExit(500); } catch { }
                        return false;
                    }
                    // Flush async readers after observed exit.
                    try { p.WaitForExit(); } catch { }
                    lock (ioLock) { stdout = so.ToString(); }
                    exitCode = p.ExitCode;
                    return true;
                }
            }
            catch { return false; }
        }

        private static string RunCapture(string file, string args, int timeoutMs)
        {
            string stdout;
            int exitCode;
            if (!RunHidden(file, args, timeoutMs, out stdout, out exitCode)) return null;
            return exitCode == 0 ? stdout : null;
        }

        private static int RunExit(string file, string args, int timeoutMs)
        {
            string stdout;
            int exitCode;
            if (!RunHidden(file, args, timeoutMs, out stdout, out exitCode)) return -1;
            return exitCode;
        }

        private static readonly string[] VerifyArgs = new string[] {
            "-c \"import sys; sys.exit(0 if sys.version_info[0]==3 else 1)\""
        };

        private static bool TryCandidate(string path, Action<string> log)
        {
            if (string.IsNullOrEmpty(path)) return false;
            path = path.Trim().Trim('"');
            if (path.Length == 0) return false;
            // Never accept the Microsoft Store WindowsApps stub shell.
            if (path.IndexOf("WindowsApps", StringComparison.OrdinalIgnoreCase) >= 0) return false;
            if (!File.Exists(path)) return false;
            int rc = RunExit(path, VerifyArgs[0], 3000);
            if (rc != 0) return false;
            _cached = path;
            if (log != null) log("探测到真实 Python 3: " + path);
            return true;
        }

        // Priority identical to start_companion.bat:
        // VFD_PYTHON -> py -3 -> PATH non-WindowsApps python.exe ->
        // %USERPROFILE%\.dsh\...\python.exe -> %USERPROFILE%\.platformio\python3\python.exe ->
        // %LOCALAPPDATA%\Programs\Python\Python3*\python.exe
        public static string Find(Action<string> log, bool forceRefresh)
        {
            lock (_lock)
            {
                if (!forceRefresh && !string.IsNullOrEmpty(_cached) && File.Exists(_cached))
                {
                    if (TryCandidate(_cached, null)) return _cached;
                    _cached = null;
                }
                _cached = null;

                string envPy = Environment.GetEnvironmentVariable("VFD_PYTHON");
                if (TryCandidate(envPy, log)) return _cached;

                string pyOut = RunCapture("py", "-3 -c \"import sys; print(sys.executable)\"", 3000);
                if (!string.IsNullOrEmpty(pyOut))
                {
                    string[] lines = pyOut.Split(new char[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries);
                    if (lines.Length > 0 && TryCandidate(lines[0], log)) return _cached;
                }

                string pathEnv = Environment.GetEnvironmentVariable("PATH") ?? "";
                string[] dirs = pathEnv.Split(';');
                for (int i = 0; i < dirs.Length; ++i)
                {
                    string d = dirs[i].Trim().Trim('"');
                    if (d.Length == 0) continue;
                    if (d.IndexOf("WindowsApps", StringComparison.OrdinalIgnoreCase) >= 0) continue;
                    string cand = Path.Combine(d, "python.exe");
                    if (TryCandidate(cand, log)) return _cached;
                }

                string userProf = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
                if (TryCandidate(Path.Combine(userProf, ".dsh\\dsh-runtimes\\dsh-primary-runtime\\dependencies\\python\\python.exe"), log))
                    return _cached;
                if (TryCandidate(Path.Combine(userProf, ".platformio\\python3\\python.exe"), log))
                    return _cached;

                string local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
                string pyRoot = Path.Combine(local, "Programs\\Python");
                try
                {
                    if (Directory.Exists(pyRoot))
                    {
                        string[] pyDirs = Directory.GetDirectories(pyRoot, "Python3*");
                        Array.Sort(pyDirs);
                        Array.Reverse(pyDirs);
                        for (int i = 0; i < pyDirs.Length; ++i)
                        {
                            if (TryCandidate(Path.Combine(pyDirs[i], "python.exe"), log)) return _cached;
                        }
                    }
                }
                catch { }
                if (log != null) log("未找到可用的真实 Python 3（已跳过 WindowsApps 假壳），通知监听与 PC 监控暂不可用");
                return null;
            }
        }

        public static void Invalidate() { lock (_lock) { _cached = null; } }
    }

    internal sealed class ServiceState
    {
        public byte SvcId;
        public string Key;
        public string Name;
        public Process Proc = null;
        public Process AuxProc = null; // FW-COMP-04: audio lyric sidecar smtc_lyrics.py (same Job)
        public IntPtr Job = IntPtr.Zero;
        public readonly object StartLock = new object(); // FW-COMP-03: serialize per-service start
        // COMP-08: exit observability (ExitCode + uptime + stderr tail) & sidecar backoff restart
        public readonly object StderrLock = new object();
        public readonly Queue<string> ProcStderrTail = new Queue<string>();
        public readonly Queue<string> AuxStderrTail = new Queue<string>();
        public DateTime ProcStartedUtc = DateTime.MinValue;
        public DateTime AuxStartedUtc = DateTime.MinValue;
        public int ProcExitLogged = 0;
        public int AuxExitLogged = 0;
        public bool Stopping = false;
        public string AuxFile = null;
        public string AuxArgs = null;
        public int AuxRetryCount = 0;
        public DateTime AuxRetryAfterUtc = DateTime.MinValue;

        public void ResetProcTelemetry()
        {
            lock (StderrLock) { ProcStderrTail.Clear(); }
            ProcStartedUtc = DateTime.UtcNow;
            Interlocked.Exchange(ref ProcExitLogged, 0);
        }

        public void ResetAuxTelemetry()
        {
            lock (StderrLock) { AuxStderrTail.Clear(); }
            AuxStartedUtc = DateTime.UtcNow;
            Interlocked.Exchange(ref AuxExitLogged, 0);
        }

        public void RecordStderr(bool isAux, string line)
        {
            if (string.IsNullOrEmpty(line)) return;
            lock (StderrLock)
            {
                Queue<string> q = isAux ? AuxStderrTail : ProcStderrTail;
                q.Enqueue(line.Length > 200 ? line.Substring(0, 200) : line);
                while (q.Count > 8) q.Dequeue();
            }
        }

        public string GetStderrSummary(bool isAux)
        {
            lock (StderrLock)
            {
                Queue<string> q = isAux ? AuxStderrTail : ProcStderrTail;
                if (q.Count == 0) return "(无 stderr)";
                string s = string.Join(" | ", q.ToArray());
                return s.Length > 360 ? s.Substring(s.Length - 360) : s;
            }
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        public static extern IntPtr CreateJobObject(IntPtr lpJobAttributes, string lpName);
        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern bool SetInformationJobObject(IntPtr hJob, int infoClass, IntPtr lpInfo, uint cbInfoLen);
        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern bool AssignProcessToJobObject(IntPtr hJob, IntPtr hProcess);
        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern bool CloseHandle(IntPtr hObject);

        [StructLayout(LayoutKind.Sequential)]
        public struct JOBOBJECT_BASIC_LIMIT_INFORMATION
        {
            public long PerProcessUserTimeLimit;
            public long PerJobUserTimeLimit;
            public uint LimitFlags;
            public UIntPtr MinimumWorkingSetSize;
            public UIntPtr MaximumWorkingSetSize;
            public uint ActiveProcessLimit;
            public UIntPtr Affinity;
            public uint PriorityClass;
            public uint SchedulingClass;
        }

        [StructLayout(LayoutKind.Sequential)]
        public struct IO_COUNTERS
        {
            public ulong ReadOperationCount, WriteOperationCount, OtherOperationCount;
            public ulong ReadTransferCount, WriteTransferCount, OtherTransferCount;
        }

        [StructLayout(LayoutKind.Sequential)]
        public struct JOBOBJECT_EXTENDED_LIMIT_INFORMATION
        {
            public JOBOBJECT_BASIC_LIMIT_INFORMATION BasicLimitInformation;
            public IO_COUNTERS IoInfo;
            public UIntPtr ProcessMemoryLimit;
            public UIntPtr JobMemoryLimit;
            public UIntPtr PeakProcessMemoryUsed;
            public UIntPtr PeakJobMemoryUsed;
        }

        public static IntPtr CreateKillJob()
        {
            try
            {
                IntPtr h = CreateJobObject(IntPtr.Zero, null);
                if (h == IntPtr.Zero) return IntPtr.Zero;
                JOBOBJECT_EXTENDED_LIMIT_INFORMATION info = new JOBOBJECT_EXTENDED_LIMIT_INFORMATION();
                info.BasicLimitInformation.LimitFlags = 0x2000; // KILL_ON_JOB_CLOSE
                int sz = Marshal.SizeOf(typeof(JOBOBJECT_EXTENDED_LIMIT_INFORMATION));
                IntPtr ptr = Marshal.AllocHGlobal(sz);
                try
                {
                    Marshal.StructureToPtr(info, ptr, false);
                    if (SetInformationJobObject(h, 9, ptr, (uint)sz)) return h;
                    CloseHandle(h);
                    return IntPtr.Zero;
                }
                finally { Marshal.FreeHGlobal(ptr); }
            }
            catch { return IntPtr.Zero; }
        }
    }

    internal sealed class TrayCore
    {
        private readonly string _appDir;
        private readonly string _configPath;
        private readonly string _logPath;
        private readonly string _servicesDir;
        private readonly TrayArgs _args;
        private readonly object _logLock = new object();
        private readonly object _procLock = new object();
        private readonly object _netLock = new object();
        private readonly object _cfgLock = new object();
        private readonly object _dnsLock = new object(); // FW-COMP-03: protect DNS resolution state
        private readonly ServiceState[] _svc = new ServiceState[4];
        private UdpClient _udp;
        private int _replyPort = 0;
        private volatile bool _stop = false;
        private volatile bool _isShutdown = false;
        private Thread _worker;
        private Thread _dnsWorker;
        private readonly ManualResetEvent _dnsWake = new ManualResetEvent(false);
        private bool _dnsInFlight = false;
        private volatile string _targetHost;
        private int _targetPort;
        private IPAddress _targetIp;
        private string _resolvedHost;
        private DateTime _lastDnsTry = DateTime.MinValue;
        private DateTime _lastDnsOk = DateTime.MinValue;
        private DateTime _lastHb = DateTime.MinValue;
        private DateTime _lastCfgCheck = DateTime.MinValue;
        private DateTime _lastCfgWrite = DateTime.MinValue;
        private string _lastCfgText = null;
        private readonly byte[] _hbSeq = new byte[4];
        private readonly ushort[] _lastCmdSeq = new ushort[4];
        private readonly DateTime[] _lastCmdTime = new DateTime[4];
        private bool _dnsErrorLogged = false;
        private volatile string _legacyAgentWarning = null;

        public string AppDir { get { return _appDir; } }
        public string ConfigPath { get { return _configPath; } }
        public string LogPath { get { return _logPath; } }
        public string TargetHost { get { return _targetHost; } }
        public int ReplyPort { get { return _replyPort; } }
        public string LegacyAgentWarning { get { return _legacyAgentWarning; } }

        public TrayCore(string appDir, string configPath, TrayArgs args)
        {
            _appDir = appDir;
            _configPath = configPath;
            _logPath = Path.Combine(appDir, "companion_tray.log");
            _servicesDir = Path.Combine(appDir, "services");
            _args = args;
            _targetHost = !string.IsNullOrEmpty(args.TargetHost) ? args.TargetHost : ConfigStore.ReadVfdIp(configPath);
            _targetPort = args.TargetPort > 0 ? args.TargetPort : Proto.VfdPort;
            ServiceState s1 = new ServiceState(); s1.SvcId = Proto.SvcPcmon; s1.Key = "pcmon"; s1.Name = "PC 性能监控";
            ServiceState s2 = new ServiceState(); s2.SvcId = Proto.SvcAudio; s2.Key = "audio"; s2.Name = "音频频谱 / 歌词";
            ServiceState s3 = new ServiceState(); s3.SvcId = Proto.SvcNotify; s3.Key = "notify"; s3.Name = "通用通知监听";
            _svc[Proto.SvcPcmon] = s1;
            _svc[Proto.SvcAudio] = s2;
            _svc[Proto.SvcNotify] = s3;
        }

        public void Log(string msg)
        {
            string line = "[" + DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss") + "] " + msg;
            lock (_logLock)
            {
                try
                {
                    Directory.CreateDirectory(_appDir);
                    File.AppendAllText(_logPath, line + "\r\n", new UTF8Encoding(false));
                }
                catch { }
            }
        }

        public void EnsureConfig()
        {
            ConfigStore.EnsureConfig(_configPath, _appDir, Log);
        }

        private string GetStatusText()
        {
            int running = 0;
            for (int i = 1; i <= 3; ++i)
            {
                if (IsRunning((byte)i)) running++;
            }
            string state = running > 0 ? ("运行中(" + running + ")") : "待命中";
            return "状态: " + state + " · 目标 " + _targetHost;
        }

        public string StatusText { get { return GetStatusText(); } }
        public bool IsServiceRunning(byte svc) { return IsRunning(svc); }

        public bool IsRunning(byte svcId)
        {
            if (svcId < 1 || svcId > 3) return false;
            ServiceState st = _svc[svcId];
            lock (_procLock)
            {
                if (st == null || st.Proc == null) return false;
                try { return !st.Proc.HasExited; } catch { return false; }
            }
        }

        public int GetChildPid(byte svcId)
        {
            if (svcId < 1 || svcId > 3) return 0;
            ServiceState st = _svc[svcId];
            lock (_procLock)
            {
                if (st == null || st.Proc == null) return 0;
                try { return st.Proc.HasExited ? 0 : st.Proc.Id; } catch { return 0; }
            }
        }

        private static ProcessStartInfo HiddenPsi(string file, string args, string workDir)
        {
            ProcessStartInfo psi = new ProcessStartInfo();
            psi.FileName = file;
            psi.Arguments = args;
            psi.WorkingDirectory = workDir;
            psi.UseShellExecute = false;
            psi.CreateNoWindow = true;
            psi.WindowStyle = ProcessWindowStyle.Hidden;
            psi.RedirectStandardOutput = true;
            psi.RedirectStandardError = true;
            psi.StandardOutputEncoding = Encoding.UTF8;
            psi.StandardErrorEncoding = Encoding.UTF8;
            return psi;
        }

        public bool StartService(byte svcId)
        {
            if (svcId < 1 || svcId > 3) return false;
            ServiceState st = _svc[svcId];
            // FW-COMP-03: per-service starting gate prevents concurrent double-launch/orphan handles
            lock (st.StartLock)
            {
            lock (_procLock)
            {
                if (st.Proc != null)
                {
                    try { if (!st.Proc.HasExited) return true; } catch { }
                    try { st.Proc.Dispose(); } catch { }
                    st.Proc = null;
                }
            }

            string fileName;
            string args;
            string auxFile = null;
            string auxArgs = null;
            if (svcId == Proto.SvcPcmon)
            {
                // #COMP-09: opportunistically launch vfd_sensors.exe (no UAC loop!) if sensors.json is stale
                try
                {
                    string sensorsExe = Path.Combine(_servicesDir, "vfd_sensors.exe");
                    string sensorsJson = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "VFD_Terminal", "sensors.json");
                    bool needBridge = File.Exists(sensorsExe) &&
                        (!File.Exists(sensorsJson) || (DateTime.UtcNow - File.GetLastWriteTimeUtc(sensorsJson)).TotalSeconds > 10);
                    if (needBridge && Process.GetProcessesByName("vfd_sensors").Length == 0)
                    {
                        var sp = new ProcessStartInfo
                        {
                            FileName = sensorsExe,
                            WorkingDirectory = _servicesDir,
                            UseShellExecute = false,
                            CreateNoWindow = true,
                            WindowStyle = ProcessWindowStyle.Hidden
                        };
                        Process.Start(sp);
                        Log("已尝试后台拉起 vfd_sensors.exe（如无管理员权限将自动依赖 nvidia-smi / WMI 真实探针）");
                    }
                }
                catch (Exception ex)
                {
                    Log("后台拉起 vfd_sensors.exe 跳过：" + ex.Message);
                }
                string py = PythonFinder.Find(Log, false);
                if (py == null) { Log("启动 PC 性能监控失败：未找到真实 Python 3"); return false; }
                string script = Path.Combine(_servicesDir, "pc_monitor_sender.py");
                if (!File.Exists(script)) { Log("缺少 " + script); return false; }
                fileName = py;
                args = "-u \"" + script + "\" --host \"" + _targetHost + "\" --fps 20";
            }
            else if (svcId == Proto.SvcAudio)
            {
                string exe = Path.Combine(_servicesDir, "vfd_audio_sender.exe");
                if (!File.Exists(exe)) { Log("缺少 " + exe); return false; }
                string smtcScript = Path.Combine(_servicesDir, "smtc_lyrics.py");
                string py = PythonFinder.Find(Log, false);
                fileName = exe;
                if (!string.IsNullOrEmpty(py) && File.Exists(smtcScript))
                {
                    // FW-COMP-04: dual-process audio (30FPS WASAPI sender + SMTC/elog/NetEase lyric sidecar)
                    args = "--host \"" + _targetHost + "\" --fps 30 --no-lyrics";
                    auxFile = py;
                    auxArgs = "-u \"" + smtcScript + "\" --host \"" + _targetHost + "\"";
                }
                else
                {
                    // Fallback: sender-only (spectrum, no SMTC lyrics)
                    args = "--host \"" + _targetHost + "\" --fps 30";
                    Log("警告：音频歌词伴随进程未就绪（" + (py == null ? "未找到真实 Python 3" : ("缺少 " + smtcScript)) + "），仅启动频谱发送器");
                }
            }
            else
            {
                string py = PythonFinder.Find(Log, false);
                if (py == null) { Log("启动通用通知监听失败：未找到真实 Python 3"); return false; }
                string script = Path.Combine(_appDir, "vfd_companion.py");
                if (!File.Exists(script)) { Log("缺少 " + script); return false; }
                fileName = py;
                args = "-u \"" + script + "\" --config \"" + _configPath + "\"";
                if (_args.DryRun) args += " --dry-run";
            }

            Process p = null;
            Process aux = null;
            IntPtr job = ServiceState.CreateKillJob();
            try
            {
                st.Stopping = false;
                st.AuxFile = auxFile;
                st.AuxArgs = auxArgs;
                st.AuxRetryCount = 0;
                st.AuxRetryAfterUtc = DateTime.MinValue;
                st.ResetProcTelemetry();
                ProcessStartInfo psi = HiddenPsi(fileName, args, _appDir);
                p = new Process();
                p.StartInfo = psi;
                p.EnableRaisingEvents = true;
                ServiceState captured = st;
                Process capturedProc = p;
                p.OutputDataReceived += delegate(object s, DataReceivedEventArgs e)
                {
                    if (!string.IsNullOrEmpty(e.Data)) Log(captured.Key + " OUT: " + e.Data);
                };
                p.ErrorDataReceived += delegate(object s, DataReceivedEventArgs e)
                {
                    if (!string.IsNullOrEmpty(e.Data))
                    {
                        captured.RecordStderr(false, e.Data);
                        Log(captured.Key + " ERR: " + e.Data);
                    }
                };
                p.Exited += delegate(object s, EventArgs e)
                {
                    OnServiceExited(captured, capturedProc);
                };
                p.Start();
                if (job != IntPtr.Zero)
                {
                    try { ServiceState.AssignProcessToJobObject(job, p.Handle); } catch { }
                }
                p.BeginOutputReadLine();
                p.BeginErrorReadLine();
                if (auxFile != null)
                {
                    aux = LaunchAuxProcess(captured, job, auxFile, auxArgs);
                }
            }
            catch (Exception ex)
            {
                Log("启动 " + st.Name + " 失败: " + ex.Message);
                if (aux != null)
                {
                    try { if (!aux.HasExited) aux.Kill(); } catch { }
                    try { aux.WaitForExit(500); } catch { }
                    try { aux.Dispose(); } catch { }
                }
                if (job != IntPtr.Zero) { try { ServiceState.CloseHandle(job); } catch { } }
                try { if (p != null) p.Dispose(); } catch { }
                return false;
            }

            bool duplicate = false;
            lock (_procLock)
            {
                if (st.Proc != null)
                {
                    try { if (!st.Proc.HasExited) duplicate = true; } catch { }
                }
                if (!duplicate)
                {
                    st.Proc = p;
                    st.AuxProc = aux;
                    st.Job = job;
                }
            }
            if (duplicate)
            {
                // Another thread already mounted a live service: destroy this duplicate process + aux + Job immediately.
                Log("启动 " + st.Name + " 检测到并发双开，已销毁重复实例");
                TerminateAndDispose(p, null);
                TerminateAndDispose(aux, null);
                if (job != IntPtr.Zero) { try { ServiceState.CloseHandle(job); } catch { } }
                return true;
            }
            int pid = 0;
            try { pid = p.Id; } catch { }
            int auxPid = 0;
            try { if (aux != null) auxPid = aux.Id; } catch { }
            Log("开始 " + st.Name + " (svc=" + svcId + ", PID=" + pid + (aux != null ? (", auxPID=" + auxPid) : "") + ", target=" + _targetHost + ")");
            SendHeartbeatsNow();
            return true;
            }
        }

        private void TerminateAndDispose(Process proc, string label)
        {
            if (proc == null) return;
            int pid = 0;
            try { if (!proc.HasExited) pid = proc.Id; } catch { }
            if (pid != 0)
            {
                try
                {
                    string comspec = Environment.GetEnvironmentVariable("COMSPEC");
                    if (string.IsNullOrEmpty(comspec)) comspec = "cmd.exe";
                    ProcessStartInfo psi = HiddenPsi(comspec, "/c taskkill /PID " + pid + " /T /F", _appDir);
                    psi.RedirectStandardOutput = false;
                    psi.RedirectStandardError = false;
                    using (Process tk = Process.Start(psi))
                    {
                        if (tk != null) tk.WaitForExit(800);
                    }
                }
                catch { }
                try { if (!proc.HasExited) proc.Kill(); } catch { }
                try { proc.WaitForExit(600); } catch { }
            }
            try { proc.Dispose(); } catch { }
            if (!string.IsNullOrEmpty(label) && pid != 0) Log(label + " (PID=" + pid + ")");
        }

        private static string FormatExitCode(Process proc)
        {
            if (proc == null) return "unknown";
            try
            {
                if (!proc.HasExited) return "running";
                int code = proc.ExitCode;
                return code.ToString() + " (0x" + code.ToString("X8") + ")";
            }
            catch { return "unknown"; }
        }

        private static int SafePid(Process proc)
        {
            if (proc == null) return 0;
            try { return proc.Id; } catch { return 0; }
        }

        private static readonly int[] AuxBackoffSec = new int[] { 3, 10, 30 };

        private Process LaunchAuxProcess(ServiceState st, IntPtr job, string auxFile, string auxArgs)
        {
            Process aux = null;
            try
            {
                SanitizeProcessEnvDuplicates();
                st.ResetAuxTelemetry();
                ProcessStartInfo apsi = HiddenPsi(auxFile, auxArgs, _appDir);
                apsi.EnvironmentVariables["PYTHONIOENCODING"] = "utf-8";
                aux = new Process();
                aux.StartInfo = apsi;
                aux.EnableRaisingEvents = true;
                ServiceState captured = st;
                Process capturedAux = aux;
                aux.OutputDataReceived += delegate(object s, DataReceivedEventArgs e)
                {
                    if (!string.IsNullOrEmpty(e.Data)) Log("smtc OUT: " + e.Data);
                };
                aux.ErrorDataReceived += delegate(object s, DataReceivedEventArgs e)
                {
                    if (!string.IsNullOrEmpty(e.Data))
                    {
                        captured.RecordStderr(true, e.Data);
                        Log("smtc ERR: " + e.Data);
                    }
                };
                aux.Exited += delegate(object s, EventArgs e)
                {
                    OnAuxExited(captured, capturedAux);
                };
                aux.Start();
                // Bind BOTH sender and lyric sidecar to the same KILL_ON_JOB_CLOSE job -> 0 zombies
                if (job != IntPtr.Zero)
                {
                    try { ServiceState.AssignProcessToJobObject(job, aux.Handle); } catch { }
                }
                aux.BeginOutputReadLine();
                aux.BeginErrorReadLine();
                return aux;
            }
            catch (Exception aex)
            {
                Log("启动 smtc_lyrics.py 失败（继续仅频谱）: " + aex.Message);
                try { if (aux != null && !aux.HasExited) aux.Kill(); } catch { }
                try { if (aux != null) aux.WaitForExit(500); } catch { }
                try { if (aux != null) aux.Dispose(); } catch { }
                return null;
            }
        }

        private void OnAuxExited(ServiceState st, Process aux)
        {
            bool shouldLog = false;
            bool mainAlive = false;
            bool stopping = false;
            int retryCount = 0;
            lock (_procLock)
            {
                if (st.AuxProc == aux && aux != null)
                {
                    if (Interlocked.Exchange(ref st.AuxExitLogged, 1) == 0) shouldLog = true;
                    st.AuxProc = null;
                    stopping = st.Stopping || _isShutdown;
                    if (st.Proc != null)
                    {
                        try { mainAlive = !st.Proc.HasExited; } catch { mainAlive = false; }
                    }
                    if (mainAlive && !stopping && !string.IsNullOrEmpty(st.AuxFile))
                    {
                        if (st.AuxRetryCount < AuxBackoffSec.Length)
                        {
                            int delay = AuxBackoffSec[st.AuxRetryCount];
                            st.AuxRetryCount++;
                            retryCount = st.AuxRetryCount;
                            st.AuxRetryAfterUtc = DateTime.UtcNow.AddSeconds(delay);
                        }
                    }
                }
            }
            if (!shouldLog) return;
            double upSec = st.AuxStartedUtc == DateTime.MinValue ? 0.0 : Math.Max(0.0, (DateTime.UtcNow - st.AuxStartedUtc).TotalSeconds);
            string codeStr = FormatExitCode(aux);
            int auxPid = SafePid(aux);
            string errSum = st.GetStderrSummary(true);
            string retryNote = (mainAlive && !stopping)
                ? (retryCount > 0 ? ("；音频频谱继续运行，将于 " + AuxBackoffSec[retryCount - 1] + "s 后第 " + retryCount + "/" + AuxBackoffSec.Length + " 次重拉歌词") : "；音频频谱继续运行，歌词已达重试上限")
                : "";
            Log("smtc_lyrics 已退出 (PID=" + auxPid + ", ExitCode=" + codeStr + ", uptime=" + upSec.ToString("F1") + "s, stderr=" + errSum + ")" + retryNote);
            try { aux.Dispose(); } catch { }
        }

        private void OnServiceExited(ServiceState st, Process p)
        {
            bool changed = false;
            bool stopping = false;
            Process auxDead = null;
            IntPtr job = IntPtr.Zero;
            lock (_procLock)
            {
                if (st.Proc == p)
                {
                    st.Proc = null;
                    auxDead = st.AuxProc;
                    st.AuxProc = null;
                    st.AuxRetryAfterUtc = DateTime.MinValue;
                    job = st.Job;
                    st.Job = IntPtr.Zero;
                    stopping = st.Stopping || _isShutdown;
                    changed = (Interlocked.Exchange(ref st.ProcExitLogged, 1) == 0);
                }
            }
            if (changed)
            {
                double upSec = st.ProcStartedUtc == DateTime.MinValue ? 0.0 : Math.Max(0.0, (DateTime.UtcNow - st.ProcStartedUtc).TotalSeconds);
                string codeStr = FormatExitCode(p);
                int pid = SafePid(p);
                string errSum = st.GetStderrSummary(false);
                // Explicit aux cleanup first (captures PID/log), then closing Job kills any remaining tree -> 0 zombies.
                if (auxDead != null) TerminateAndDispose(auxDead, "清理音频歌词伴随进程");
                if (job != IntPtr.Zero) { try { ServiceState.CloseHandle(job); } catch { } }
                string legacyHint = "";
                if (!stopping && st.SvcId == Proto.SvcAudio)
                {
                    try
                    {
                        Process[] oldAgents = Process.GetProcessesByName("vfd_companion_agent");
                        if (oldAgents != null && oldAgents.Length > 0)
                        {
                            legacyHint = "；警告：检测到旧版 vfd_companion_agent.exe 正在运行，极可能抢占心跳并跨进程强杀音频子进程";
                            for (int i = 0; i < oldAgents.Length; ++i) { try { oldAgents[i].Dispose(); } catch { } }
                        }
                    }
                    catch { }
                }
                Log(st.Name + " 已退出 (PID=" + pid + ", ExitCode=" + codeStr + ", uptime=" + upSec.ToString("F1") + "s, stderr=" + errSum + ")" + legacyHint);
                try { p.Dispose(); } catch { }
                SendHeartbeatsNow();
            }
        }

        public void StopService(byte svcId)
        {
            if (svcId < 1 || svcId > 3) return;
            ServiceState st = _svc[svcId];
            lock (st.StartLock)
            {
            Process dead;
            Process deadAux;
            IntPtr job;
            lock (_procLock)
            {
                st.Stopping = true;
                st.AuxRetryAfterUtc = DateTime.MinValue;
                st.AuxRetryCount = 0;
                dead = st.Proc;
                deadAux = st.AuxProc;
                st.Proc = null;
                st.AuxProc = null;
                job = st.Job;
                st.Job = IntPtr.Zero;
            }
            // Explicit terminate first (captures PID/log), then closing Job with KILL_ON_JOB_CLOSE cleans any remaining tree.
            if (dead != null) TerminateAndDispose(dead, "停止 " + st.Name);
            if (deadAux != null) TerminateAndDispose(deadAux, "停止 音频歌词伴随进程");
            if (job != IntPtr.Zero)
            {
                try { ServiceState.CloseHandle(job); } catch { }
            }
            SendHeartbeatsNow();
            }
        }

        private void StopAllServices()
        {
            // StopService handles main Proc + AuxProc (audio smtc_lyrics) + Job KILL_ON_JOB_CLOSE tree
            for (byte svc = 1; svc <= 3; ++svc)
            {
                try { StopService(svc); } catch { }
            }
        }

        private IPAddress EnsureTargetIp()
        {
            lock (_dnsLock)
            {
                string host = _targetHost;
                if (string.IsNullOrEmpty(host)) return null;
                IPAddress parsed;
                if (IPAddress.TryParse(host, out parsed))
                    return (parsed.AddressFamily == AddressFamily.InterNetwork) ? parsed : null;
                // FW-COMP-07: heartbeat hot path NEVER calls Dns.GetHostAddresses.
                // Return only the last successfully resolved IPv4 for this exact host.
                return (_resolvedHost == host) ? _targetIp : null;
            }
        }

        // FW-COMP-07: dedicated background DNS refresher, completely decoupled from the
        // 2s heartbeat loop. A failed refresh keeps the last valid IPv4 untouched.
        private void DnsRefreshLoop()
        {
            while (!_stop)
            {
                try { RefreshTargetIpIfDue(); } catch { }
                try
                {
                    _dnsWake.WaitOne(250);
                    _dnsWake.Reset();
                }
                catch { Thread.Sleep(250); }
            }
        }

        private void RefreshTargetIpIfDue()
        {
            string host;
            DateTime now = DateTime.UtcNow;
            lock (_dnsLock)
            {
                host = _targetHost;
                if (string.IsNullOrEmpty(host)) return;
                IPAddress parsed;
                if (IPAddress.TryParse(host, out parsed))
                {
                    if (parsed.AddressFamily == AddressFamily.InterNetwork)
                    {
                        _targetIp = parsed;
                        _resolvedHost = host;
                        _lastDnsOk = now;
                        _lastDnsTry = now;
                        _dnsErrorLogged = false;
                    }
                    return;
                }
                if (_dnsInFlight) return;
                if (_resolvedHost == host && _targetIp != null && (now - _lastDnsOk).TotalSeconds < 30.0) return;
                _dnsInFlight = true;
                _lastDnsTry = now;
            }

            IPAddress pick = null;
            Exception error = null;
            try
            {
                IPAddress[] addrs = Dns.GetHostAddresses(host);
                for (int i = 0; i < addrs.Length; ++i)
                {
                    // FW-COMP-03: pure IPv4 only; never fall back to IPv6 (UdpClient SocketException)
                    if (addrs[i].AddressFamily == AddressFamily.InterNetwork) { pick = addrs[i]; break; }
                }
            }
            catch (Exception ex) { error = ex; }

            string logHost = null;
            IPAddress logIp = null;
            lock (_dnsLock)
            {
                _dnsInFlight = false;
                if (host != _targetHost) return; // target changed while resolving; ignore stale result
                if (pick != null)
                {
                    bool changed = (_resolvedHost != host || _targetIp == null || !_targetIp.Equals(pick));
                    _targetIp = pick;
                    _resolvedHost = host;
                    _lastDnsOk = DateTime.UtcNow;
                    _dnsErrorLogged = false;
                    if (changed)
                    {
                        logHost = host;
                        logIp = pick;
                    }
                }
                else
                {
                    if (!_dnsErrorLogged)
                    {
                        _dnsErrorLogged = true;
                        if (error != null)
                            Log("目标 " + host + " 解析失败（保留上次 IP，稍后重试）: " + error.Message);
                        else
                            Log("目标 " + host + " 无可用 IPv4 地址（保留上次 IP，稍后重试）");
                    }
                }
            }
            if (logHost != null)
            {
                Log("已解析目标 " + logHost + " -> " + logIp.ToString());
                try { SendHeartbeatsNow(); } catch { }
            }
        }

        private void RefreshConfigIfChanged()
        {
            if (_args.TargetHost != null) return; // smoke / explicit target override
            byte restartMask = 0;
            lock (_cfgLock)
            {
                DateTime now = DateTime.UtcNow;
                if ((now - _lastCfgCheck).TotalSeconds < 2.0) return;
                _lastCfgCheck = now;
                string text = null;
                try { if (File.Exists(_configPath)) text = File.ReadAllText(_configPath, Encoding.UTF8); } catch { }
                if (text == null)
                {
                    ConfigStore.EnsureConfig(_configPath, _appDir, Log);
                    try { text = File.ReadAllText(_configPath, Encoding.UTF8); } catch { }
                }
                if (text != null && text != _lastCfgText)
                {
                    _lastCfgText = text;
                    string newIp = ConfigStore.ReadVfdIp(_configPath);
                    if (newIp != _targetHost)
                    {
                        _targetHost = newIp;
                        lock (_dnsLock)
                        {
                            _resolvedHost = null;
                            _targetIp = null;
                            _lastDnsTry = DateTime.MinValue;
                            _lastDnsOk = DateTime.MinValue;
                            _dnsErrorLogged = false;
                        }
                        try { _dnsWake.Set(); } catch { }
                        Log("配置已重读: vfd_ip -> " + newIp);
                        // FW-COMP-03: hot-reload must restart currently running children so new IP takes effect
                        for (byte svc = 1; svc <= 3; ++svc)
                        {
                            if (IsRunning(svc)) restartMask |= (byte)(1 << (svc - 1));
                        }
                    }
                }
            }
            if (restartMask != 0)
            {
                for (byte svc = 1; svc <= 3; ++svc)
                {
                    if ((restartMask & (1 << (svc - 1))) == 0) continue;
                    try
                    {
                        Log("目标地址已变更，重启受管子服务 svc=" + svc);
                        StopService(svc);
                        StartService(svc);
                    }
                    catch (Exception ex) { Log("热重载重启服务失败 svc=" + svc + ": " + ex.Message); }
                }
                SendHeartbeatsNow();
            }
        }

        private void SendHeartbeatsNow()
        {
            if (_isShutdown || _udp == null) return;
            IPAddress ip = EnsureTargetIp();
            if (ip == null) return;
            uint epoch = (uint)DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            lock (_netLock)
            {
                if (_udp == null || _isShutdown) return;
                for (byte svc = 1; svc <= 3; ++svc)
                {
                    ServiceState st = _svc[svc];
                    bool run = IsRunning(svc);
                    int pid = run ? GetChildPid(svc) : 0;
                    byte[] pkt = Proto.BuildHeartbeat(svc, run, (ushort)_replyPort, (uint)pid, 0, _hbSeq[svc], epoch);
                    _hbSeq[svc]++;
                    try
                    {
                        _udp.Send(pkt, pkt.Length, new IPEndPoint(ip, _targetPort));
                    }
                    catch (Exception ex)
                    {
                        if (!_dnsErrorLogged)
                        {
                            _dnsErrorLogged = true;
                            Log("心跳发送失败: " + ex.Message);
                        }
                        try { _dnsWake.Set(); } catch { }
                    }
                }
            }
        }

        private void HandleCommand(byte[] pkt, int len)
        {
            byte svc, cmd;
            ushort seq;
            if (!Proto.ParseCommand(pkt, len, out svc, out cmd, out seq)) return;
            DateTime now = DateTime.UtcNow;
            if (_lastCmdSeq[svc] == seq && (now - _lastCmdTime[svc]).TotalSeconds < 2.0)
            {
                return; // firmware sends CMD twice back-to-back: dedupe same seq
            }
            _lastCmdSeq[svc] = seq;
            _lastCmdTime[svc] = now;
            Log("收到远程命令 svc=" + svc + " " + (cmd != 0 ? "START" : "STOP") + " seq=" + seq);
            if (cmd != 0) StartService(svc);
            else StopService(svc);
            SendHeartbeatsNow();
        }

        private void WorkerLoop()
        {
            while (!_stop)
            {
                try
                {
                    if (_udp != null)
                    {
                        while (_udp.Client.Poll(0, SelectMode.SelectRead))
                        {
                            IPEndPoint remote = new IPEndPoint(IPAddress.Any, 0);
                            byte[] data = _udp.Receive(ref remote);
                            if (data != null && data.Length > 0) HandleCommand(data, data.Length);
                        }
                    }
                }
                catch { }
                try { RefreshConfigIfChanged(); } catch { }
                DateTime now = DateTime.UtcNow;
                if ((now - _lastHb).TotalSeconds >= 2.0)
                {
                    _lastHb = now;
                    SendHeartbeatsNow();
                }
                // detect unexpected child exit and update state quickly; also manage aux lyric sidecar exit/backoff
                for (byte svc = 1; svc <= 3; ++svc)
                {
                    ServiceState st = _svc[svc];
                    Process p;
                    Process aux;
                    bool needAuxRestart = false;
                    string auxFile = null;
                    string auxArgs = null;
                    IntPtr job = IntPtr.Zero;
                    lock (_procLock)
                    {
                        p = st.Proc;
                        aux = st.AuxProc;
                        if (svc == Proto.SvcAudio && p != null && aux == null && !st.Stopping && !_isShutdown &&
                            st.AuxRetryAfterUtc != DateTime.MinValue && DateTime.UtcNow >= st.AuxRetryAfterUtc &&
                            !string.IsNullOrEmpty(st.AuxFile))
                        {
                            st.AuxRetryAfterUtc = DateTime.MinValue;
                            auxFile = st.AuxFile;
                            auxArgs = st.AuxArgs;
                            job = st.Job;
                            needAuxRestart = true;
                        }
                    }
                    if (p != null)
                    {
                        bool exited = false;
                        try { exited = p.HasExited; } catch { exited = true; }
                        if (exited) OnServiceExited(st, p);
                    }
                    if (aux != null)
                    {
                        bool auxExited = false;
                        try { auxExited = aux.HasExited; } catch { auxExited = true; }
                        if (auxExited) OnAuxExited(st, aux);
                    }
                    if (needAuxRestart)
                    {
                        Process newAux = LaunchAuxProcess(st, job, auxFile, auxArgs);
                        if (newAux != null)
                        {
                            bool keep = false;
                            lock (_procLock)
                            {
                                if (st.Proc != null && !st.Stopping && !_isShutdown && st.AuxProc == null)
                                {
                                    st.AuxProc = newAux;
                                    keep = true;
                                }
                            }
                            if (keep)
                                Log("已按退避策略重拉 smtc_lyrics (auxPID=" + SafePid(newAux) + ", attempt=" + st.AuxRetryCount + "/" + AuxBackoffSec.Length + ")");
                            else
                                TerminateAndDispose(newAux, "取消过期 smtc_lyrics 重拉");
                        }
                    }
                }
                Thread.Sleep(40);
            }
        }

        private void SanitizeProcessEnvDuplicates()
        {
            // .NET Framework ProcessStartInfo.EnvironmentVariables uses a case-insensitive StringDictionary;
            // this machine can carry both NO_PROXY and no_proxy, which makes setting any child env var throw.
            // Remove only duplicate-keys that differ by case from THIS process env before setting PYTHONIOENCODING.
            try
            {
                System.Collections.IDictionary env = Environment.GetEnvironmentVariables();
                System.Collections.Generic.HashSet<string> seen =
                    new System.Collections.Generic.HashSet<string>(StringComparer.OrdinalIgnoreCase);
                System.Collections.Generic.List<string> dups = new System.Collections.Generic.List<string>();
                foreach (object k in env.Keys)
                {
                    string key = k as string;
                    if (string.IsNullOrEmpty(key)) continue;
                    if (!seen.Add(key)) dups.Add(key);
                }
                if (dups.Count == 0) return;
                for (int i = 0; i < dups.Count; ++i)
                {
                    try { Environment.SetEnvironmentVariable(dups[i], null, EnvironmentVariableTarget.Process); } catch { }
                }
                Log("已清理进程环境变量大小写重复键 " + dups.Count + " 个（确保 smtc_lyrics UTF-8 子进程环境可设置）");
            }
            catch { }
        }

        private void LogLegacyAgentWarning()
        {
            _legacyAgentWarning = null;
            try
            {
                Process[] oldAgents = Process.GetProcessesByName("vfd_companion_agent");
                if (oldAgents != null && oldAgents.Length > 0)
                {
                    StringBuilder ids = new StringBuilder();
                    for (int i = 0; i < oldAgents.Length; ++i)
                    {
                        try { ids.Append(i == 0 ? "" : ",").Append(oldAgents[i].Id); } catch { }
                        try { oldAgents[i].Dispose(); } catch { }
                    }
                    string lnkHint = "";
                    try
                    {
                        string startupLnk = Path.Combine(
                            Environment.GetFolderPath(Environment.SpecialFolder.Startup),
                            "VFD_PC_Monitor_Tray.lnk");
                        if (File.Exists(startupLnk))
                            lnkHint = "；检测到自启快捷方式 " + startupLnk;
                    }
                    catch { }
                    string msg = "检测到旧版 vfd_companion_agent.exe 正在运行 (PID=" + ids.ToString() +
                        ")，其内置 svc=2(UDP 4215) 会抢占 vfd.local 心跳并可能跨进程强杀音频/歌词子进程" +
                        lnkHint + "（建议停用该启动项或计划任务 VFD_Companion_Agent）";
                    _legacyAgentWarning = msg;
                    Log("警告：" + msg);
                }
            }
            catch { }
        }

        public void Start()
        {
            EnsureConfig();
            LogLegacyAgentWarning();
            try { _lastCfgText = File.ReadAllText(_configPath, Encoding.UTF8); } catch { }
            _isShutdown = false;
            _stop = false;
            int wantPort = _args.ReplyPort;
            if (wantPort < 0 || wantPort > 65535) wantPort = 4212;
            try
            {
                _udp = new UdpClient(new IPEndPoint(IPAddress.Any, wantPort));
            }
            catch
            {
                try { _udp = new UdpClient(new IPEndPoint(IPAddress.Any, 0)); }
                catch (Exception ex) { Log("UDP 监听绑定失败: " + ex.Message); _udp = null; }
            }
            if (_udp != null)
            {
                try { _replyPort = ((IPEndPoint)_udp.Client.LocalEndPoint).Port; } catch { _replyPort = wantPort; }
                Log("UDP 4211 协议已就绪: 本地 replyPort=" + _replyPort + "，目标 " + _targetHost + ":" + _targetPort);
            }
            _dnsWorker = new Thread(DnsRefreshLoop);
            _dnsWorker.IsBackground = true;
            _dnsWorker.Start();
            try { _dnsWake.Set(); } catch { }
            _worker = new Thread(WorkerLoop);
            _worker.IsBackground = true;
            _worker.Start();
            SendHeartbeatsNow();
        }

        public int RunHeadless(int seconds)
        {
            Log("Headless smoke 模式: target=" + _targetHost + ":" + _targetPort + " dryRun=" + _args.DryRun + " smokeSec=" + seconds);
            Start();
            DateTime end = DateTime.UtcNow.AddSeconds(seconds < 1 ? 1 : seconds);
            while (DateTime.UtcNow < end) Thread.Sleep(50);
            Shutdown();
            Log("Headless smoke 退出完成");
            return 0;
        }

        public void Shutdown()
        {
            if (_isShutdown) return;
            _isShutdown = true;
            _stop = true;
            try { _dnsWake.Set(); } catch { }
            Log("退出托盘守护，正在停止所有受管子进程...");
            StopAllServices();
            try { if (_worker != null) _worker.Join(800); } catch { }
            try { if (_dnsWorker != null) _dnsWorker.Join(800); } catch { }
            lock (_netLock)
            {
                try { if (_udp != null) _udp.Close(); } catch { }
                _udp = null;
            }
            Log("所有子进程已终止 (0 僵尸进程)");
        }
    }

    internal static class PixelIcon
    {
        public static Icon Create(bool running)
        {
            try
            {
                Bitmap bmp = new Bitmap(32, 32);
                using (Graphics g = Graphics.FromImage(bmp))
                using (Brush darkBr = new SolidBrush(Color.FromArgb(6, 20, 20)))
                using (Brush cyanBr = new SolidBrush(Color.FromArgb(112, 255, 224)))
                using (Brush dimBr = new SolidBrush(Color.FromArgb(22, 92, 82)))
                using (Brush runBr = new SolidBrush(Color.FromArgb(180, 255, 248)))
                {
                    g.Clear(Color.Transparent);
                    // pixel-grid background (1-bit display feel) — FW-COMP-03: reusable using brushes (0 GDI leak)
                    for (int y = 0; y < 16; ++y)
                        for (int x = 0; x < 16; ++x)
                        {
                            if ((x == 0 || x == 15 || y == 0 || y == 15))
                                g.FillRectangle(darkBr, x * 2, y * 2, 2, 2);
                        }
                    // 16x16 stylized "VFD" pixel V / wave glyph in 505nm cyan-green
                    string[] rows = new string[] {
                        "#..........#....",
                        "#..........#....",
                        "##........##....",
                        "##........##....",
                        ".##......##.....",
                        ".##......##.....",
                        "..##....##......",
                        "..##....##......",
                        "...##..##.......",
                        "...##..##.......",
                        "....####........",
                        "....####........",
                        ".....###........",
                        ".....###........",
                        "......#.........",
                        "......#........."
                    };
                    for (int y = 0; y < 16 && y < rows.Length; ++y)
                    {
                        string r = rows[y];
                        for (int x = 0; x < 16 && x < r.Length; ++x)
                        {
                            if (r[x] == '#') g.FillRectangle(cyanBr, x * 2, y * 2, 2, 2);
                        }
                    }
                    g.FillRectangle(running ? runBr : dimBr, 26, 2, 4, 4);
                }
                IntPtr h = bmp.GetHicon();
                Icon icon = Icon.FromHandle(h);
                // Clone to own an independent handle; destroy temporary HICON.
                Icon copy = (Icon)icon.Clone();
                try { DestroyIcon(h); } catch { }
                bmp.Dispose();
                return copy;
            }
            catch
            {
                return SystemIcons.Application;
            }
        }

        [DllImport("user32.dll", SetLastError = true)]
        private static extern bool DestroyIcon(IntPtr hIcon);
    }

    internal sealed class TrayContext : ApplicationContext
    {
        private readonly TrayCore _core;
        private readonly NotifyIcon _ni;
        private readonly ContextMenuStrip _menu;
        private readonly ToolStripMenuItem _miStatus;
        private readonly ToolStripMenuItem _miNotify;
        private readonly ToolStripMenuItem _miPcmon;
        private readonly ToolStripMenuItem _miAudio;
        private readonly ToolStripMenuItem _miOpen;
        private readonly ToolStripMenuItem _miConfig;
        private readonly ToolStripMenuItem _miLog;
        private readonly ToolStripMenuItem _miAutostart;
        private readonly ToolStripMenuItem _miExit;
        private readonly System.Windows.Forms.Timer _timer;
        private readonly EventWaitHandle _showEvent;
        private Icon _iconIdle;
        private Icon _iconRun;
        private bool _lastRunning = false;
        private bool _legacyWarnShown = false;
        private bool _exiting = false;
        private const string RunKeyPath = @"Software\Microsoft\Windows\CurrentVersion\Run";
        private const string RunValueName = "VFD_Companion_Tray";

        public TrayContext(TrayCore core, EventWaitHandle showEvent)
        {
            _core = core;
            _showEvent = showEvent;
            _iconIdle = PixelIcon.Create(false);
            _iconRun = PixelIcon.Create(true);

            _menu = new ContextMenuStrip();
            _miStatus = new ToolStripMenuItem("状态: 待命中");
            _miStatus.Enabled = false;
            _menu.Items.Add(_miStatus);
            _menu.Items.Add(new ToolStripSeparator());

            _miNotify = new ToolStripMenuItem("▶ 启动通用通知监听（Antigravity / ReadyFor）");
            _miNotify.Click += delegate(object s, EventArgs e)
            {
                ThreadPool.QueueUserWorkItem(delegate(object st)
                {
                    if (_core.IsServiceRunning(Proto.SvcNotify)) _core.StopService(Proto.SvcNotify);
                    else _core.StartService(Proto.SvcNotify);
                });
            };
            _menu.Items.Add(_miNotify);

            _miPcmon = new ToolStripMenuItem("▶ 启动 PC 性能监控");
            _miPcmon.Click += delegate(object s, EventArgs e)
            {
                ThreadPool.QueueUserWorkItem(delegate(object st)
                {
                    if (_core.IsServiceRunning(Proto.SvcPcmon)) _core.StopService(Proto.SvcPcmon);
                    else _core.StartService(Proto.SvcPcmon);
                });
            };
            _menu.Items.Add(_miPcmon);

            _miAudio = new ToolStripMenuItem("▶ 启动音频频谱 / 歌词");
            _miAudio.Click += delegate(object s, EventArgs e)
            {
                ThreadPool.QueueUserWorkItem(delegate(object st)
                {
                    if (_core.IsServiceRunning(Proto.SvcAudio)) _core.StopService(Proto.SvcAudio);
                    else _core.StartService(Proto.SvcAudio);
                });
            };
            _menu.Items.Add(_miAudio);
            _menu.Items.Add(new ToolStripSeparator());

            _miOpen = new ToolStripMenuItem("打开 VFD 控制台 (http://" + _core.TargetHost + ")");
            _miOpen.Click += delegate(object s, EventArgs e)
            {
                try
                {
                    string url = "http://" + _core.TargetHost;
                    ProcessStartInfo psi = new ProcessStartInfo(url);
                    psi.UseShellExecute = true;
                    Process.Start(psi);
                }
                catch (Exception ex) { _core.Log("打开控制台失败: " + ex.Message); }
            };
            _menu.Items.Add(_miOpen);

            _miConfig = new ToolStripMenuItem("编辑配置 (config.json)");
            _miConfig.Click += delegate(object s, EventArgs e)
            {
                try
                {
                    _core.EnsureConfig();
                    Process.Start("notepad.exe", "\"" + _core.ConfigPath + "\"");
                }
                catch (Exception ex) { _core.Log("打开配置失败: " + ex.Message); }
            };
            _menu.Items.Add(_miConfig);

            _miLog = new ToolStripMenuItem("查看运行日志 (companion_tray.log)");
            _miLog.Click += delegate(object s, EventArgs e)
            {
                try
                {
                    if (!File.Exists(_core.LogPath)) _core.Log("日志已创建");
                    Process.Start("notepad.exe", "\"" + _core.LogPath + "\"");
                }
                catch (Exception ex) { _core.Log("打开日志失败: " + ex.Message); }
            };
            _menu.Items.Add(_miLog);

            _miAutostart = new ToolStripMenuItem("开机自启动");
            _miAutostart.CheckOnClick = false;
            _miAutostart.Click += delegate(object s, EventArgs e)
            {
                bool want = !_miAutostart.Checked;
                if (SetAutostart(want)) _miAutostart.Checked = want;
            };
            _menu.Items.Add(_miAutostart);
            _menu.Items.Add(new ToolStripSeparator());

            _miExit = new ToolStripMenuItem("退出托盘守护");
            _miExit.Click += delegate(object s, EventArgs e)
            {
                ExitTray();
            };
            _menu.Items.Add(_miExit);

            _menu.Opening += delegate(object s, CancelEventArgs e)
            {
                _miAutostart.Checked = IsAutostartEnabled();
                RefreshUi();
            };

            _ni = new NotifyIcon();
            _ni.Icon = _iconIdle;
            _ni.Text = "VFD Companion Tray · 待命";
            _ni.Visible = true;
            _ni.ContextMenuStrip = _menu;
            _ni.DoubleClick += delegate(object s, EventArgs e)
            {
                try
                {
                    ProcessStartInfo psi = new ProcessStartInfo("http://" + _core.TargetHost);
                    psi.UseShellExecute = true;
                    Process.Start(psi);
                }
                catch { }
            };

            _timer = new System.Windows.Forms.Timer();
            _timer.Interval = 400;
            _timer.Tick += delegate(object s, EventArgs e)
            {
                if (!_legacyWarnShown && !string.IsNullOrEmpty(_core.LegacyAgentWarning))
                {
                    _legacyWarnShown = true;
                    try
                    {
                        _ni.ShowBalloonTip(5000, "VFD Companion 检测到旧版代理冲突",
                            "旧版 vfd_companion_agent.exe 正在运行，可能导致音频/歌词被强杀。请查看 companion_tray.log。",
                            ToolTipIcon.Warning);
                    }
                    catch { }
                }
                if (_showEvent != null)
                {
                    try
                    {
                        if (_showEvent.WaitOne(0))
                        {
                            _ni.ShowBalloonTip(2500, "VFD Companion Tray",
                                "VFD_Companion_Tray 已在系统托盘运行。\r\n右键右下角 505nm 图标管理三合一服务。",
                                ToolTipIcon.Info);
                        }
                    }
                    catch { }
                }
                RefreshUi();
            };
            _timer.Start();
            RefreshUi();
        }

        private static bool IsAutostartEnabled()
        {
            try
            {
                using (RegistryKey k = Registry.CurrentUser.OpenSubKey(RunKeyPath, false))
                {
                    if (k == null) return false;
                    object v = k.GetValue(RunValueName);
                    return v != null && v.ToString().Trim().Length > 0;
                }
            }
            catch { return false; }
        }

        private bool SetAutostart(bool enabled)
        {
            try
            {
                using (RegistryKey k = Registry.CurrentUser.OpenSubKey(RunKeyPath, true))
                {
                    if (k == null) return false;
                    if (enabled)
                    {
                        string exe = Application.ExecutablePath;
                        k.SetValue(RunValueName, "\"" + exe + "\"");
                        _core.Log("已开启开机自启动: " + exe);
                    }
                    else
                    {
                        try { k.DeleteValue(RunValueName, false); } catch { }
                        _core.Log("已关闭开机自启动");
                    }
                    return true;
                }
            }
            catch (Exception ex)
            {
                _core.Log("设置开机自启动失败: " + ex.Message);
                return false;
            }
        }

        private void RefreshUi()
        {
            bool n = _core.IsServiceRunning(Proto.SvcNotify);
            bool p = _core.IsServiceRunning(Proto.SvcPcmon);
            bool a = _core.IsServiceRunning(Proto.SvcAudio);
            _miNotify.Text = n ? "■ 停止通用通知监听" : "▶ 启动通用通知监听（Antigravity / ReadyFor）";
            _miPcmon.Text = p ? "■ 停止 PC 性能监控" : "▶ 启动 PC 性能监控";
            _miAudio.Text = a ? "■ 停止音频频谱 / 歌词" : "▶ 启动音频频谱 / 歌词";
            _miStatus.Text = _core.StatusText;
            _miOpen.Text = "打开 VFD 控制台 (http://" + _core.TargetHost + ")";
            bool any = n || p || a;
            _ni.Text = any ? "VFD Companion Tray · 运行中" : "VFD Companion Tray · 待命";
            Icon want = any ? _iconRun : _iconIdle;
            if (!object.ReferenceEquals(_ni.Icon, want))
            {
                _ni.Icon = want;
            }
            if (any != _lastRunning)
            {
                _lastRunning = any;
            }
        }

        private void ExitTray()
        {
            if (_exiting) return;
            _exiting = true;
            // FW-COMP-03: dispose timer/menu/NotifyIcon/icons explicitly (zero GDI/handle leak)
            try { _timer.Stop(); _timer.Dispose(); } catch { }
            try { _core.Shutdown(); } catch { }
            try { _ni.Visible = false; _ni.Dispose(); } catch { }
            try { _menu.Dispose(); } catch { }
            try { if (_iconIdle != null) _iconIdle.Dispose(); } catch { }
            try { if (_iconRun != null) _iconRun.Dispose(); } catch { }
            Application.Exit();
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing && !_exiting)
            {
                _exiting = true;
                try { _timer.Stop(); _timer.Dispose(); } catch { }
                try { _core.Shutdown(); } catch { }
                try { _ni.Visible = false; _ni.Dispose(); } catch { }
                try { _menu.Dispose(); } catch { }
                try { if (_iconIdle != null) _iconIdle.Dispose(); } catch { }
                try { if (_iconRun != null) _iconRun.Dispose(); } catch { }
            }
            base.Dispose(disposing);
        }
    }

    internal static class Program
    {
        private static TrayArgs ParseArgs(string[] args)
        {
            TrayArgs a = new TrayArgs();
            bool smokeSecExplicit = false;
            for (int i = 0; i < args.Length; ++i)
            {
                string s = args[i];
                if (s == "--config" && i + 1 < args.Length) a.ConfigPath = args[++i];
                else if (s == "--target-host" && i + 1 < args.Length) a.TargetHost = args[++i];
                else if (s == "--target-port" && i + 1 < args.Length) int.TryParse(args[++i], out a.TargetPort);
                else if (s == "--reply-port" && i + 1 < args.Length) int.TryParse(args[++i], out a.ReplyPort);
                else if (s == "--smoke-sec" && i + 1 < args.Length)
                {
                    int.TryParse(args[++i], out a.SmokeSec);
                    smokeSecExplicit = true;
                }
                else if (s == "--smoke-udp" && i + 1 < args.Length)
                {
                    int p = 0;
                    int.TryParse(args[++i], out p);
                    a.SmokeUdp = true;
                    a.TargetHost = "127.0.0.1";
                    if (p > 0) a.TargetPort = p;
                }
                else if (s == "--dry-run") a.DryRun = true;
            }
            if (a.SmokeUdp || smokeSecExplicit)
            {
                a.Headless = true;
                if (a.SmokeSec <= 0) a.SmokeSec = 5;
            }
            return a;
        }

        [STAThread]
        private static int Main(string[] args)
        {
            TrayArgs ta = ParseArgs(args);
            string appDir = AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\');
            string configPath = string.IsNullOrEmpty(ta.ConfigPath) ? Path.Combine(appDir, "config.json") : ta.ConfigPath;
            ConfigStore.EnsureConfig(configPath, appDir, null);

            TrayCore core = new TrayCore(appDir, configPath, ta);
            try
            {
                if (ta.Headless)
                {
                    return core.RunHeadless(ta.SmokeSec);
                }

                bool createdNew;
                using (Mutex mutex = new Mutex(true, "Local\\VFD_Companion_Tray_Single", out createdNew))
                {
                    if (!createdNew)
                    {
                        try
                        {
                            using (EventWaitHandle ev = EventWaitHandle.OpenExisting("Local\\VFD_Companion_Tray_Show"))
                            {
                                ev.Set();
                            }
                        }
                        catch
                        {
                            MessageBox.Show("VFD_Companion_Tray 已在系统托盘运行。\r\n请右键右下角 505nm 图标管理三合一服务。",
                                "VFD Companion Tray", MessageBoxButtons.OK, MessageBoxIcon.Information);
                        }
                        return 0;
                    }
                    using (EventWaitHandle showEvent = new EventWaitHandle(false, EventResetMode.AutoReset, "Local\\VFD_Companion_Tray_Show"))
                    {
                        Application.EnableVisualStyles();
                        Application.SetCompatibleTextRenderingDefault(false);
                        using (TrayContext ctx = new TrayContext(core, showEvent))
                        {
                            core.Start();
                            Application.Run(ctx);
                        }
                    }
                }
                return 0;
            }
            catch (Exception ex)
            {
                core.Log("托盘主程序异常: " + ex.Message + "\r\n" + ex.StackTrace);
                try { core.Shutdown(); } catch { }
                return 1;
            }
        }
    }
}
