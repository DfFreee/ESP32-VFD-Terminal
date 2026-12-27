// ============================================================================
// VFD_Flasher.cs — GP1247AI V4.0 One-Click Flasher (ESP32-S3-N16R8, DIO-Boot + NVS-Safe)
// Target Hardware : GP1247AI V4.0 firmware on ESP32-S3-WROOM-1-N16R8 (16MB Flash / 8MB OPI PSRAM)
// Default binary  : bin\VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin (merged @ 0x0)
// Compiler        : Built-in Windows .NET Framework 4.8 csc.exe (C# 5.0)
// Build Command   :
//   csc /nologo /optimize /utf8output /target:winexe /out:VFD_Flasher.exe VFD_Flasher.cs ^
//       /r:System.Windows.Forms.dll /r:System.Drawing.dll /r:System.Management.dll
//
// Key Design:
//   1. Parses the exact ESP32-S3 bootloader image length at 0x0 and passes
//      --flash-mode dio --flash-freq 80m --flash-size 16MB to esptool (matching
//      Arduino-ESP32 boards.txt: ROM loads bootloader in DIO, then bootloader
//      switches to QIO for app0). Prevents ets_loader.c 78 / RTCWDT boot loops.
//   2. Parses the partition table at 0x8000 to locate NVS (0x9000..0xDFFF) and
//      physically skips NVS when erase_flash is unchecked, preserving Wi-Fi
//      and user settings during upgrades.
// ============================================================================
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.IO.Ports;
using System.Management;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows.Forms;

namespace VfdFlasher
{
    internal sealed class PortItem
    {
        public string PortName;
        public string DisplayText;
        public int Priority;

        public override string ToString()
        {
            return DisplayText;
        }
    }

    internal sealed class FlashSegment
    {
        public int Address;
        public string FilePath;
        public int ProgressStart;
        public int ProgressEnd;
        public string Label;
    }

    internal sealed class MainForm : Form
    {
        // 505nm VFD Dark Cyan-Green Palette
        private static readonly Color ColBg = Color.FromArgb(6, 12, 14);
        private static readonly Color ColCard = Color.FromArgb(12, 24, 27);
        private static readonly Color ColBorder = Color.FromArgb(26, 56, 62);
        private static readonly Color ColVfd = Color.FromArgb(70, 255, 214);
        private static readonly Color ColFg = Color.FromArgb(222, 251, 244);
        private static readonly Color ColMut = Color.FromArgb(124, 170, 162);
        private static readonly Color ColWarn = Color.FromArgb(255, 184, 77);
        private static readonly Color ColDanger = Color.FromArgb(255, 110, 110);

        private TextBox _txtFirmware;
        private Label _lblFwMeta;
        private ComboBox _cbPort;
        private ComboBox _cbBaud;
        private CheckBox _chkErase;
        private Button _btnBrowse;
        private Button _btnRefresh;
        private Button _btnFlash;
        private Button _btnStop;
        private ProgressBar _prog;
        private Label _lblStatus;
        private TextBox _txtLog;

        private string _esptoolPath = "";
        private bool _esptoolIsV5 = false;
        private volatile bool _flashing = false;
        private Process _proc = null;
        private readonly object _procLock = new object();
        private readonly StringBuilder _errLogBuf = new StringBuilder();
        private static readonly Regex PctRegex = new Regex(@"\(\s*(\d{1,3})\s*%\s*\)", RegexOptions.Compiled);

        public MainForm()
        {
            Text = "GP1247AI V4.0 · ESP32-S3-N16R8 一键烧录工具（保配置版）";
            Size = new Size(690, 568);
            MinimumSize = new Size(650, 530);
            StartPosition = FormStartPosition.CenterScreen;
            BackColor = ColBg;
            ForeColor = ColFg;
            Font = new Font("Microsoft YaHei UI", 9.5f, FontStyle.Regular);
            FormBorderStyle = FormBorderStyle.FixedDialog;
            MaximizeBox = false;

            BuildUi();
            FormClosing += OnFormClosing;
            Load += delegate(object s, EventArgs e)
            {
                LocateToolsAndFirmware();
                RefreshPorts();
                UpdateFlashButtonText();
            };
        }

