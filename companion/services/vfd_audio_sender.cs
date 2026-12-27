// ============================================================================
// vfd_audio_sender.cs — VFD V3.8 desktop audio visualizer / lyrics feeder
//
// Zero external dependency. Compile with the in-box .NET Framework 4.8 compiler:
//   csc /target:exe /out:vfd_audio_sender.exe vfd_audio_sender.cs ^
//       /r:System.Drawing.dll /r:System.Security.dll
//
// What it does (every packet goes to the ESP32 on UDP 4214, AppAudio page):
//   0x02 SPECTRUM   : WASAPI loopback on the default render device -> 1024-pt Hann
//                     FFT -> 128 log-spaced bands (40 Hz..16 kHz) -> uint8[128],
//                     V3.8.31 stereo extension: payload is 128+2 bytes where
//                     [128]=true left VU and [129]=true right VU (0..255, shared AGC).
//                     Older 32/128-byte receivers simply ignore the 2-byte tail.
//   0x03 LYRICS     : ASCII/UTF-8 text fallback when no synced LRC is available
//   0x05 LYRIC_BMP  : current lyric line rasterized to a 1-bit strip via GDI+
//                     (SingleBitPerPixelGridFit), so ANY language renders correctly
//                     without the firmware carrying a CJK font.
//
// Track detection: SMTC (Windows.Media.Control) is not reachable from plain
// csc/NetFx code, so the active player is identified from its window title
// (NetEase/QQMusic/Spotify/Groove/browsers). Lyrics come from lrclib.net and are
// cached under %LOCALAPPDATA%\VFD_Terminal\lrc_cache\<sha1>.lrc.
// ============================================================================
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Text;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;

namespace VfdAudio
{
    // ------------------------------------------------------------------ protocol
    static class Proto
    {
        public static byte Crc8(byte[] data, int off, int len)
        {
            byte crc = 0;
            for (int i = 0; i < len; i++)
            {
                crc ^= data[off + i];
                for (int b = 0; b < 8; b++)
                    crc = (byte)((crc & 0x80) != 0 ? ((crc << 1) ^ 0x07) : (crc << 1));
            }
            return crc;
        }

        public static byte[] Frame(byte type, byte[] payload)
        {
            int n = payload.Length;
            byte[] pkt = new byte[5 + n + 1];
            pkt[0] = 0xAA; pkt[1] = 0x55; pkt[2] = type;
            pkt[3] = (byte)(n & 0xFF); pkt[4] = (byte)((n >> 8) & 0xFF);
            Array.Copy(payload, 0, pkt, 5, n);
            pkt[5 + n] = Crc8(pkt, 2, n + 3);
            return pkt;
        }
    }

