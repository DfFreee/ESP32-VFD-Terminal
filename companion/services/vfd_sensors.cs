// ============================================================================
// vfd_sensors.cs — read real CPU/GPU/MEM sensors via LibreHardwareMonitorLib
//
// Why this exists: the old sender "estimated" CPU temperature and package power
// from a load curve, which is why the VFD showed numbers that matched nothing.
// This tiny helper opens LHM's own Hardware API (no GUI, no WMI, no web server)
// and writes one JSON line per second that pc_monitor_sender.py can parse.
//
// Build (in-box .NET Framework compiler, next to LibreHardwareMonitorLib.dll):
//   csc /target:exe /out:vfd_sensors.exe vfd_sensors.cs ^
//       /r:LibreHardwareMonitorLib.dll /r:System.Text.Json.dll
//
// Needs elevation once per boot (LHM's driver is kernel-level). Run it with
// "Start-Process -Verb RunAs" or a scheduled task set to highest privileges.
// ============================================================================
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Text;
using System.Threading;
using LibreHardwareMonitor.Hardware;

namespace VfdSensors
{
    sealed class Visitor : IVisitor
    {
        public void VisitComputer(IComputer computer) { computer.Traverse(this); }
        public void VisitHardware(IHardware hardware)
        {
            hardware.Update();
            foreach (IHardware sub in hardware.SubHardware) sub.Accept(this);
        }
        public void VisitSensor(ISensor sensor) { }
        public void VisitParameter(IParameter parameter) { }
    }

    static class Program
    {
        // FW-COMP-02: load LibreHardwareMonitor / System.Text.Json dependencies from services/sensors/
        static Program()
        {
            AppDomain.CurrentDomain.AssemblyResolve += delegate(object sender, ResolveEventArgs args)
            {
                try
                {
                    string name = new AssemblyName(args.Name).Name + ".dll";
                    string baseDir = AppDomain.CurrentDomain.BaseDirectory;
                    string[] dirs = new string[] {
                        Path.Combine(baseDir, "sensors"),
                        Path.Combine(baseDir, "services", "sensors"),
                        baseDir
                    };
                    for (int i = 0; i < dirs.Length; i++)
                    {
                        string p = Path.Combine(dirs[i], name);
                        if (File.Exists(p)) return Assembly.LoadFrom(p);
                    }
                }
                catch { }
                return null;
            };
        }

        static string OutPath()
        {
            string dir = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "VFD_Terminal");
            Directory.CreateDirectory(dir);
            return Path.Combine(dir, "sensors.json");
        }

        static void Main(string[] args)
        {
            int intervalMs = 1000;
            string outPath = OutPath();
            bool once = false;
            for (int i = 0; i < args.Length; i++)
            {
                if (args[i] == "--interval" && i + 1 < args.Length) int.TryParse(args[++i], out intervalMs);
                else if (args[i] == "--out" && i + 1 < args.Length) outPath = args[++i];
                else if (args[i] == "--once") once = true;
            }
            if (intervalMs < 200) intervalMs = 200;

            Computer computer = new Computer
            {
                IsCpuEnabled = true,
                IsGpuEnabled = true,
                IsMemoryEnabled = true,
                IsMotherboardEnabled = true,
            };
            computer.Open();

            Console.WriteLine("[sensors] writing " + outPath + " every " + intervalMs + " ms (Ctrl+C to stop)");
            Visitor v = new Visitor();
            while (true)
            {
                try
                {
                    computer.Accept(v);
                    string json = Snapshot(computer);
                    string tmpPath = outPath + ".tmp";
                    File.WriteAllText(tmpPath, json, new UTF8Encoding(false));
                    // P1-8: atomic File.Replace with retry so concurrent readers never see a missing file
                    for (int attempt = 0; attempt < 4; attempt++)
                    {
                        try
                        {
                            if (File.Exists(outPath)) File.Replace(tmpPath, outPath, null, true);
                            else File.Move(tmpPath, outPath);
                            break;
                        }
                        catch (IOException) { if (attempt == 3) throw; Thread.Sleep(25); }
                        catch (UnauthorizedAccessException) { if (attempt == 3) throw; Thread.Sleep(25); }
                    }
                    if (once) { Console.WriteLine(json); return; }
                }
                catch (Exception ex)
                {
                    Console.WriteLine("[sensors] " + ex.Message);
                }
                Thread.Sleep(intervalMs);
            }
        }