        private void BuildUi()
        {
            // Header Banner
            Panel pHeader = new Panel();
            pHeader.Bounds = new Rectangle(14, 12, 646, 54);
            pHeader.BackColor = ColCard;
            Controls.Add(pHeader);

            Label lblTitle = new Label();
            lblTitle.Text = "GP1247AI V4.0 · ESP32-S3-N16R8 一键烧录器";
            lblTitle.Font = new Font("Microsoft YaHei UI", 12f, FontStyle.Bold);
            lblTitle.ForeColor = ColVfd;
            lblTitle.AutoSize = true;
            lblTitle.Location = new Point(14, 8);
            pHeader.Controls.Add(lblTitle);

            Label lblSub = new Label();
            lblSub.Text = "默认自动跳过 NVS 分区（保留 Wi-Fi / 设置 / 通知 / 信息卡），自动以 DIO 引导防重启循环";
            lblSub.Font = new Font("Microsoft YaHei UI", 8.5f, FontStyle.Regular);
            lblSub.ForeColor = ColMut;
            lblSub.AutoSize = true;
            lblSub.Location = new Point(15, 33);
            pHeader.Controls.Add(lblSub);

            // Config Card
            Panel pCfg = new Panel();
            pCfg.Bounds = new Rectangle(14, 76, 646, 154);
            pCfg.BackColor = ColCard;
            Controls.Add(pCfg);

            // Row 1: Firmware Path
            Label lFw = MakeLabel("合并固件 (.bin):", 14, 16, 110);
            pCfg.Controls.Add(lFw);

            _txtFirmware = new TextBox();
            _txtFirmware.Bounds = new Rectangle(126, 13, 414, 24);
            _txtFirmware.BackColor = ColBg;
            _txtFirmware.ForeColor = ColFg;
            _txtFirmware.BorderStyle = BorderStyle.FixedSingle;
            _txtFirmware.ReadOnly = true;
            pCfg.Controls.Add(_txtFirmware);

            _btnBrowse = MakeButton("浏览...", 548, 12, 84, 26, false);
            _btnBrowse.Click += OnBrowseFirmware;
            pCfg.Controls.Add(_btnBrowse);

            _lblFwMeta = new Label();
            _lblFwMeta.Bounds = new Rectangle(126, 41, 506, 18);
            _lblFwMeta.Font = new Font("Consolas", 8.5f);
            _lblFwMeta.ForeColor = ColMut;
            _lblFwMeta.Text = "正在扫描同目录 / bin 目录下的合并固件...";
            pCfg.Controls.Add(_lblFwMeta);

            // Row 2: Serial Port
            Label lPort = MakeLabel("串口设备 (COM):", 14, 70, 110);
            pCfg.Controls.Add(lPort);

            _cbPort = new ComboBox();
            _cbPort.Bounds = new Rectangle(126, 67, 414, 26);
            _cbPort.DropDownStyle = ComboBoxStyle.DropDownList;
            _cbPort.BackColor = ColBg;
            _cbPort.ForeColor = ColFg;
            _cbPort.FlatStyle = FlatStyle.Flat;
            pCfg.Controls.Add(_cbPort);

            _btnRefresh = MakeButton("刷新串口", 548, 66, 84, 26, false);
            _btnRefresh.Click += delegate(object s, EventArgs e) { RefreshPorts(); };
            pCfg.Controls.Add(_btnRefresh);

            // Row 3: Baud + Erase Option
            Label lBaud = MakeLabel("烧录波特率:", 14, 110, 110);
            pCfg.Controls.Add(lBaud);

            _cbBaud = new ComboBox();
            _cbBaud.Bounds = new Rectangle(126, 107, 110, 26);
            _cbBaud.DropDownStyle = ComboBoxStyle.DropDownList;
            _cbBaud.BackColor = ColBg;
            _cbBaud.ForeColor = ColFg;
            _cbBaud.FlatStyle = FlatStyle.Flat;
            _cbBaud.Items.Add("921600");
            _cbBaud.Items.Add("460800");
            _cbBaud.Items.Add("115200");
            _cbBaud.SelectedIndex = 0;
            pCfg.Controls.Add(_cbBaud);

            _chkErase = new CheckBox();
            _chkErase.Text = "彻底擦除整片 Flash 并清空旧配置（日常升级请保持不勾选）";
            _chkErase.Bounds = new Rectangle(248, 109, 390, 22);
            _chkErase.ForeColor = ColWarn;
            _chkErase.Checked = false;
            _chkErase.CheckedChanged += delegate(object s, EventArgs e) { UpdateFlashButtonText(); };
            pCfg.Controls.Add(_chkErase);

            // Action & Progress Bar Row
            _btnFlash = MakeButton("▶ 保留配置一键烧录 / 升级（自动跳过 NVS 分区）", 14, 240, 530, 38, true);
            _btnFlash.Font = new Font("Microsoft YaHei UI", 10.5f, FontStyle.Bold);
            _btnFlash.Click += OnStartFlash;
            Controls.Add(_btnFlash);

            _btnStop = MakeButton("中止", 554, 240, 106, 38, false);
            _btnStop.ForeColor = ColDanger;
            _btnStop.Enabled = false;
            _btnStop.Click += OnStopFlash;
            Controls.Add(_btnStop);

            _prog = new ProgressBar();
            _prog.Bounds = new Rectangle(14, 288, 646, 18);
            _prog.Minimum = 0;
            _prog.Maximum = 100;
            _prog.Value = 0;
            Controls.Add(_prog);

            _lblStatus = new Label();
            _lblStatus.Bounds = new Rectangle(14, 310, 646, 20);
            _lblStatus.ForeColor = ColVfd;
            _lblStatus.Text = "就绪：GP1247AI V4.0 保配置烧录模式（自动跳过 NVS），选择串口即可开刷。";
            Controls.Add(_lblStatus);

            // Real-time Log Console
            _txtLog = new TextBox();
            _txtLog.Bounds = new Rectangle(14, 336, 646, 180);
            _txtLog.Multiline = true;
            _txtLog.ReadOnly = true;
            _txtLog.ScrollBars = ScrollBars.Vertical;
            _txtLog.BackColor = Color.FromArgb(4, 9, 10);
            _txtLog.ForeColor = Color.FromArgb(182, 238, 226);
            _txtLog.Font = new Font("Consolas", 8.5f);
            _txtLog.BorderStyle = BorderStyle.FixedSingle;
            Controls.Add(_txtLog);
        }

        private void UpdateFlashButtonText()
        {
            if (_chkErase.Checked)
            {
                _btnFlash.Text = "▶ 擦除整片 Flash 并全新烧录（将清空 Wi-Fi 与设置）";
                _btnFlash.BackColor = ColWarn;
                _btnFlash.FlatAppearance.BorderColor = ColWarn;
            }
            else
            {
                _btnFlash.Text = "▶ 保留配置一键烧录 / 升级（自动跳过 NVS 分区）";
                _btnFlash.BackColor = ColVfd;
                _btnFlash.FlatAppearance.BorderColor = ColVfd;
            }
        }