    // -------------------------------------------------------------- WASAPI interop
    [ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")]
    class MMDeviceEnumeratorComObject { }

    enum EDataFlow { eRender = 0, eCapture = 1, eAll = 2 }
    enum ERole { eConsole = 0, eMultimedia = 1, eCommunications = 2 }

    [ComImport, Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IMMDeviceEnumerator
    {
        int EnumAudioEndpoints(EDataFlow dataFlow, int stateMask, out IntPtr devices);
        [PreserveSig] int GetDefaultAudioEndpoint(EDataFlow dataFlow, ERole role, out IMMDevice device);
        [PreserveSig] int GetDevice(string id, out IMMDevice device);
        [PreserveSig] int RegisterEndpointNotificationCallback(IntPtr client);
        [PreserveSig] int UnregisterEndpointNotificationCallback(IntPtr client);
    }

    [ComImport, Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IMMDevice
    {
        [PreserveSig] int Activate(ref Guid iid, int clsCtx, IntPtr activationParams,
                                   [MarshalAs(UnmanagedType.IUnknown)] out object iface);
        [PreserveSig] int OpenPropertyStore(int access, out IntPtr store);
        [PreserveSig] int GetId(out IntPtr id);
        [PreserveSig] int GetState(out int state);
    }

    [ComImport, Guid("1CB9AD4C-DBFA-4C32-B178-C2F568A703B2"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IAudioClient
    {
        [PreserveSig] int Initialize(int shareMode, int streamFlags, long bufferDuration, long periodicity,
                                     IntPtr format, IntPtr audioSessionGuid);
        [PreserveSig] int GetBufferSize(out uint frames);
        [PreserveSig] int GetStreamLatency(out long latency);
        [PreserveSig] int GetCurrentPadding(out uint padding);
        [PreserveSig] int IsFormatSupported(int shareMode, IntPtr format, out IntPtr closest);
        [PreserveSig] int GetMixFormat(out IntPtr format);
        [PreserveSig] int GetDevicePeriod(out long defaultPeriod, out long minPeriod);
        [PreserveSig] int Start();
        [PreserveSig] int Stop();
        [PreserveSig] int Reset();
        [PreserveSig] int SetEventHandle(IntPtr h);
        [PreserveSig] int GetService(ref Guid iid, [MarshalAs(UnmanagedType.IUnknown)] out object svc);
    }

    [ComImport, Guid("C8ADBD64-E71E-48A0-A4DE-185C395CD317"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IAudioCaptureClient
    {
        [PreserveSig] int GetBuffer(out IntPtr data, out uint frames, out uint flags, out ulong pos, out ulong qpc);
        [PreserveSig] int ReleaseBuffer(uint frames);
        [PreserveSig] int GetNextPacketSize(out uint frames);
    }

    [StructLayout(LayoutKind.Sequential, Pack = 2)]
    struct WAVEFORMATEX
    {
        public ushort wFormatTag;
        public ushort nChannels;
        public uint nSamplesPerSec;
        public uint nAvgBytesPerSec;
        public ushort nBlockAlign;
        public ushort wBitsPerSample;
        public ushort cbSize;
    }

    sealed class LoopbackCapture : IDisposable
    {
        const int AUDCLNT_STREAMFLAGS_LOOPBACK = 0x00020000;
        const int AUDCLNT_S_BUFFER_EMPTY = 0x08890001;
        const int CLSCTX_ALL = 23;
        static readonly Guid KSDATAFORMAT_SUBTYPE_IEEE_FLOAT = new Guid("00000003-0000-0010-8000-00aa00389b71");

        IMMDeviceEnumerator enumerator;
        IMMDevice device;
        IAudioClient client;
        IAudioCaptureClient capture;
        Thread thread;
        volatile bool running;
        IntPtr mixFormatPtr;
        int deviceGen;

        public int SampleRate { get; private set; }
        public int Channels { get; private set; }
        public bool IsFloat { get; private set; }
        public int BitsPerSample { get; private set; }
        public int DeviceGen { get { return Interlocked.CompareExchange(ref deviceGen, 0, 0); } }

        readonly object gate = new object();
        long lastAudioTicks;              // Interlocked: last non-silent packet
        // V3.8.31: fixed stereo ring for the true L/R VU (~42.7 ms @ 48 kHz).
        // Zero allocation at runtime and fully independent of the mono FFT path.
        const int VU_N = 2048;
        readonly float[] ringL = new float[VU_N];
        readonly float[] ringR = new float[VU_N];
        int ringPos = 0;
        float[] fbuf, monoBuf;            // reusable decode buffers (no boxing)
        short[] sbuf;
        int[] ibuf;
        byte[] bbuf;
        readonly List<float> pending = new List<float>(1 << 16);

        void ReleaseCom()
        {
            try { if (client != null) client.Stop(); } catch { }
            if (mixFormatPtr != IntPtr.Zero) { try { Marshal.FreeCoTaskMem(mixFormatPtr); } catch { } mixFormatPtr = IntPtr.Zero; }
            if (capture != null) { try { Marshal.ReleaseComObject(capture); } catch { } capture = null; }
            if (client != null) { try { Marshal.ReleaseComObject(client); } catch { } client = null; }
            if (device != null) { try { Marshal.ReleaseComObject(device); } catch { } device = null; }
            if (enumerator != null) { try { Marshal.ReleaseComObject(enumerator); } catch { } enumerator = null; }
        }

        bool OpenDefaultEndpoint()
        {
            ReleaseCom();
            enumerator = (IMMDeviceEnumerator)(new MMDeviceEnumeratorComObject());
            if (enumerator.GetDefaultAudioEndpoint(EDataFlow.eRender, ERole.eMultimedia, out device) != 0)
                return false;

            Guid iid = typeof(IAudioClient).GUID;
            object obj;
            if (device.Activate(ref iid, CLSCTX_ALL, IntPtr.Zero, out obj) != 0) return false;
            client = (IAudioClient)obj;

            if (client.GetMixFormat(out mixFormatPtr) != 0) return false;
            WAVEFORMATEX wf = (WAVEFORMATEX)Marshal.PtrToStructure(mixFormatPtr, typeof(WAVEFORMATEX));
            SampleRate = (int)wf.nSamplesPerSec;
            Channels = Math.Max(1, (int)wf.nChannels);
            BitsPerSample = wf.wBitsPerSample;
            bool isFlt = (wf.wFormatTag == 3);
            if (wf.wFormatTag == 0xFFFE && wf.cbSize >= 22)
            {
                // WAVEFORMATEXTENSIBLE: SubFormat GUID starts at byte offset 24 (18 + 6)
                byte[] gb = new byte[16];
                Marshal.Copy(new IntPtr(mixFormatPtr.ToInt64() + 24), gb, 0, 16);
                isFlt = (new Guid(gb) == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
            }
            IsFloat = isFlt;

            // 200 ms shared-mode buffer keeps latency low without overrunning.
            long dur = 2000000L;
            if (client.Initialize(0 /*shared*/, AUDCLNT_STREAMFLAGS_LOOPBACK, dur, 0, mixFormatPtr, IntPtr.Zero) != 0)
                return false;

            Guid capIid = typeof(IAudioCaptureClient).GUID;
            object capObj;
            if (client.GetService(ref capIid, out capObj) != 0) return false;
            capture = (IAudioCaptureClient)capObj;

            if (client.Start() != 0) return false;
            Interlocked.Increment(ref deviceGen);
            return true;
        }

        public bool Start()
        {
            try
            {
                if (!OpenDefaultEndpoint()) { ReleaseCom(); return false; }
                running = true;
                thread = new Thread(Pump);
                thread.IsBackground = true;
                thread.Priority = ThreadPriority.AboveNormal;
                thread.Start();
                return true;
            }
            catch (Exception ex)
            {
                Console.WriteLine("[WASAPI] " + ex.Message);
                ReleaseCom();
                return false;
            }
        }

        void PushZeros(int frames)
        {
            if (frames <= 0) return;
            int z = Math.Min(frames, VU_N);
            lock (gate)
            {
                // V3.8.31: silence must pull both stereo rings to zero as well
                for (int j = 0; j < z; j++)
                {
                    ringL[ringPos] = 0f;
                    ringR[ringPos] = 0f;
                    ringPos = (ringPos + 1) & (VU_N - 1);
                }
                for (int i = 0; i < frames; i++) pending.Add(0f);
                int excess = pending.Count - 48000;
                if (excess > 0) pending.RemoveRange(0, excess);
            }
        }

        void Append(float[] buf, int count)
        {
            lock (gate)
            {
                for (int i = 0; i < count; i++) pending.Add(buf[i]);
                int excess = pending.Count - 48000;
                if (excess > 0) pending.RemoveRange(0, excess);
            }
        }

        void Pump()
        {
            while (running)
            {
                bool gotAudio = false;
                bool needReopen = false;
                try
                {
                    if (capture == null) { needReopen = true; }
                    else
                    {
                        uint next;
                        int hr = capture.GetNextPacketSize(out next);
                        if (hr < 0) { needReopen = true; }
                        while (!needReopen && next > 0)
                        {
                            IntPtr data; uint frames, flags; ulong pos, qpc;
                            int ghr = capture.GetBuffer(out data, out frames, out flags, out pos, out qpc);
                            if (ghr == AUDCLNT_S_BUFFER_EMPTY) break;
                            if (ghr < 0) { needReopen = true; break; }
                            if (frames > 0)
                            {
                                if ((flags & 0x2 /*SILENT*/) == 0)
                                {
                                    Decode(data, (int)frames);
                                    gotAudio = true;
                                    Interlocked.Exchange(ref lastAudioTicks, DateTime.UtcNow.Ticks);
                                }
                                else
                                {
                                    PushZeros((int)frames);   // V3.8.6: silence must reach the buffer
                                }
                            }
                            capture.ReleaseBuffer(frames);
                            if (capture.GetNextPacketSize(out next) < 0) { needReopen = true; break; }
                        }
                    }
                }
                catch (Exception ex)
                {
                    Console.WriteLine("[PUMP] " + ex.GetType().Name + ": " + ex.Message);
                    Console.Out.Flush();
                    needReopen = true;
                }

                if (needReopen)
                {
                    PushZeros(4096);
                    Thread.Sleep(500);
                    try
                    {
                        if (OpenDefaultEndpoint())
                        {
                            Console.WriteLine("[WASAPI] Reconnected: " + SampleRate + " Hz, " + Channels + " ch, " +
                                              BitsPerSample + " bit" + (IsFloat ? " float" : " int"));
                        }
                    }
                    catch { }
                    continue;
                }

                // Nothing real for 60 ms -> drain the tail so the bars can fall.
                long last = Interlocked.Read(ref lastAudioTicks);
                bool stale = (last == 0) ||
                             (DateTime.UtcNow.Ticks - last > 60 * TimeSpan.TicksPerMillisecond);
                if (!gotAudio && stale) PushZeros(Math.Max(512, SampleRate / 30));

                Thread.Sleep(10);
            }
        }

        void Decode(IntPtr ptr, int frames)
        {
            int need = frames * Channels;
            if (IsFloat && BitsPerSample == 32)
            {
                if (fbuf == null || fbuf.Length < need) fbuf = new float[need];
                Marshal.Copy(ptr, fbuf, 0, need);
            }
            else if (BitsPerSample == 16)
            {
                if (sbuf == null || sbuf.Length < need) sbuf = new short[need];
                Marshal.Copy(ptr, sbuf, 0, need);
                if (fbuf == null || fbuf.Length < need) fbuf = new float[need];
                for (int i = 0; i < need; i++) fbuf[i] = sbuf[i] / 32768f;
            }
            else if (BitsPerSample == 24)
            {
                int byteLen = need * 3;
                if (bbuf == null || bbuf.Length < byteLen) bbuf = new byte[byteLen];
                Marshal.Copy(ptr, bbuf, 0, byteLen);
                if (fbuf == null || fbuf.Length < need) fbuf = new float[need];
                for (int i = 0; i < need; i++)
                {
                    int off = i * 3;
                    int s24 = (bbuf[off] | (bbuf[off + 1] << 8) | (bbuf[off + 2] << 16));
                    if ((s24 & 0x800000) != 0) s24 |= unchecked((int)0xFF000000);
                    fbuf[i] = s24 / 8388608f;
                }
            }
            else if (BitsPerSample == 32)
            {
                if (ibuf == null || ibuf.Length < need) ibuf = new int[need];
                Marshal.Copy(ptr, ibuf, 0, need);
                if (fbuf == null || fbuf.Length < need) fbuf = new float[need];
                for (int i = 0; i < need; i++) fbuf[i] = ibuf[i] / 2147483648f;
            }
            else
            {
                PushZeros(frames);
                return;
            }

            if (monoBuf == null || monoBuf.Length < frames) monoBuf = new float[frames];
            for (int i = 0; i < frames; i++)
            {
                float acc = 0f;
                for (int c = 0; c < Channels; c++)
                {
                    float s = fbuf[i * Channels + c];
                    if (!float.IsNaN(s) && !float.IsInfinity(s)) acc += s;
                }
                monoBuf[i] = acc / Channels;
            }
            Append(monoBuf, frames);

            // V3.8.31 true-stereo channels for the VU meters (mono path untouched).
            //   standard 2ch: strictly c0=FL, c1=FR, zero crosstalk.
            //   5.1/7.1     : add 0.707 * centre to both so movie dialogue still reads.
            lock (gate)
            {
                for (int i = 0; i < frames; i++)
                {
                    float sL, sR;
                    if (Channels <= 1)
                    {
                        sL = sR = fbuf[i];
                    }
                    else
                    {
                        sL = fbuf[i * Channels];
                        sR = fbuf[i * Channels + 1];
                        if (Channels >= 6)
                        {
                            float centre = 0.707f * fbuf[i * Channels + 2];
                            sL += centre;
                            sR += centre;
                        }
                    }
                    if (float.IsNaN(sL) || float.IsInfinity(sL)) sL = 0f;
                    if (float.IsNaN(sR) || float.IsInfinity(sR)) sR = 0f;
                    ringL[ringPos] = sL;
                    ringR[ringPos] = sR;
                    ringPos = (ringPos + 1) & (VU_N - 1);
                }
            }
        }

        public void TakeLatestStereoRms(out float rmsL, out float rmsR)
        {
            double sumL = 0.0, sumR = 0.0;
            lock (gate)
            {
                for (int i = 0; i < VU_N; i++)
                {
                    double a = ringL[i];
                    double b = ringR[i];
                    sumL += a * a;
                    sumR += b * b;
                }
            }
            rmsL = (float)Math.Sqrt(sumL / VU_N);
            rmsR = (float)Math.Sqrt(sumR / VU_N);
        }

        public void TakeLatest(float[] dst)
        {
            lock (gate)
            {
                int n = dst.Length;
                int start = pending.Count - n;
                for (int i = 0; i < n; i++)
                    dst[i] = (start + i >= 0 && start + i < pending.Count) ? pending[start + i] : 0f;
            }
        }

        public void Dispose()
        {
            running = false;
            try { if (client != null) client.Stop(); } catch { }
            try { if (thread != null) thread.Join(400); } catch { }
            ReleaseCom();
        }
    }

    // -------------------------------------------------------------------- FFT
    sealed class Fft
    {
        readonly int n;
        readonly float[] re, im;
        readonly int[] rev;
        readonly float[] cosT, sinT;

        public Fft(int size)
        {
            n = size;
            re = new float[n]; im = new float[n];
            rev = new int[n]; cosT = new float[n / 2]; sinT = new float[n / 2];
            int bits = 0;
            while ((1 << bits) < n) bits++;
            for (int i = 0; i < n; i++)
            {
                int r = 0;
                for (int b = 0; b < bits; b++) if ((i & (1 << b)) != 0) r |= 1 << (bits - 1 - b);
                rev[i] = r;
            }
            for (int i = 0; i < n / 2; i++)
            {
                double a = -2.0 * Math.PI * i / n;
                cosT[i] = (float)Math.Cos(a);
                sinT[i] = (float)Math.Sin(a);
            }
        }

        public void Forward(float[] input, float[] mag)
        {
            for (int i = 0; i < n; i++) { re[i] = input[rev[i]]; im[i] = 0f; }
            for (int size = 2; size <= n; size <<= 1)
            {
                int half = size >> 1, step = n / size;
                for (int i = 0; i < n; i += size)
                {
                    for (int j = 0, k = 0; j < half; j++, k += step)
                    {
                        float tr = re[i + j + half] * cosT[k] - im[i + j + half] * sinT[k];
                        float ti = re[i + j + half] * sinT[k] + im[i + j + half] * cosT[k];
                        re[i + j + half] = re[i + j] - tr;
                        im[i + j + half] = im[i + j] - ti;
                        re[i + j] += tr;
                        im[i + j] += ti;
                    }
                }
            }
            int bins = n / 2;
            float norm = 2.0f / n;   // V3.8.6: no normalisation -> +54 dB and the
                                     // silence gate could never trigger
            for (int i = 0; i < bins; i++)
                mag[i] = (float)Math.Sqrt(re[i] * re[i] + im[i] * im[i]) * norm;
        }
    }

    // ---------------------------------------------------------------- spectrum
    sealed class Spectrum
    {
        // V3.8.1: 2048-point FFT + 128 log bands (2 px per column on the panel).
        const int FFT_N = 4096;
        const int BANDS = 128;
        static DateTime dbgLast = DateTime.MinValue;
        readonly Fft fft = new Fft(FFT_N);
        readonly float[] window = new float[FFT_N];
        readonly float[] samples = new float[FFT_N];
        readonly float[] mag = new float[FFT_N / 2];
        readonly int[] bandLo = new int[BANDS], bandHi = new int[BANDS];
        readonly float[] raw = new float[BANDS];
        readonly float[] smoothed = new float[BANDS];
        float agc = 1f;

        public Spectrum(int sampleRate)
        {
            for (int i = 0; i < FFT_N; i++)
                window[i] = (float)(0.5 - 0.5 * Math.Cos(2.0 * Math.PI * i / (FFT_N - 1)));

            int sr = Math.Max(8000, sampleRate);
            double fMin = 40.0;
            double fMax = Math.Min(16000.0, sr * 0.48);
            if (fMax <= fMin + 40.0) fMax = fMin + 40.0;
            double binHz = (double)sr / FFT_N;
            int maxBin = FFT_N / 2;
            for (int b = 0; b < BANDS; b++)
            {
                double lo = fMin * Math.Pow(fMax / fMin, (double)b / BANDS);
                double hi = fMin * Math.Pow(fMax / fMin, (double)(b + 1) / BANDS);
                int i0 = (int)Math.Floor(lo / binHz);
                int i1 = (int)Math.Ceiling(hi / binHz);
                if (i0 < 1) i0 = 1;
                if (i0 >= maxBin) i0 = maxBin - 1;
                if (i1 <= i0) i1 = i0 + 1;
                if (i1 > maxBin) i1 = maxBin;
                bandLo[b] = i0; bandHi[b] = i1;
            }
        }

        public byte[] Compute(float[] time, float dtSec)
        {
            for (int i = 0; i < FFT_N; i++) samples[i] = time[i] * window[i];
            fft.Forward(samples, mag);

            float peak = 0f;
            float maxDb = -140f;                       // raw level of the loudest band
            for (int b = 0; b < BANDS; b++)
            {
                int lo = bandLo[b], hi = bandHi[b];
                if (lo < 1) lo = 1;
                if (lo >= mag.Length) lo = mag.Length - 1;
                if (hi <= lo) hi = lo + 1;
                if (hi > mag.Length) hi = mag.Length;
                float acc = 0f;
                for (int k = lo; k < hi; k++) acc += mag[k] * mag[k];
                // V3.8.7: total band energy, not the mean. Dividing by (hi-lo) made the
                // wide top bands ~15 dB quieter, so only the left half ever moved.
                float m = (float)Math.Sqrt(acc);
                float db = 20f * (float)Math.Log10(m + 1e-7f);
                if (db > maxDb) maxDb = db;

                // V3.8.7: tilt + lower floor. Music peaks land around -27..-47 dBFS,
                // the old -50 dB floor + 0.12 gate (-44 dBFS) clipped everything above.
                float tdb = db + 12f * b / (float)BANDS;
                float v = (tdb + 72f) / 62f;
                if (v < 0.03f) v = 0f;
                if (v > 1f) v = 1f;
                if (v > 0f) v = (float)Math.Pow(v, 1.5);
                raw[b] = v;
                if (v > peak) peak = v;
            }

            byte[] outB = new byte[BANDS];

            // ---- silence gate on the RAW signal (V3.8.5) --------------------
            // A paused player still emits a low noise floor; judging that *after*
            // the AGC was the bug that kept the bars pinned at full scale.
            if (Environment.GetEnvironmentVariable("VFD_DBG") == "1" && (DateTime.Now - dbgLast).TotalSeconds > 0.45) { dbgLast = DateTime.Now; Console.WriteLine("[DBG] maxDb=" + maxDb.ToString("F1") + " dBFS"); Console.Out.Flush(); }
            if (maxDb < -68f)
            {
                agc += (1f - agc) * 0.08f;               // let the AGC relax while quiet
                if (agc < 1f) agc = 1f;
                for (int b = 0; b < BANDS; b++)
                {
                    float s = smoothed[b] * 0.70f;       // ~1 s to a flat line
                    if (s < 0.02f) s = 0f;
                    smoothed[b] = s;
                    outB[b] = (byte)(s * 255f);
                }
                return outB;
            }

            // ---- real signal: AGC + per-frame normalisation -----------------
            float target = (peak > 0.05f) ? (0.85f / peak) : agc;
            float alpha = (target > agc) ? 0.25f : 0.02f;
            agc += (target - agc) * alpha;
            if (agc < 1f) agc = 1f; if (agc > 12f) agc = 12f;

            float frameMax = 0f;
            for (int b = 0; b < BANDS; b++)
            {
                float v = raw[b] * agc;
                v *= 1.0f + 0.25f * b / (float)BANDS;    // slight high-band lift
                if (v > 1f) v = 1f;
                float s = smoothed[b];
                s += (v - s) * ((v > s) ? 0.6f : 0.18f);
                smoothed[b] = s;
                if (s > frameMax) frameMax = s;
                outB[b] = (byte)(s * 255f);
            }

            if (frameMax > 0.02f)
            {
                float k = 1.0f / frameMax;               // tallest bar lands on 255
                for (int b = 0; b < BANDS; b++)
                {
                    float s = smoothed[b] * k;
                    if (s > 1f) s = 1f;
                    outB[b] = (byte)(s * 255f);
                }
            }
            return outB;
        }
    }

    // ------------------------------------------------------------------ lyrics
    sealed class LyricLine
    {
        public double T;
        public string Text;
    }

    sealed class Lyrics
    {
        public readonly List<LyricLine> Lines = new List<LyricLine>();

        public static string CacheDir()
        {
            string d = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "VFD_Terminal", "lrc_cache");
            Directory.CreateDirectory(d);
            return d;
        }

        static string Key(string artist, string title)
        {
            using (SHA1 sha = SHA1.Create())
            {
                byte[] h = sha.ComputeHash(Encoding.UTF8.GetBytes((artist + "|" + title).ToLowerInvariant()));
                StringBuilder sb = new StringBuilder();
                for (int i = 0; i < 10; i++) sb.Append(h[i].ToString("x2"));
                return sb.ToString();
            }
        }

        public static Lyrics Load(string artist, string title, bool allowNetwork)
        {
            string path = Path.Combine(CacheDir(), Key(artist, title) + ".lrc");
            string text = null;
            if (File.Exists(path))
            {
                try { text = File.ReadAllText(path, Encoding.UTF8); } catch { }
            }
            if (string.IsNullOrEmpty(text) && allowNetwork)
            {
                text = Fetch(artist, title);
                if (!string.IsNullOrEmpty(text))
                {
                    try { File.WriteAllText(path, text, new UTF8Encoding(false)); } catch { }
                }
            }
            Lyrics l = new Lyrics();
            if (!string.IsNullOrEmpty(text)) l.Parse(text);
            return l;
        }

        static string Fetch(string artist, string title)
        {
            try
            {
                string q = Uri.EscapeDataString(title);
                string a = Uri.EscapeDataString(artist);
                string url = "https://lrclib.net/api/get?track_name=" + q + "&artist_name=" + a;
                string body = HttpGet(url, 6000);
                string sync = JsonString(body, "syncedLyrics");
                if (!string.IsNullOrEmpty(sync) && sync.IndexOf('[') >= 0) return sync;
                // Fall back to a fuzzy search (window titles are rarely exact).
                string surl = "https://lrclib.net/api/search?q=" + Uri.EscapeDataString(title + " " + artist);
                string sbody = HttpGet(surl, 6000);
                string ssync = JsonString(sbody, "syncedLyrics");
                if (!string.IsNullOrEmpty(ssync)) return ssync;
            }
            catch (Exception) { }
            return null;
        }

        static string HttpGet(string url, int timeoutMs)
        {
            HttpWebRequest req = (HttpWebRequest)WebRequest.Create(url);
            req.Timeout = timeoutMs;
            req.UserAgent = "vfd-terminal/3.8";
            req.Accept = "application/json";
            using (HttpWebResponse resp = (HttpWebResponse)req.GetResponse())
            using (StreamReader sr = new StreamReader(resp.GetResponseStream(), Encoding.UTF8))
                return sr.ReadToEnd();
        }

        static string JsonString(string json, string key)
        {
            if (string.IsNullOrEmpty(json)) return null;
            int i = json.IndexOf("\"" + key + "\"");
            if (i < 0) return null;
            i = json.IndexOf(':', i);
            if (i < 0) return null;
            i++;
            while (i < json.Length && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) i++;
            if (i >= json.Length || json[i] != '"') return null; // Reject JSON null / numbers / booleans (P1-8)
            StringBuilder sb = new StringBuilder();
            for (int p = i + 1; p < json.Length; p++)
            {
                char c = json[p];
                if (c == '"') break;
                if (c == '\\' && p + 1 < json.Length)
                {
                    char e = json[++p];
                    if (e == 'n') sb.Append('\n');
                    else if (e == 't') sb.Append('\t');
                    else if (e == 'r') sb.Append('\r');
                    else if (e == 'u' && p + 4 < json.Length)
                    {
                        string hex = json.Substring(p + 1, 4);
                        int cp;
                        if (int.TryParse(hex, System.Globalization.NumberStyles.HexNumber, null, out cp))
                            sb.Append((char)cp);
                        p += 4;
                    }
                    else sb.Append(e);
                }
                else sb.Append(c);
            }
            return sb.ToString();
        }

        void Parse(string lrc)
        {
            // FW-COMP-03: parse ALL leading [mm:ss.xx] timestamps on a line (repeated chorus lines),
            // never emit consecutive tags as lyric text.
            foreach (string raw in lrc.Replace("\r", "").Split('\n'))
            {
                string line = raw.Trim();
                if (line.Length < 5 || line[0] != '[') continue;
                List<double> times = new List<double>();
                int pos = 0;
                while (pos < line.Length && line[pos] == '[')
                {
                    int close = line.IndexOf(']', pos);
                    if (close < pos + 4) break;
                    string stamp = line.Substring(pos + 1, close - pos - 1);
                    string[] parts = stamp.Split(':');
                    if (parts.Length != 2) break;
                    double mm, ss;
                    if (!double.TryParse(parts[0], System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out mm)) break;
                    if (!double.TryParse(parts[1], System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out ss)) break;
                    if (mm < 0 || ss < 0) break;
                    times.Add(mm * 60.0 + ss);
                    pos = close + 1;
                    while (pos < line.Length && line[pos] == ' ') pos++;
                }
                if (times.Count == 0) continue;
                string text = pos < line.Length ? line.Substring(pos).Trim() : "";
                if (text.Length == 0) continue;
                for (int ti = 0; ti < times.Count; ti++)
                {
                    LyricLine l = new LyricLine();
                    l.T = times[ti];
                    l.Text = text;
                    Lines.Add(l);
                }
            }
            Lines.Sort(delegate (LyricLine a, LyricLine b) { return a.T.CompareTo(b.T); });
        }

        public string At(double seconds)
        {
            if (Lines.Count == 0) return null;
            string cur = null;
            for (int i = 0; i < Lines.Count; i++)
            {
                if (Lines[i].T <= seconds + 0.15) cur = Lines[i].Text;
                else break;
            }
            return cur;
        }
    }

    // -------------------------------------------------------------- text bitmap
    static class TextRaster
    {
        public const int MAX_W = 512;
        public const int H = 16;

        public static byte[] Render(string text, out int width, out int height)
        {
            width = 0; height = H;
            if (string.IsNullOrEmpty(text)) return null;
            try
            {
                using (Bitmap bmp = new Bitmap(MAX_W, H, System.Drawing.Imaging.PixelFormat.Format32bppArgb))
                using (Graphics g = Graphics.FromImage(bmp))
                {
                    g.Clear(Color.Black);
                    g.TextRenderingHint = TextRenderingHint.SingleBitPerPixelGridFit;
                    g.SmoothingMode = SmoothingMode.None;
                    g.PixelOffsetMode = PixelOffsetMode.Half;
                    using (Font f = new Font("Microsoft YaHei", 11.5f, FontStyle.Regular, GraphicsUnit.Pixel))
                    using (Brush br = new SolidBrush(Color.White))
                    {
                        g.DrawString(text, f, br, new PointF(1f, 1f));
                    }
                    // measure actual ink width
                    int lastOn = 0;
                    for (int y = 0; y < H; y++)
                        for (int x = 0; x < MAX_W; x++)
                        {
                            Color c = bmp.GetPixel(x, y);
                            if (c.R > 110) { if (x > lastOn) lastOn = x; }
                        }
                    width = lastOn + 2;
                    if (width < 8) width = 8;
                    if (width > MAX_W) width = MAX_W;
                    int rowBytes = (width + 7) / 8;
                    byte[] bits = new byte[rowBytes * H];
                    for (int y = 0; y < H; y++)
                        for (int x = 0; x < width; x++)
                        {
                            Color c = bmp.GetPixel(x, y);
                            if (c.R > 110) bits[y * rowBytes + (x >> 3)] |= (byte)(0x80 >> (x & 7));
                        }
                    return bits;
                }
            }
            catch (Exception ex)
            {
                Console.WriteLine("[BMP] " + ex.Message);
                return null;
            }
        }
    }

    // ------------------------------------------------------------ track detection
    static class Foreground
    {
        [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
        [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder sb, int max);

        static readonly string[] Players =
        {
            "CloudMusic", "QQMusic", "Spotify", "foobar", "Groove", "Music.UI", "AIMP", "PotPlayer",
            "- YouTube", "Netease", "网易云", "酷狗", "酷我", "QQ音乐"
        };

        public static string Current(out string appName)
        {
            appName = "";
            try
            {
                IntPtr h = GetForegroundWindow();
                StringBuilder sb = new StringBuilder(512);
                if (GetWindowText(h, sb, sb.Capacity) == 0) return null;
                string title = sb.ToString().Trim();
                if (title.Length < 3) return null;
                foreach (string p in Players)
                {
                    if (title.IndexOf(p, StringComparison.OrdinalIgnoreCase) >= 0)
                    {
                        appName = p;
                        return Clean(title);
                    }
                }
            }
            catch { }
            return null;
        }

        static string Clean(string t)
        {
            string[] junk = { " - YouTube", " - Spotify", " - 网易云音乐", " - QQ音乐", "CloudMusic", "QQMusic", "Spotify",
                              " - Microsoft​ Edge", " - Google Chrome", " - Mozilla Firefox", " - Opera", " - Brave" };
            foreach (string j in junk) t = t.Replace(j, "");
            return t.Trim(' ', '-', '—', '|');
        }
    }

    // ------------------------------------------------------------------- main
    static class Program
    {
        static string host = "vfd.local";
        static int port = 4214;
        static int fps = 30;
        static bool noLyrics = false;
        static bool verbose = false;
        static string testLyric = null;
        // FW-COMP-07: async DNS cache. The 30 FPS loop only reads cachedIp;
        // Dns.GetHostAddresses runs on a ThreadPool worker and never blocks UDP sends.
        static readonly object targetLock = new object();
        static volatile IPAddress cachedIp = null;
        static volatile string cachedHost = null;
        static int refreshInFlight = 0;
        static long lastRefreshRequestMs = -100000;

        static string NormalizeHost(string h)
        {
            if (string.IsNullOrEmpty(h)) return h;
            h = h.Trim();
            if (h.StartsWith("http://", StringComparison.OrdinalIgnoreCase)) h = h.Substring(7);
            else if (h.StartsWith("https://", StringComparison.OrdinalIgnoreCase)) h = h.Substring(8);
            int slash = h.IndexOf('/');
            if (slash >= 0) h = h.Substring(0, slash);
            if (h.StartsWith("[") && h.IndexOf(']') > 0) return h; // IPv6 literal: never used for IPv4 UDP
            int firstColon = h.IndexOf(':');
            if (firstColon > 0 && firstColon == h.LastIndexOf(':'))
                h = h.Substring(0, firstColon);
            return h.Trim();
        }

        static void RequestTargetRefresh()
        {
            long now = (long)Environment.TickCount;
            long last = Interlocked.Read(ref lastRefreshRequestMs);
            if (now >= last && (now - last) < 2000) return;
            if (Interlocked.CompareExchange(ref refreshInFlight, 1, 0) != 0) return;
            Interlocked.Exchange(ref lastRefreshRequestMs, now);
            ThreadPool.QueueUserWorkItem(delegate(object state)
            {
                try
                {
                    string h = host;
                    if (string.IsNullOrEmpty(h)) return;
                    IPAddress pick = null;
                    IPAddress literal;
                    if (IPAddress.TryParse(h, out literal))
                    {
                        if (literal.AddressFamily == AddressFamily.InterNetwork) pick = literal;
                    }
                    else
                    {
                        pick = Resolve(h); // runs ONLY on this background worker
                    }
                    if (pick != null)
                    {
                        bool changed = false;
                        lock (targetLock)
                        {
                            if (cachedHost != h || cachedIp == null || !pick.Equals(cachedIp))
                            {
                                cachedIp = pick;
                                cachedHost = h;
                                changed = true;
                            }
                        }
                        if (changed) Console.WriteLine("[NET] " + h + " -> " + pick);
                    }
                    // Resolution failure/timeout: deliberately keep the last cachedIp.
                }
                catch (Exception ex)
                {
                    if (verbose) Console.WriteLine("[NET] refresh error: " + ex.Message);
                }
                finally
                {
                    Interlocked.Exchange(ref refreshInFlight, 0);
                }
            });
        }

        static void Main(string[] args)
        {
            AppDomain.CurrentDomain.UnhandledException += delegate(object s, UnhandledExceptionEventArgs e)
            {
                try
                {
                    Console.Error.WriteLine("[FATAL] " + (e.ExceptionObject != null ? e.ExceptionObject.ToString() : "unknown"));
                    Console.Error.Flush();
                }
                catch { }
            };
            for (int i = 0; i < args.Length; i++)
            {
                string a = args[i];
                if (a == "--host" && i + 1 < args.Length) host = args[++i];
                else if (a == "--port" && i + 1 < args.Length) int.TryParse(args[++i], out port);
                else if (a == "--fps" && i + 1 < args.Length) int.TryParse(args[++i], out fps);
                else if (a == "--no-lyrics") noLyrics = true;
                else if (a == "--verbose") verbose = true;
                else if (a == "--test-lyric" && i + 1 < args.Length) testLyric = args[++i];
                else if (a == "--help" || a == "-h") { Usage(); return; }
                else if (a.StartsWith("-") == false) host = a;
            }
            if (fps < 5) fps = 5; if (fps > 60) fps = 60;
            host = NormalizeHost(host);

            Console.WriteLine("VFD audio sender -> UDP " + host + ":" + port + " @ " + fps + " FPS");
            Console.WriteLine("Terminal must show the AUDIO page (press OK to switch view).");

            // IPv4 literal = zero DNS calls; hostname = background refresh, never block startup/loop.
            IPAddress initialIp;
            if (IPAddress.TryParse(host, out initialIp) && initialIp.AddressFamily == AddressFamily.InterNetwork)
            {
                cachedIp = initialIp;
                cachedHost = host;
            }
            else
            {
                RequestTargetRefresh();
            }
            if (cachedIp == null && testLyric != null)
            {
                for (int i = 0; i < 160 && cachedIp == null; ++i) Thread.Sleep(50);
                if (cachedIp == null) { Console.WriteLine("[NET] cannot resolve " + host); return; }
            }
            if (cachedIp == null) Console.WriteLine("[NET] waiting to resolve " + host + "...");

            UdpClient udp = new UdpClient();
            udp.EnableBroadcast = true;

            // Self-test: rasterize one string with GDI+ and push it as a 0x05 strip,
            // then exit. Lets the lyric path be verified without a music player.
            if (testLyric != null)
            {
                IPAddress testDst = cachedIp;
                if (testDst == null) { Console.WriteLine("[NET] cannot resolve " + host); return; }
                int w, h;
                byte[] bits = TextRaster.Render(testLyric, out w, out h);
                if (bits == null) { Console.WriteLine("[TEST] render failed"); return; }
                byte[] payload = new byte[5 + bits.Length];
                payload[0] = 0; payload[1] = (byte)(w > 200 ? 28 : 0);
                payload[2] = (byte)(w & 0xFF); payload[3] = (byte)((w >> 8) & 0xFF);
                payload[4] = (byte)h;
                Array.Copy(bits, 0, payload, 5, bits.Length);
                udp.Send(Proto.Frame(0x05, payload), payload.Length + 6, new IPEndPoint(testDst, port));
                Console.WriteLine("[TEST] lyric '" + testLyric + "' -> " + w + "x" + h +
                                  ", payload " + payload.Length + " B, CRC-8 ok");
                return;
            }

            LoopbackCapture cap = new LoopbackCapture();
            if (!cap.Start())
            {
                Console.WriteLine("[WASAPI] loopback capture failed — is an output device active? " + System.Runtime.InteropServices.Marshal.GetLastWin32Error());
                return;
            }
            Console.WriteLine("[WASAPI] " + cap.SampleRate + " Hz, " + cap.Channels + " ch, " +
                              cap.BitsPerSample + " bit" + (cap.IsFloat ? " float" : " int"));

            int seenDevGen = cap.DeviceGen;
            Spectrum spec = new Spectrum(cap.SampleRate);
            float[] frame = new float[4096];
            int frameMs = Math.Max(10, 1000 / fps);
            float dt = frameMs / 1000f;

            Lyrics lyrics = null;
            string lastTrack = null;
            string lastLine = null;
            double trackStart = NowSec();
            Stopwatch sw = Stopwatch.StartNew();
            long lastLyricCheck = 0;
            long lastTrackCheck = 0;
            // FW-COMP-03: lyrics fetched on ThreadPool with generation guard; 30 FPS loop never blocks.
            object lyricLock = new object();
            int trackGen = 0;
            int pendingGen = -1;
            Lyrics pendingLyrics = null;
            bool pendingDone = false;
            bool lyricsReady = false;

            long lastResolve = -100000;
            // V3.8.31: ONE shared stereo reference envelope (never per-channel AGC,
            // otherwise the silent side would pump up its noise floor).
            float vuRefDb = -12f;
            byte[] specPayload = new byte[130];
            while (true)
            {
                long t0 = sw.ElapsedMilliseconds;
                try
                {

                // Rebuild FFT band map automatically if default output device sample rate changed
                int curDevGen = cap.DeviceGen;
                if (curDevGen != seenDevGen)
                {
                    seenDevGen = curDevGen;
                    spec = new Spectrum(cap.SampleRate);
                }

                // FW-COMP-07: hot path only reads cachedIp. Background refresh is due every 30s
                // (or every 2s while still unresolved); DNS failure keeps the previous IPv4.
                long resolvePeriod = (cachedIp == null) ? 2000 : 30000;
                if (t0 - lastResolve >= resolvePeriod)
                {
                    lastResolve = t0;
                    RequestTargetRefresh();
                }
                IPAddress dst = cachedIp;

                cap.TakeLatest(frame);
                byte[] bands = spec.Compute(frame, dt);

                // ---- true stereo VU with a shared dB reference envelope ----
                float rmsL, rmsR;
                cap.TakeLatestStereoRms(out rmsL, out rmsR);
                float dbL = 20f * (float)Math.Log10(rmsL + 1e-7);
                float dbR = 20f * (float)Math.Log10(rmsR + 1e-7);
                float maxDb = Math.Max(dbL, dbR);
                byte vuL = 0, vuR = 0;
                if (maxDb < -62f)
                {
                    vuRefDb += (-12f - vuRefDb) * 0.02f;   // silent: ease back to default
                }
                else
                {
                    float alpha = (maxDb > vuRefDb) ? 0.12f : 0.008f;   // fast attack / slow release
                    vuRefDb += (maxDb - vuRefDb) * alpha;
                    if (vuRefDb < -34f) vuRefDb = -34f;
                    if (vuRefDb > -3f) vuRefDb = -3f;

                    float topDb = vuRefDb + 4f;
                    float floorDb = topDb - 40f;
                    float nL = (dbL < -62f) ? 0f : Math.Max(0f, Math.Min(1f, (dbL - floorDb) / 40f));
                    float nR = (dbR < -62f) ? 0f : Math.Max(0f, Math.Min(1f, (dbR - floorDb) / 40f));
                    vuL = (byte)(nL * 255f + 0.5f);
                    vuR = (byte)(nR * 255f + 0.5f);
                }

                Array.Copy(bands, 0, specPayload, 0, 128);
                specPayload[128] = vuL;
                specPayload[129] = vuR;
                if (dst != null)
                {
                    try
                    {
                        udp.Send(Proto.Frame(0x02, specPayload), specPayload.Length + 6, new IPEndPoint(dst, port));
                    }
                    catch (Exception ex)
                    {
                        if (verbose) Console.WriteLine("[UDP] " + ex.Message);
                        RequestTargetRefresh(); // non-blocking; cachedIp remains usable meanwhile
                    }
                }

                // --- track / lyric pipeline, twice per second at most
                if (!noLyrics && (t0 - lastTrackCheck) > 1500)
                {
                    lastTrackCheck = t0;
                    string player;
                    string title = Foreground.Current(out player);
                    if (!string.IsNullOrEmpty(title) && title != lastTrack)
                    {
                        lastTrack = title;
                        trackStart = NowSec();
                        lastLine = null;
                        int myGen;
                        lock (lyricLock)
                        {
                            myGen = ++trackGen;
                            lyrics = null;
                            lyricsReady = false;
                            pendingDone = false;
                            pendingLyrics = null;
                        }
                        Console.WriteLine("[TRACK] " + title + "   (" + player + ")");
                        string fetchTitle = title;
                        ThreadPool.QueueUserWorkItem(delegate(object state)
                        {
                            Lyrics loaded = null;
                            try { loaded = Lyrics.Load("", fetchTitle, true); }
                            catch (Exception ex) { if (verbose) Console.WriteLine("[LRC-ERR] " + ex.Message); }
                            lock (lyricLock)
                            {
                                if (myGen == trackGen)
                                {
                                    pendingLyrics = loaded;
                                    pendingGen = myGen;
                                    pendingDone = true;
                                }
                            }
                            Console.WriteLine("[LRC] #" + myGen + " " + (loaded != null && loaded.Lines.Count > 0
                                ? loaded.Lines.Count + " synced lines" : "not found -> title bitmap fallback"));
                        });
                    }
                }

                // Consume background lyric result without ever blocking the 30 FPS spectrum loop
                lock (lyricLock)
                {
                    if (pendingDone && pendingGen == trackGen)
                    {
                        lyrics = pendingLyrics;
                        pendingDone = false;
                        lyricsReady = true;
                    }
                }

                if (!noLyrics && dst != null && lastTrack != null && (t0 - lastLyricCheck) > 250)
                {
                    lastLyricCheck = t0;
                    string line = null;
                    if (lyricsReady && lyrics != null && lyrics.Lines.Count > 0)
                    {
                        line = lyrics.At(NowSec() - trackStart);
                    }
                    else if (!lyricsReady || lyrics == null || lyrics.Lines.Count == 0)
                    {
                        // FW-COMP-03: while fetching OR when no synced LRC exists, show the song title bitmap
                        line = lastTrack;
                    }
                    if (line != null && line != lastLine)
                    {
                        lastLine = line;
                        int w, h;
                        byte[] bits = TextRaster.Render(line, out w, out h);
                        if (bits != null)
                        {
                            int rowBytes = (w + 7) / 8;
                            byte[] payload = new byte[5 + bits.Length];
                            payload[0] = 0;                       // flags: normal line
                            payload[1] = (byte)(w > 200 ? 28 : 0); // marquee only when too wide
                            payload[2] = (byte)(w & 0xFF);
                            payload[3] = (byte)((w >> 8) & 0xFF);
                            payload[4] = (byte)h;
                            Array.Copy(bits, 0, payload, 5, bits.Length);
                            try { udp.Send(Proto.Frame(0x05, payload), payload.Length + 6, new IPEndPoint(dst, port)); }
                            catch { }
                            if (verbose) Console.WriteLine("[LYRIC] " + line + " (" + w + "x" + h + ", " + rowBytes + " B/row)");
                        }
                    }
                }

                }
                catch (Exception loopEx)
                {
                    try
                    {
                        Console.Error.WriteLine("[LOOP] " + loopEx.GetType().Name + ": " + loopEx.Message);
                        Console.Error.Flush();
                    }
                    catch { }
                    Thread.Sleep(50);
                }

                int wait = frameMs - (int)(sw.ElapsedMilliseconds - t0);
                if (wait > 0) Thread.Sleep(wait);
            }
        }

        static double NowSec() { return DateTime.UtcNow.Ticks / 10000000.0; }

        static IPAddress Resolve(string h)
        {
            if (string.IsNullOrEmpty(h)) return null;
            IPAddress ip;
            if (IPAddress.TryParse(h, out ip))
                return (ip.AddressFamily == AddressFamily.InterNetwork) ? ip : null;
            try
            {
                IPAddress[] all = Dns.GetHostAddresses(h);
                foreach (IPAddress a in all)
                    if (a.AddressFamily == AddressFamily.InterNetwork) return a;
                return null; // Never fall back to IPv6 for IPv4-only UdpClient (P0-7)
            }
            catch { return null; }
        }

        static void Usage()
        {
            Console.WriteLine("usage: vfd_audio_sender.exe [--host vfd.local] [--port 4214] [--fps 30] [--no-lyrics] [--verbose]");
        }
    }
}