        static string Snapshot(Computer computer)
        {
            double cpuTemp = double.NaN, cpuPower = double.NaN, cpuClock = 0, cpuLoad = double.NaN;
            double cpuClockEff = 0, cpuClockAvg = 0;
            double gpuTemp = double.NaN, gpuPower = double.NaN, gpuLoad = double.NaN;
            double gpuClock = 0, vramUsed = 0, vramTotal = 0;
            double memUsedPct = double.NaN, memUsedGb = 0, memTotalGb = 0;
            double fanRpm = double.NaN, cpuVolt = double.NaN;
            StringBuilder cores = new StringBuilder();

            foreach (IHardware hw in computer.Hardware)
            {
                hw.Update();
                if (hw.HardwareType == HardwareType.Cpu)
                {
                    double maxCore = double.NaN;
                    foreach (ISensor s in hw.Sensors)
                    {
                        if (s.Value == null) continue;
                        double val = s.Value.Value;
                        switch (s.SensorType)
                        {
                            case SensorType.Temperature:
                                bool isPackage = s.Name.IndexOf("Package", StringComparison.OrdinalIgnoreCase) >= 0
                                              || s.Name.IndexOf("Tctl", StringComparison.OrdinalIgnoreCase) >= 0
                                              || s.Name.IndexOf("CPU", StringComparison.OrdinalIgnoreCase) == 0;
                                if (isPackage) cpuTemp = val;
                                if (val > maxCore || double.IsNaN(maxCore)) maxCore = val;
                                if (s.Name.IndexOf("Core #", StringComparison.OrdinalIgnoreCase) >= 0)
                                {
                                    if (cores.Length > 0) cores.Append(',');
                                    cores.Append(val.ToString("F0", CultureInfo.InvariantCulture));
                                }
                                break;
                            case SensorType.Power:
                                if (s.Name.IndexOf("Package", StringComparison.OrdinalIgnoreCase) >= 0
                                    || s.Name.IndexOf("CPU", StringComparison.OrdinalIgnoreCase) >= 0)
                                    cpuPower = val;
                                break;
                            case SensorType.Clock:
                                // Task Manager shows the *effective* clock (avg core clock x
                                // performance %), not the boost multiplier. Prefer LHM's
                                // "Cores (Average Effective)", then the plain average, then max.
                                if (s.Name.IndexOf("Average Effective", StringComparison.OrdinalIgnoreCase) >= 0)
                                    cpuClockEff = val;
                                else if (s.Name.IndexOf("Average", StringComparison.OrdinalIgnoreCase) >= 0)
                                    cpuClockAvg = val;
                                else if (s.Name.IndexOf("Bus", StringComparison.OrdinalIgnoreCase) < 0 && val > cpuClock)
                                    cpuClock = val;
                                break;
                            case SensorType.Load:
                                if (s.Name.IndexOf("Total", StringComparison.OrdinalIgnoreCase) >= 0)
                                    cpuLoad = val;
                                break;
                            case SensorType.Voltage:
                                if (s.Name.IndexOf("Core", StringComparison.OrdinalIgnoreCase) >= 0 && double.IsNaN(cpuVolt))
                                    cpuVolt = val;
                                break;
                        }
                    }
                    if (double.IsNaN(cpuTemp) && !double.IsNaN(maxCore)) cpuTemp = maxCore;
                }
                else if (hw.HardwareType == HardwareType.GpuNvidia || hw.HardwareType == HardwareType.GpuAmd
                         || hw.HardwareType == HardwareType.GpuIntel)
                {
                    foreach (ISensor s in hw.Sensors)
                    {
                        if (s.Value == null) continue;
                        double val = s.Value.Value;
                        switch (s.SensorType)
                        {
                            case SensorType.Temperature:
                                if (double.IsNaN(gpuTemp) || s.Name.IndexOf("Core", StringComparison.OrdinalIgnoreCase) >= 0)
                                    gpuTemp = val;
                                break;
                            case SensorType.Power: gpuPower = val; break;
                            case SensorType.Load:
                                if (s.Name.IndexOf("Core", StringComparison.OrdinalIgnoreCase) >= 0
                                    || s.Name.IndexOf("GPU", StringComparison.OrdinalIgnoreCase) >= 0)
                                    gpuLoad = val;
                                break;
                            case SensorType.SmallData:
                            case SensorType.Data:
                                // "GPU Memory Used/Total" are SmallData(MB); VRAM % is Load.
                                if (s.Name.IndexOf("Memory Used", StringComparison.OrdinalIgnoreCase) >= 0
                                    || s.Name.IndexOf("VRAM Used", StringComparison.OrdinalIgnoreCase) >= 0)
                                    vramUsed = val;
                                else if (s.Name.IndexOf("Memory Total", StringComparison.OrdinalIgnoreCase) >= 0
                                      || s.Name.IndexOf("VRAM Total", StringComparison.OrdinalIgnoreCase) >= 0)
                                    vramTotal = val;
                                break;
                            case SensorType.Clock:
                                if (s.Name.IndexOf("Core", StringComparison.OrdinalIgnoreCase) >= 0 && val > gpuClock)
                                    gpuClock = val;
                                break;
                        }
                    }
                }
                else if (hw.HardwareType == HardwareType.Memory)
                {
                    foreach (ISensor s in hw.Sensors)
                    {
                        if (s.Value == null) continue;
                        double val = s.Value.Value;
                        if (s.SensorType == SensorType.Load &&
                            s.Name.IndexOf("Memory", StringComparison.OrdinalIgnoreCase) >= 0)
                            memUsedPct = val;
                        if (s.SensorType == SensorType.Data &&
                            s.Name.IndexOf("Used", StringComparison.OrdinalIgnoreCase) >= 0)
                            memUsedGb = val;
                        if (s.SensorType == SensorType.Data &&
                            s.Name.IndexOf("Total", StringComparison.OrdinalIgnoreCase) >= 0)
                            memTotalGb = val;
                    }
                }
                else if (hw.HardwareType == HardwareType.Motherboard)
                {
                    foreach (IHardware sub in hw.SubHardware)
                    {
                        sub.Update();
                        foreach (ISensor s in sub.Sensors)
                        {
                            if (s.Value != null && s.SensorType == SensorType.Fan && double.IsNaN(fanRpm))
                                fanRpm = s.Value.Value;
                        }
                    }
                }
            }

            StringBuilder sb = new StringBuilder(512);
            sb.Append('{');
            Num(sb, "cpu_temp", cpuTemp); sb.Append(',');
            Num(sb, "cpu_power", cpuPower); sb.Append(',');
            // V3.8.9: prefer the real core clock (what CPU-Z / Task Manager's 'Speed' shows).
            // 'Average Effective' is the C-state compensated clock and reads ~0.6-2 GHz at idle,
            // which made the panel show 0.9G - technically right but useless to a human.
            double cpuClockOut = (cpuClockAvg > 0) ? cpuClockAvg : ((cpuClock > 0) ? cpuClock : cpuClockEff);
            Num(sb, "cpu_clock_mhz", cpuClockOut); sb.Append(',');
            Num(sb, "cpu_load", cpuLoad); sb.Append(',');
            Num(sb, "cpu_volt", cpuVolt); sb.Append(',');
            Num(sb, "gpu_temp", gpuTemp); sb.Append(',');
            Num(sb, "gpu_power", gpuPower); sb.Append(',');
            Num(sb, "gpu_load", gpuLoad); sb.Append(',');
            Num(sb, "gpu_clock_mhz", gpuClock); sb.Append(',');
            Num(sb, "vram_used_mb", vramUsed); sb.Append(',');
            Num(sb, "vram_total_mb", vramTotal); sb.Append(',');
            Num(sb, "mem_used_pct", memUsedPct); sb.Append(',');
            Num(sb, "mem_used_gb", memUsedGb); sb.Append(',');
            Num(sb, "mem_total_gb", memTotalGb); sb.Append(',');
            Num(sb, "fan_rpm", fanRpm); sb.Append(',');
            sb.Append("\"cores\":\"").Append(cores).Append("\",");
            sb.Append("\"ts\":").Append(DateTimeOffset.UtcNow.ToUnixTimeSeconds());
            sb.Append('}');
            return sb.ToString();
        }

        static void Num(StringBuilder sb, string key, double v)
        {
            sb.Append('"').Append(key).Append("\":");
            if (double.IsNaN(v) || double.IsInfinity(v)) sb.Append("null");
            else sb.Append(v.ToString("F2", CultureInfo.InvariantCulture));
        }
    }
}