        private static Label MakeLabel(string text, int x, int y, int w)
        {
            Label l = new Label();
            l.Text = text;
            l.Bounds = new Rectangle(x, y, w, 20);
            l.ForeColor = ColFg;
            return l;
        }

        private static Button MakeButton(string text, int x, int y, int w, int h, bool primary)
        {
            Button b = new Button();
            b.Text = text;
            b.Bounds = new Rectangle(x, y, w, h);
            b.FlatStyle = FlatStyle.Flat;
            b.Cursor = Cursors.Hand;
            if (primary)
            {
                b.BackColor = ColVfd;
                b.ForeColor = Color.FromArgb(3, 21, 18);
                b.FlatAppearance.BorderColor = ColVfd;
            }
            else
            {
                b.BackColor = Color.FromArgb(16, 37, 40);
                b.ForeColor = ColFg;
                b.FlatAppearance.BorderColor = ColBorder;
            }
            return b;
        }

        private void AppendLog(string line)
        {
            if (InvokeRequired)
            {
                try { BeginInvoke(new Action<string>(AppendLog), line); } catch { }
                return;
            }
            _txtLog.AppendText(line + "\r\n");
        }

        private void SetStatus(string text, Color col)
        {
            if (InvokeRequired)
            {
                try { BeginInvoke(new Action<string, Color>(SetStatus), text, col); } catch { }
                return;
            }
            _lblStatus.Text = text;
            _lblStatus.ForeColor = col;
        }

        private void SetProgress(int pct)
        {
            if (InvokeRequired)
            {
                try { BeginInvoke(new Action<int>(SetProgress), pct); } catch { }
                return;
            }
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            _prog.Value = pct;
        }

        private void LocateToolsAndFirmware()
        {
            string baseDir = AppDomain.CurrentDomain.BaseDirectory;
            string binDir = Path.Combine(baseDir, "bin");

            string[] espCands = new string[]
            {
                Path.Combine(binDir, "esptool.exe"),
                Path.Combine(baseDir, "esptool.exe")
            };
            for (int i = 0; i < espCands.Length; ++i)
            {
                if (File.Exists(espCands[i]))
                {
                    _esptoolPath = espCands[i];
                    break;
                }
            }

            if (string.IsNullOrEmpty(_esptoolPath))
            {
                AppendLog("[警告] 未在 bin\\ 或当前目录找到 esptool.exe，请确认 release\\bin\\ 完整。");
                SetStatus("缺少 bin\\esptool.exe，无法烧录。", ColDanger);
            }
            else
            {
                _esptoolIsV5 = DetectEsptoolV5(_esptoolPath);
                AppendLog(string.Format("[工具] 已加载 esptool ({0}): {1}",
                    _esptoolIsV5 ? "v5+ 语法" : "v4 兼容语法", _esptoolPath));
            }

            string foundBin = FindDefaultBin(binDir);
            if (string.IsNullOrEmpty(foundBin)) foundBin = FindDefaultBin(baseDir);

            if (!string.IsNullOrEmpty(foundBin))
            {
                SelectFirmware(foundBin);
            }
            else
            {
                _lblFwMeta.Text = "未自动发现合并固件，请点击右侧“浏览...”手动选择 .bin 文件。";
                _lblFwMeta.ForeColor = ColWarn;
            }
        }

        private static bool DetectEsptoolV5(string exePath)
        {
            try
            {
                Process p = new Process();
                p.StartInfo.FileName = exePath;
                p.StartInfo.Arguments = "version";
                p.StartInfo.UseShellExecute = false;
                p.StartInfo.CreateNoWindow = true;
                p.StartInfo.RedirectStandardOutput = true;
                p.StartInfo.RedirectStandardError = true;
                p.Start();
                string outStr = p.StandardOutput.ReadToEnd();
                p.WaitForExit(2500);
                if (!p.HasExited) { try { p.Kill(); } catch { } }
                Match m = Regex.Match(outStr, @"v(\d+)\.", RegexOptions.IgnoreCase);
                if (m.Success)
                {
                    int major;
                    if (int.TryParse(m.Groups[1].Value, out major)) return major >= 5;
                }
            }
            catch { }
            return false;
        }

        private static string FindDefaultBin(string dir)
        {
            if (!Directory.Exists(dir)) return "";
            string preferred = Path.Combine(dir, "VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin");
            if (File.Exists(preferred)) return preferred;
            string[] files = Directory.GetFiles(dir, "*.bin");
            if (files.Length == 0) return "";
            for (int i = 0; i < files.Length; ++i)
            {
                string nm = Path.GetFileName(files[i]).ToLowerInvariant();
                if (nm.Contains("full") && (nm.Contains("gp1247") || nm.Contains("v4.0") || nm.Contains("vfd_terminal"))) return files[i];
            }
            for (int i = 0; i < files.Length; ++i)
            {
                string nm = Path.GetFileName(files[i]).ToLowerInvariant();
                if (nm.Contains("full") || nm.Contains("vfd_terminal")) return files[i];
            }
            return files[0];
        }

        private void SelectFirmware(string path)
        {
            _txtFirmware.Text = path;
            try
            {
                FileInfo fi = new FileInfo(path);
                string sha = ComputeSha256Prefix(path, 16);
                int nvsOff, nvsSize;
                if (TryParseNvsRegion(path, out nvsOff, out nvsSize))
                {
                    _lblFwMeta.Text = string.Format("合并固件 OK | {0:F2} MB | SHA: {1} | NVS 0x{2:X} ({3}KB, 升级保留)",
                        fi.Length / (1024.0 * 1024.0), sha, nvsOff, nvsSize / 1024);
                    _lblFwMeta.ForeColor = ColVfd;
                }
                else if (CheckMergedPartitionMagic(path))
                {
                    _lblFwMeta.Text = string.Format("合并固件 OK | {0:F2} MB | SHA: {1} | 未识别到标准 NVS 分区",
                        fi.Length / (1024.0 * 1024.0), sha);
                    _lblFwMeta.ForeColor = ColWarn;
                }
                else if (IsStandaloneAppBin(path))
                {
                    _lblFwMeta.Text = string.Format("纯应用固件 (.ino.bin) | {0:F2} MB | SHA: {1} | 仅写入 0x10000 (保留配置)",
                        fi.Length / (1024.0 * 1024.0), sha);
                    _lblFwMeta.ForeColor = ColVfd;
                }
                else
                {
                    _lblFwMeta.Text = string.Format("警告：未检测到标准 ESP32-S3 分区表或应用魔数！({0:F2} MB | {1})",
                        fi.Length / (1024.0 * 1024.0), sha);
                    _lblFwMeta.ForeColor = ColWarn;
                }
                AppendLog("[固件] " + Path.GetFileName(path) + " (" + fi.Length + " B, SHA256=" + sha + ")");
            }
            catch (Exception ex)
            {
                _lblFwMeta.Text = "读取固件失败: " + ex.Message;
                _lblFwMeta.ForeColor = ColDanger;
            }
        }

        private static bool CheckMergedPartitionMagic(string path)
        {
            try
            {
                using (FileStream fs = File.OpenRead(path))
                {
                    if (fs.Length < 0x10100) return false;
                    fs.Seek(0x8000, SeekOrigin.Begin);
                    int b0 = fs.ReadByte();
                    int b1 = fs.ReadByte();
                    return (b0 == 0xAA && b1 == 0x50);
                }
            }
            catch { return false; }
        }

        private static bool IsStandaloneAppBin(string path)
        {
            try
            {
                using (FileStream fs = File.OpenRead(path))
                {
                    if (fs.Length < 0x10000) return false;
                    int b0 = fs.ReadByte();
                    if (b0 != 0xE9) return false;
                    fs.Seek(0x8000, SeekOrigin.Begin);
                    int m0 = fs.ReadByte();
                    int m1 = fs.ReadByte();
                    return !(m0 == 0xAA && m1 == 0x50);
                }
            }
            catch { return false; }
        }

        // Exact ESP32 image length parser (24B header + segments + 16B-aligned XOR checksum + optional 32B SHA-256).
        // Extracting the exact bootloader bytes ensures esptool --flash-mode dio patches the header & SHA-256 cleanly.
        private static int ParseEspImageLength(string path, int startOffset, int maxLen)
        {
            try
            {
                using (FileStream fs = File.OpenRead(path))
                {
                    if (startOffset < 0 || startOffset + 24 > fs.Length) return -1;
                    int cap = (int)Math.Min(maxLen, fs.Length - startOffset);
                    byte[] buf = new byte[cap];
                    fs.Seek(startOffset, SeekOrigin.Begin);
                    int rd = fs.Read(buf, 0, cap);
                    if (rd < 24 || buf[0] != 0xE9) return -1;

                    int segs = buf[1];
                    int hashAppended = buf[23];
                    int pos = 24;
                    for (int i = 0; i < segs; ++i)
                    {
                        if (pos + 8 > rd) return -1;
                        uint dlen = (uint)buf[pos + 4]
                                  | ((uint)buf[pos + 5] << 8)
                                  | ((uint)buf[pos + 6] << 16)
                                  | ((uint)buf[pos + 7] << 24);
                        if (dlen > (uint)rd || pos + 8 + (long)dlen > rd) return -1;
                        pos += 8 + (int)dlen;
                    }
                    pos = (pos + 16) & ~15;
                    if (hashAppended == 1) pos += 32;
                    if (pos <= rd) return pos;
                }
            }
            catch { }
            return -1;
        }

        private static bool TryParseNvsRegion(string path, out int nvsOffset, out int nvsSize)
        {
            nvsOffset = 0;
            nvsSize = 0;
            try
            {
                using (FileStream fs = File.OpenRead(path))
                {
                    if (fs.Length < 0x10100) return false;
                    byte[] tbl = new byte[0xC00];
                    fs.Seek(0x8000, SeekOrigin.Begin);
                    int rd = fs.Read(tbl, 0, tbl.Length);
                    if (rd < 32) return false;

                    for (int off = 0; off + 32 <= rd; off += 32)
                    {
                        if (tbl[off] != 0xAA || tbl[off + 1] != 0x50) break;
                        byte pType = tbl[off + 2];
                        byte pSub = tbl[off + 3];
                        int pOff = tbl[off + 4] | (tbl[off + 5] << 8) | (tbl[off + 6] << 16) | (tbl[off + 7] << 24);
                        int pSize = tbl[off + 8] | (tbl[off + 9] << 8) | (tbl[off + 10] << 16) | (tbl[off + 11] << 24);
                        if (pType == 0x01 && pSub == 0x02)
                        {
                            if (pOff >= 0x9000 && pSize > 0 && pSize <= 0x100000 &&
                                (pOff & 0xFFF) == 0 && (pSize & 0xFFF) == 0 &&
                                (long)pOff + pSize <= fs.Length)
                            {
                                nvsOffset = pOff;
                                nvsSize = pSize;
                                return true;
                            }
                        }
                    }
                }
            }
            catch { }
            return false;
        }

        private static void SliceFile(string srcPath, long offset, long length, string dstPath)
        {
            using (FileStream src = File.OpenRead(srcPath))
            using (FileStream dst = File.Create(dstPath))
            {
                src.Seek(offset, SeekOrigin.Begin);
                byte[] buf = new byte[65536];
                long left = length;
                while (left > 0)
                {
                    int toRead = (int)Math.Min(buf.Length, left);
                    int n = src.Read(buf, 0, toRead);
                    if (n <= 0) break;
                    dst.Write(buf, 0, n);
                    left -= n;
                }
            }
        }

        private static string ComputeSha256Prefix(string path, int chars)
        {
            using (SHA256 sha = SHA256.Create())
            using (FileStream fs = File.OpenRead(path))
            {
                byte[] hash = sha.ComputeHash(fs);
                StringBuilder sb = new StringBuilder(hash.Length * 2);
                for (int i = 0; i < hash.Length; ++i) sb.Append(hash[i].ToString("x2"));
                string hex = sb.ToString();
                return hex.Length > chars ? hex.Substring(0, chars) : hex;
            }
        }

        private void OnBrowseFirmware(object sender, EventArgs e)
        {
            using (OpenFileDialog dlg = new OpenFileDialog())
            {
                dlg.Title = "选择 ESP32-S3 合并完整固件 (.bin) 或应用固件 (.ino.bin)";
                dlg.Filter = "ESP32 Firmware (*.bin)|*.bin|All Files (*.*)|*.*";
                if (dlg.ShowDialog(this) == DialogResult.OK)
                {
                    SelectFirmware(dlg.FileName);
                }
            }
        }

        private void RefreshPorts()
        {
            _cbPort.Items.Clear();
            List<PortItem> list = new List<PortItem>();
            HashSet<string> seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

            try
            {
                Regex comRe = new Regex(@"\((COM\d+)\)", RegexOptions.IgnoreCase);
                using (ManagementObjectSearcher mos = new ManagementObjectSearcher(
                    "SELECT Name, PNPDeviceID FROM Win32_PnPEntity WHERE Name LIKE '%(COM%'"))
                {
                    foreach (ManagementObject obj in mos.Get())
                    {
                        string name = obj["Name"] != null ? obj["Name"].ToString() : "";
                        string pnp = obj["PNPDeviceID"] != null ? obj["PNPDeviceID"].ToString().ToUpperInvariant() : "";
                        Match m = comRe.Match(name);
                        if (!m.Success) continue;
                        string port = m.Groups[1].Value.ToUpperInvariant();
                        if (seen.Contains(port)) continue;
                        seen.Add(port);

                        int prio = 1;
                        string tag = "";
                        if (pnp.Contains("VID_303A")) { prio = 3; tag = " [推荐: ESP32-S3 原生USB]"; }
                        else if (pnp.Contains("VID_1A86") || pnp.Contains("VID_10C4")) { prio = 2; tag = " [串口芯片]"; }

                        PortItem item = new PortItem();
                        item.PortName = port;
                        item.Priority = prio;
                        item.DisplayText = port + " — " + name + tag;
                        list.Add(item);
                    }
                }
            }
            catch { }

            try
            {
                string[] rawPorts = SerialPort.GetPortNames();
                for (int i = 0; i < rawPorts.Length; ++i)
                {
                    string p = rawPorts[i].ToUpperInvariant();
                    if (!seen.Contains(p))
                    {
                        seen.Add(p);
                        PortItem item = new PortItem();
                        item.PortName = p;
                        item.Priority = 0;
                        item.DisplayText = p;
                        list.Add(item);
                    }
                }
            }
            catch { }

            list.Sort(delegate(PortItem a, PortItem b)
            {
                int c = b.Priority.CompareTo(a.Priority);
                if (c != 0) return c;
                return string.Compare(a.PortName, b.PortName, StringComparison.OrdinalIgnoreCase);
            });

            for (int i = 0; i < list.Count; ++i) _cbPort.Items.Add(list[i]);

            if (_cbPort.Items.Count > 0)
            {
                _cbPort.SelectedIndex = 0;
                AppendLog("[串口] 检测到 " + list.Count + " 个串口，已自动预选: " + list[0].PortName);
            }
            else
            {
                AppendLog("[串口] 未检测到任何 COM 端口。请确认数据线支持数据传输，或按住 BOOT + 点按 RST。");
                SetStatus("未检测到串口，请插入主板后点击“刷新串口”。", ColWarn);
            }
        }

        private void SetControlsBusy(bool busy)
        {
            if (InvokeRequired)
            {
                try { BeginInvoke(new Action<bool>(SetControlsBusy), busy); } catch { }
                return;
            }
            _flashing = busy;
            _btnFlash.Enabled = !busy;
            _btnBrowse.Enabled = !busy;
            _btnRefresh.Enabled = !busy;
            _cbPort.Enabled = !busy;
            _cbBaud.Enabled = !busy;
            _chkErase.Enabled = !busy;
            _btnStop.Enabled = busy;
        }

        private void OnStartFlash(object sender, EventArgs e)
        {
            if (_flashing) return;

            if (string.IsNullOrEmpty(_esptoolPath) || !File.Exists(_esptoolPath))
            {
                MessageBox.Show(this, "未找到 bin\\esptool.exe，无法执行烧录。", "缺少工具", MessageBoxButtons.OK, MessageBoxIcon.Error);
                return;
            }

            string fwPath = _txtFirmware.Text.Trim();
            if (string.IsNullOrEmpty(fwPath) || !File.Exists(fwPath))
            {
                MessageBox.Show(this, "请先选择有效的 .bin 固件文件。", "未选择固件", MessageBoxButtons.OK, MessageBoxIcon.Warning);
                return;
            }

            bool isMerged = CheckMergedPartitionMagic(fwPath);
            bool isStandaloneApp = (!isMerged) && IsStandaloneAppBin(fwPath);
            bool doErase = _chkErase.Checked;

            if (isStandaloneApp && doErase)
            {
                MessageBox.Show(this,
                    "当前选择的是纯应用固件 (.ino.bin)，不含引导与分区表。\r\n" +
                    "勾选“彻底擦除整片 Flash”后只刷纯应用固件会导致无法启动，请取消勾选或改选 full.bin 合并固件。",
                    "禁止组合", MessageBoxButtons.OK, MessageBoxIcon.Warning);
                return;
            }

            if (!isMerged && !isStandaloneApp)
            {
                DialogResult dr = MessageBox.Show(this,
                    "未识别到标准 ESP32-S3 分区表或应用镜像魔数，直接写入可能导致无法启动。\r\n\r\n确定仍要继续烧录吗？",
                    "固件格式提醒", MessageBoxButtons.YesNo, MessageBoxIcon.Warning);
                if (dr != DialogResult.Yes) return;
            }

            PortItem portItem = _cbPort.SelectedItem as PortItem;
            if (portItem == null)
            {
                MessageBox.Show(this, "请先连接 ESP32-S3 并点击“刷新串口”选择 COM 端口。", "未选择串口", MessageBoxButtons.OK, MessageBoxIcon.Warning);
                return;
            }

            string port = portItem.PortName;
            string baud = _cbBaud.SelectedItem != null ? _cbBaud.SelectedItem.ToString() : "921600";

            _txtLog.Clear();
            lock (_errLogBuf) { _errLogBuf.Length = 0; }
            SetProgress(0);
            SetControlsBusy(true);
            SetStatus(string.Format("正在通过 {0} ({1} bps) 烧录 ESP32-S3...", port, baud), ColVfd);

            Thread t = new Thread(delegate()
            {
                RunFlashWorker(port, baud, fwPath, doErase, isMerged, isStandaloneApp);
            });
            t.IsBackground = true;
            t.Start();
        }

        private string Opt(string v5, string v4)
        {
            return _esptoolIsV5 ? v5 : v4;
        }

        private void RunFlashWorker(string port, string baud, string fwPath, bool doErase, bool isMerged, bool isStandaloneApp)
        {
            string tempDir = null;
            try
            {
                string cmdErase = Opt("erase-flash", "erase_flash");
                string cmdWrite = Opt("write-flash", "write_flash");
                string argBeforeDef = Opt("--before default-reset", "--before default_reset");
                string argAfterNone = Opt("--after no-reset", "--after no_reset");
                string argAfterHard = Opt("--after hard-reset", "--after hard_reset");
                // CRITICAL: Always flash ESP32-S3 bootloader header with DIO mode (matching Arduino-ESP32 boards.txt).
                // ROM bootloader loads 2nd-stage bootloader in DIO, then bootloader_qio_80m switches to QIO for app0.
                string argFlashDio = Opt("--flash-mode dio --flash-freq 80m --flash-size 16MB",
                                         "--flash_mode dio --flash_freq 80m --flash_size 16MB");
                string argFlashKeep = Opt("--flash-mode keep --flash-freq keep --flash-size keep",
                                          "--flash_mode keep --flash_freq keep --flash_size keep");

                if (doErase)
                {
                    AppendLog("=== 步骤 1/2：正在彻底擦除整片 16MB Flash (清空旧配置) ===");
                    SetStatus("正在擦除整片 Flash，请勿断开数据线...", ColWarn);
                    string eraseArgs = string.Format("--chip esp32s3 --port {0} --baud {1} {2} {3} {4}",
                        port, baud, argBeforeDef, argAfterNone, cmdErase);
                    int rcErase = RunEsptool(eraseArgs, null);
                    if (rcErase != 0)
                    {
                        FinishFailure("擦除 Flash 失败 (退出码 " + rcErase + ")");
                        return;
                    }
                    SetProgress(10);
                }

                List<FlashSegment> segments = new List<FlashSegment>();
                bool nvsPreserved = false;
                bool useDioFlag = false;

                if (isMerged)
                {
                    int nvsOff, nvsSize;
                    bool hasNvs = TryParseNvsRegion(fwPath, out nvsOff, out nvsSize);
                    int bootLen = ParseEspImageLength(fwPath, 0x0, 0x8000);
                    long fileLen = new FileInfo(fwPath).Length;

                    tempDir = Path.Combine(Path.GetTempPath(), "vfd_flasher_" + Guid.NewGuid().ToString("N"));
                    Directory.CreateDirectory(tempDir);

                    int pBase = doErase ? 10 : 0;
                    int segBootLen = (bootLen > 0) ? bootLen : 0x8000;
                    useDioFlag = (bootLen > 0);

                    if (!doErase && hasNvs)
                    {
                        nvsPreserved = true;
                        AppendLog(string.Format("=== 保配置升级模式：已识别 NVS 分区 0x{0:X}..0x{1:X} ({2} KB)，物理跳过该区域 ===",
                            nvsOff, nvsOff + nvsSize, nvsSize / 1024));
                    }
                    else
                    {
                        AppendLog("=== 全新整机写入模式：按 4 段标准结构写入（自动锁定 0x0 引导为 DIO 模式） ===");
                    }

                    string segBoot = Path.Combine(tempDir, "seg0_boot.bin");
                    SliceFile(fwPath, 0x0, segBootLen, segBoot);
                    segments.Add(new FlashSegment { Address = 0x0, FilePath = segBoot, ProgressStart = pBase, ProgressEnd = pBase + 5, Label = "bootloader" });

                    int partLen = hasNvs ? (nvsOff - 0x8000) : 0x1000;
                    string segPart = Path.Combine(tempDir, "seg1_part.bin");
                    SliceFile(fwPath, 0x8000, partLen, segPart);
                    segments.Add(new FlashSegment { Address = 0x8000, FilePath = segPart, ProgressStart = pBase + 5, ProgressEnd = pBase + 7, Label = "partitions" });

                    int postNvs = hasNvs ? (nvsOff + nvsSize) : 0xE000;
                    if (postNvs < 0x10000 && fileLen > 0x10000)
                    {
                        string segOta = Path.Combine(tempDir, "seg2_ota.bin");
                        SliceFile(fwPath, postNvs, 0x10000 - postNvs, segOta);
                        segments.Add(new FlashSegment { Address = postNvs, FilePath = segOta, ProgressStart = pBase + 7, ProgressEnd = pBase + 10, Label = "boot_app0" });

                        string segApp = Path.Combine(tempDir, "seg3_app.bin");
                        SliceFile(fwPath, 0x10000, fileLen - 0x10000, segApp);
                        segments.Add(new FlashSegment { Address = 0x10000, FilePath = segApp, ProgressStart = pBase + 10, ProgressEnd = 100, Label = "app0" });
                    }
                    else if (fileLen > postNvs)
                    {
                        string segTail = Path.Combine(tempDir, "seg2_tail.bin");
                        SliceFile(fwPath, postNvs, fileLen - postNvs, segTail);
                        segments.Add(new FlashSegment { Address = postNvs, FilePath = segTail, ProgressStart = pBase + 7, ProgressEnd = 100, Label = "app" });
                    }
                }
                else if (!doErase && isStandaloneApp)
                {
                    nvsPreserved = true;
                    useDioFlag = false;
                    AppendLog("=== 纯应用升级模式：复位 otadata(0xE000) 并写入 0x10000，完整保留引导与 NVS 配置 ===");
                    // P1-5: clear 8 KB otadata (0xFF) so bootloader always boots app0 even after a prior ArduinoOTA!
                    string segOtaReset = Path.Combine(tempDir, "seg0_otadata_ff.bin");
                    byte[] ff = new byte[0x2000];
                    for (int k = 0; k < ff.Length; k++) ff[k] = 0xFF;
                    File.WriteAllBytes(segOtaReset, ff);
                    segments.Add(new FlashSegment { Address = 0xE000, FilePath = segOtaReset, ProgressStart = 0, ProgressEnd = 4, Label = "otadata_rst" });
                    segments.Add(new FlashSegment { Address = 0x10000, FilePath = fwPath, ProgressStart = 4, ProgressEnd = 100, Label = "app0" });
                }

                if (segments.Count == 0)
                {
                    AppendLog("=== 完整写入模式：将完整镜像写入 0x0 ===");
                    segments.Add(new FlashSegment { Address = 0x0, FilePath = fwPath, ProgressStart = doErase ? 10 : 0, ProgressEnd = 100, Label = "full" });
                }

                StringBuilder segArgSb = new StringBuilder();
                StringBuilder summarySb = new StringBuilder();
                for (int i = 0; i < segments.Count; ++i)
                {
                    FlashSegment seg = segments[i];
                    long sz = new FileInfo(seg.FilePath).Length;
                    segArgSb.AppendFormat(" 0x{0:x} \"{1}\"", seg.Address, seg.FilePath);
                    if (i > 0) summarySb.Append(" + ");
                    summarySb.AppendFormat("0x{0:X}({1} {2}B)", seg.Address, seg.Label, sz);
                }
                AppendLog("[分段计划] " + summarySb.ToString());

                SetStatus(nvsPreserved
                    ? "正在写入固件（跳过 NVS 配置区 + DIO 安全引导），请保持 USB 连接稳定..."
                    : "正在写入完整固件（DIO 安全引导），请保持 USB 连接稳定...", ColVfd);

                string flashFlags = useDioFlag ? argFlashDio : argFlashKeep;
                string writeArgs = string.Format("--chip esp32s3 --port {0} --baud {1} {2} {3} {4} -z {5}{6}",
                    port, baud, argBeforeDef, argAfterHard, cmdWrite, flashFlags, segArgSb.ToString());

                int rcWrite = RunEsptool(writeArgs, segments);
                if (rcWrite == 0)
                {
                    SetProgress(100);
                    SetStatus(nvsPreserved ? "保配置升级成功！主板已自动复位启动。" : "全新烧录成功！主板已自动复位启动。", ColVfd);
                    AppendLog("\r\n[完成] 烧录并校验成功！");
                    if (nvsPreserved)
                    {
                        ShowFinishedBox(true,
                            "固件烧录成功，ESP32-S3 已自动复位启动！\r\n\r\n" +
                            "• 本次写入已物理跳过 NVS 分区，原有的 Wi-Fi、城市、通知与信息卡配置均已完整保留。\r\n" +
                            "• 稍候 5 秒后可直接访问设备 IP 或 vfd.local；新板首次使用请连接热点 VFD-Terminal（密码 vfd12345）打开 192.168.4.1 极速配网。");
                    }
                    else
                    {
                        ShowFinishedBox(true,
                            "整片擦除并烧录成功，ESP32-S3 已自动复位启动！\r\n\r\n" +
                            "请连入热点 VFD-Terminal（密码 vfd12345），浏览器打开 192.168.4.1 自动进入暗夜 505nm 极速配网页面扫描并连接 2.4G Wi-Fi。");
                    }
                }
                else
                {
                    FinishFailure("固件写入失败 (退出码 " + rcWrite + ")");
                }
            }
            catch (Exception ex)
            {
                FinishFailure("执行异常: " + ex.Message);
            }
            finally
            {
                if (!string.IsNullOrEmpty(tempDir))
                {
                    try { Directory.Delete(tempDir, true); } catch { }
                }
                SetControlsBusy(false);
            }
        }

        private int RunEsptool(string args, List<FlashSegment> segments)
        {
            AppendLog("> esptool.exe " + args);
            Process p = new Process();
            p.StartInfo.FileName = _esptoolPath;
            p.StartInfo.Arguments = args;
            p.StartInfo.UseShellExecute = false;
            p.StartInfo.CreateNoWindow = true;
            p.StartInfo.RedirectStandardOutput = true;
            p.StartInfo.RedirectStandardError = true;
            p.StartInfo.StandardOutputEncoding = Encoding.UTF8;
            p.StartInfo.StandardErrorEncoding = Encoding.UTF8;

            int segIdx = 0;
            object segLock = new object();

            DataReceivedEventHandler onLine = delegate(object s, DataReceivedEventArgs ev)
            {
                if (string.IsNullOrEmpty(ev.Data)) return;
                string line = ev.Data;
                lock (_errLogBuf) { _errLogBuf.AppendLine(line); }
                AppendLog(line);

                if (segments != null && segments.Count > 0)
                {
                    lock (segLock)
                    {
                        int cur = segIdx < segments.Count ? segIdx : segments.Count - 1;
                        FlashSegment seg = segments[cur];
                        Match m = PctRegex.Match(line);
                        if (m.Success)
                        {
                            int pct;
                            if (int.TryParse(m.Groups[1].Value, out pct))
                            {
                                int mapped = seg.ProgressStart + ((seg.ProgressEnd - seg.ProgressStart) * pct) / 100;
                                SetProgress(mapped);
                            }
                        }
                        if (line.IndexOf("Hash of data verified", StringComparison.OrdinalIgnoreCase) >= 0)
                        {
                            SetProgress(seg.ProgressEnd);
                            if (segIdx + 1 < segments.Count) segIdx++;
                        }
                    }
                }
            };

            p.OutputDataReceived += onLine;
            p.ErrorDataReceived += onLine;

            lock (_procLock) { _proc = p; }
            try
            {
                p.Start();
                p.BeginOutputReadLine();
                p.BeginErrorReadLine();
                p.WaitForExit();
                return p.ExitCode;
            }
            finally
            {
                lock (_procLock) { if (_proc == p) _proc = null; }
                try { p.Dispose(); } catch { }
            }
        }

        private void FinishFailure(string summary)
        {
            string log;
            lock (_errLogBuf) { log = _errLogBuf.ToString().ToLowerInvariant(); }
            string advice = "请查看下方日志，检查数据线与串口设置后重试。";

            if (log.Contains("access is denied") || log.Contains("could not open port") || log.Contains("permissionerror"))
            {
                advice = "原因：串口被其他程序占用。\r\n解决：请关闭 Arduino 串口监视器，或先停止 PC 性能监控的串口推送，再点重试。";
            }
            else if (log.Contains("no serial data received") || log.Contains("failed to connect") || log.Contains("wrong boot mode"))
            {
                advice = "原因：芯片未成功进入下载模式。\r\n解决：按住板载 BOOT(SW2) 不放 → 点按一下 RST(SW1) 复位 → 松开 BOOT 后重新点击烧录。";
            }
            else if (log.Contains("md5 of file does not match") || log.Contains("packet content transfer stopped") || log.Contains("timed out"))
            {
                advice = "原因：高速串口通信丢包。\r\n解决：请将波特率下拉框改为 460800 或 115200，或换一根更短的数据线后重试。";
            }
            else if (log.Contains("this chip is esp32") && !log.Contains("esp32-s3"))
            {
                advice = "原因：芯片型号不匹配。\r\n解决：本固件仅适用于 ESP32-S3-N16R8，请确认连接的是正确主板。";
            }

            SetStatus("烧录失败：" + summary, ColDanger);
            ShowFinishedBox(false, summary + "\r\n\r\n" + advice);
        }

        private void ShowFinishedBox(bool ok, string msg)
        {
            if (InvokeRequired)
            {
                try { BeginInvoke(new Action<bool, string>(ShowFinishedBox), ok, msg); } catch { }
                return;
            }
            MessageBox.Show(this, msg, ok ? "烧录成功" : "烧录失败",
                MessageBoxButtons.OK, ok ? MessageBoxIcon.Information : MessageBoxIcon.Error);
        }

        private void OnStopFlash(object sender, EventArgs e)
        {
            lock (_procLock)
            {
                if (_proc != null)
                {
                    try { if (!_proc.HasExited) _proc.Kill(); } catch { }
                }
            }
            AppendLog("[用户操作] 已手动中止烧录进程。");
            SetStatus("已中止。", ColWarn);
        }

        private void OnFormClosing(object sender, FormClosingEventArgs e)
        {
            if (_flashing)
            {
                DialogResult dr = MessageBox.Show(this, "正在烧录固件，强行退出可能导致芯片固件不完整。\r\n确定要中止并退出吗？",
                    "确认退出", MessageBoxButtons.YesNo, MessageBoxIcon.Warning);
                if (dr != DialogResult.Yes)
                {
                    e.Cancel = true;
                    return;
                }
                OnStopFlash(sender, EventArgs.Empty);
            }
        }
    }

    internal static class Program
    {
        [STAThread]
        public static void Main()
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new MainForm());
        }
    }
}
