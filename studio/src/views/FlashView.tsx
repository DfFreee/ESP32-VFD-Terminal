import { useCallback, useEffect, useRef, useState } from 'react';
import { useDropzone } from 'react-dropzone';
import {
  AlertTriangle,
  CheckCircle2,
  ChevronDown,
  ChevronUp,
  Cpu,
  Download,
  FileCode2,
  Film,
  Gamepad2,
  HardDriveUpload,
  Loader2,
  Lock,
  ShieldAlert,
  Type,
  UploadCloud,
  Usb,
} from 'lucide-react';
import { toast } from 'sonner';
import type { DeviceStatus } from '../transport/types';
import { isTauri, tauriInvoke } from '../transport/tauriEnv';
import { InfoTip } from '../components/InfoTip';
import {
  VFDV_H,
  VFDV_W,
  encodeVfdvFile,
  rgbaToVfdBand,
  type DitherMode,
} from '../lib/vfdvEncoder';

interface FlashViewProps {
  status: DeviceStatus | null;
  onUploadFile: (
    path: string,
    file: File,
    fieldName: string,
    onProgress: (pct: number) => void,
  ) => Promise<string>;
}

interface BundledFwInfo {
  found: boolean;
  name: string;
  path: string;
  sizeBytes: number;
  sha16: string;
  esptoolPath: string;
}

interface BinInspect {
  valid: boolean;
  kind: string;
  sizeBytes: number;
  sha16: string;
  flashAddr: string;
  note: string;
}

interface FlashProgEvent {
  stage: string;
  percent: number;
  message: string;
  logLine?: string | null;
}

type BinTarget = 'ota' | 'font';

function fmtSize(bytes: number): string {
  if (bytes >= 1024 * 1024) return `${(bytes / (1024 * 1024)).toFixed(2)} MB`;
  if (bytes >= 1024) return `${(bytes / 1024).toFixed(1)} KB`;
  return `${bytes} B`;
}

function bytesToBase64(bytes: Uint8Array): string {
  const chunk = 0x8000;
  let bin = '';
  for (let i = 0; i < bytes.length; i += chunk) {
    bin += String.fromCharCode(...bytes.subarray(i, i + chunk));
  }
  return btoa(bin);
}

export function FlashView({ status, onUploadFile }: FlashViewProps) {
  const desktopMode = isTauri();

  // ---- Native USB Flasher State (#EXE-02) ----
  const [bundled, setBundled] = useState<BundledFwInfo | null>(null);
  const [ports, setPorts] = useState<Array<{ portName: string; isVfd: boolean; product: string }>>([]);
  const [selPort, setSelPort] = useState('');
  const [flashMode, setFlashMode] = useState<'keep_nvs' | 'erase_all'>('keep_nvs');
  const [useBundled, setUseBundled] = useState(true);
  const [customBinFile, setCustomBinFile] = useState<{ name: string; b64: string; info: BinInspect } | null>(null);
  const [flashing, setFlashing] = useState(false);
  const [flashPct, setFlashPct] = useState(0);
  const [flashMsg, setFlashMsg] = useState('就绪：默认跳过 NVS 分区保护 Wi-Fi 与设置');
  const [flashStage, setFlashStage] = useState('idle');
  const [flashLogs, setFlashLogs] = useState<string[]>([]);
  const [flashLogOpen, setFlashLogOpen] = useState(false);
  const [confirmEraseOpen, setConfirmEraseOpen] = useState(false);

  // ---- Wireless OTA / Font / Upload State ----
  const [selectedFile, setSelectedFile] = useState<File | null>(null);
  const [detectedKind, setDetectedKind] = useState<'bin' | 'video' | null>(null);
  const [binTarget, setBinTarget] = useState<BinTarget>('ota');
  const [uploading, setUploading] = useState(false);
  const [progress, setProgress] = useState(0);

  // ---- Lightweight .vfdv Video Transcoder State (#EXE-02) ----
  const [vfdvOpen, setVfdvOpen] = useState(false);
  const [videoSrcFile, setVideoSrcFile] = useState<File | null>(null);
  const [ditherMode, setDitherMode] = useState<DitherMode>('bayer4');
  const [vBright, setVBright] = useState(0);
  const [vContrast, setVContrast] = useState(1.1);
  const [vThresh, setVThresh] = useState(128);
  const [vFps, setVFps] = useState(15);
  const [vMaxSec, setVMaxSec] = useState(15);
  const [transcoding, setTranscoding] = useState(false);
  const [transcodePct, setTranscodePct] = useState(0);
  const [outVfdv, setOutVfdv] = useState<{ name: string; bytes: Uint8Array; frames: number } | null>(null);
  const previewCanvasRef = useRef<HTMLCanvasElement | null>(null);

  const refreshFlashPorts = useCallback(async () => {
    if (!desktopMode) return;
    try {
      const list = await tauriInvoke<Array<{ portName: string; isVfd: boolean; product: string }>>('usb_list_ports');
      setPorts(list);
      const esp = list.find((p) => p.isVfd) || list[0];
      if (esp) setSelPort((prev) => prev || esp.portName);
    } catch {
      // ignore
    }
  }, [desktopMode]);

  useEffect(() => {
    if (!desktopMode) return;
    void tauriInvoke<BundledFwInfo>('flash_list_bundled').then((b) => setBundled(b)).catch(() => {});
    void refreshFlashPorts();

    let unlisten: (() => void) | null = null;
    void import('@tauri-apps/api/event').then(async ({ listen }) => {
      unlisten = await listen<FlashProgEvent>('vfd://flash-progress', (ev) => {
        const p = ev.payload;
        if (!p) return;
        setFlashStage(p.stage);
        setFlashPct(p.percent);
        setFlashMsg(p.message);
        if (p.logLine) {
          setFlashLogs((prev) => {
            const next = [...prev, p.logLine!];
            return next.length > 200 ? next.slice(next.length - 200) : next;
          });
        }
        if (p.stage === 'done') {
          setFlashing(false);
          toast.success('USB 刷机完成并已硬件复位！');
        } else if (p.stage === 'error') {
          setFlashing(false);
          toast.error(`刷机失败：${p.message}`);
        }
      });
    });
    return () => {
      unlisten?.();
    };
  }, [desktopMode, refreshFlashPorts]);

  const pickUsbBin = async (file: File | null) => {
    if (!file || !desktopMode) return;
    const buf = new Uint8Array(await file.arrayBuffer());
    const b64 = bytesToBase64(buf);
    try {
      const info = await tauriInvoke<BinInspect>('flash_inspect_bytes', { bytesB64: b64 });
      if (!info.valid) {
        toast.error(info.note);
        return;
      }
      setCustomBinFile({ name: file.name, b64, info });
      setUseBundled(false);
      toast.success(`已校验镜像：${file.name} (${info.kind})`);
    } catch (err) {
      toast.error(err instanceof Error ? err.message : '镜像校验失败');
    }
  };

  const triggerUsbFlash = async () => {
    if (!selPort) {
      toast.warning('请先插入 ESP32-S3 并选择 COM 串口');
      return;
    }
    if (flashMode === 'erase_all' && !confirmEraseOpen) {
      setConfirmEraseOpen(true);
      return;
    }
    setConfirmEraseOpen(false);
    setFlashLogs([]);
    setFlashPct(0);
    setFlashing(true);
    try {
      if (useBundled && bundled?.found) {
        await tauriInvoke('flash_start_usb', {
          port: selPort,
          filePath: bundled.path,
          mode: flashMode,
        });
      } else if (customBinFile) {
        await tauriInvoke('flash_start_usb_bytes', {
          port: selPort,
          fileName: customBinFile.name,
          bytesB64: customBinFile.b64,
          mode: flashMode,
        });
      } else {
        setFlashing(false);
        toast.warning('请先选择有效固件镜像');
      }
    } catch (err) {
      setFlashing(false);
      toast.error(err instanceof Error ? err.message : '启动刷机失败');
    }
  };

  // Wireless dropzone
  const onDrop = useCallback((accepted: File[]) => {
    const file = accepted[0];
    if (!file) return;
    const lower = file.name.toLowerCase();
    if (lower.endsWith('.bin')) {
      setDetectedKind('bin');
      setSelectedFile(file);
      setProgress(0);
      toast.success(`已识别二进制文件：${file.name} (${fmtSize(file.size)})`);
    } else if (lower.endsWith('.vfdv') || lower.endsWith('.mp4') || lower.endsWith('.avi') || lower.endsWith('.mkv')) {
      setDetectedKind('video');
      setSelectedFile(file);
      setProgress(0);
      toast.success(`已识别视频素材：${file.name} (${fmtSize(file.size)})`);
    } else {
      toast.error(`不支持的文件类型：${file.name}`);
    }
  }, []);

  const { getRootProps, getInputProps, isDragActive } = useDropzone({
    onDrop,
    multiple: false,
    accept: { 'application/octet-stream': ['.bin', '.vfdv'], 'video/*': ['.mp4', '.avi', '.mkv'] },
  });

  const startUpload = async () => {
    if (!selectedFile || !detectedKind) return;
    const path = detectedKind === 'video' ? '/api/upload' : binTarget === 'ota' ? '/api/ota' : '/api/font';
    const fieldName = detectedKind === 'video' ? 'video' : 'file';
    setUploading(true);
    setProgress(0);
    try {
      const reply = await onUploadFile(path, selectedFile, fieldName, setProgress);
      toast.success(`上传完成 (${path}): ${reply.slice(0, 60)}`);
    } catch (err) {
      toast.error(`上传失败: ${err instanceof Error ? err.message : String(err)}`);
    } finally {
      setUploading(false);
    }
  };

  // Preview 1 frame helper for .vfdv transcoder
  const drawBandPreview = (fb: Uint8Array) => {
    const cvs = previewCanvasRef.current;
    if (!cvs) return;
    const ctx = cvs.getContext('2d');
    if (!ctx) return;
    const img = ctx.createImageData(VFDV_W, VFDV_H);
    for (let b = 0; b < 8; b++) {
      const y0 = b * 8;
      const maxBits = b === 7 ? 7 : 8;
      const base = b * VFDV_W;
      for (let x = 0; x < VFDV_W; x++) {
        const v = fb[base + x];
        for (let bit = 0; bit < maxBits; bit++) {
          const on = (v & (0x80 >> bit)) !== 0;
          const idx = ((y0 + bit) * VFDV_W + x) * 4;
          img.data[idx] = on ? 98 : 5;
          img.data[idx + 1] = on ? 255 : 22;
          img.data[idx + 2] = on ? 222 : 22;
          img.data[idx + 3] = 255;
        }
      }
    }
    ctx.putImageData(img, 0, 0);
  };

  const transcodeVideo = async () => {
    if (!videoSrcFile) return;
    setTranscoding(true);
    setTranscodePct(0);
    setOutVfdv(null);
    const url = URL.createObjectURL(videoSrcFile);
    try {
      const vid = document.createElement('video');
      vid.src = url;
      vid.muted = true;
      vid.playsInline = true;
      await new Promise<void>((res, rej) => {
        vid.onloadedmetadata = () => res();
        vid.onerror = () => rej(new Error('无法解码视频文件'));
      });
      const dur = Math.min(vid.duration || vMaxSec, vMaxSec);
      const totalFrames = Math.max(1, Math.floor(dur * vFps));
      const off = document.createElement('canvas');
      off.width = VFDV_W;
      off.height = VFDV_H;
      const octx = off.getContext('2d', { willReadFrequently: true });
      if (!octx) throw new Error('Canvas 不可用');

      const frames: Uint8Array[] = [];
      for (let i = 0; i < totalFrames; i++) {
        const t = i / vFps;
        vid.currentTime = t;
        await new Promise<void>((res) => {
          vid.onseeked = () => res();
        });
        // Cover-crop center to 253x63
        const vw = vid.videoWidth || VFDV_W;
        const vh = vid.videoHeight || VFDV_H;
        const scale = Math.max(VFDV_W / vw, VFDV_H / vh);
        const dw = vw * scale;
        const dh = vh * scale;
        octx.fillStyle = '#000';
        octx.fillRect(0, 0, VFDV_W, VFDV_H);
        octx.drawImage(vid, (VFDV_W - dw) / 2, (VFDV_H - dh) / 2, dw, dh);
        const img = octx.getImageData(0, 0, VFDV_W, VFDV_H);
        const fb = rgbaToVfdBand(img.data, ditherMode, vBright, vContrast, vThresh);
        frames.push(fb);
        if (i % 5 === 0 || i === totalFrames - 1) {
          drawBandPreview(fb);
          setTranscodePct(Math.round(((i + 1) * 100) / totalFrames));
        }
      }
      const bin = encodeVfdvFile(frames, vFps, 30);
      const baseName = videoSrcFile.name.replace(/\.[^.]+$/, '') + '.vfdv';
      setOutVfdv({ name: baseName, bytes: bin, frames: frames.length });
      toast.success(`转码完成：${baseName} (${frames.length} 帧，${fmtSize(bin.length)})`);
    } catch (err) {
      toast.error(`转码失败: ${err instanceof Error ? err.message : String(err)}`);
    } finally {
      URL.revokeObjectURL(url);
      setTranscoding(false);
    }
  };

  const downloadVfdv = () => {
    if (!outVfdv) return;
    const blob = new Blob([outVfdv.bytes.slice().buffer as ArrayBuffer], { type: 'application/octet-stream' });
    const u = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = u;
    a.download = outVfdv.name;
    a.click();
    URL.revokeObjectURL(u);
  };

  const uploadVfdv = async () => {
    if (!outVfdv) return;
    const f = new File([outVfdv.bytes.slice().buffer as ArrayBuffer], outVfdv.name, { type: 'application/octet-stream' });
    try {
      const r = await onUploadFile('/api/upload', f, 'video', setTranscodePct);
      toast.success(`已直传至板端 SD 卡：${r.slice(0, 60)}`);
    } catch (err) {
      toast.error(`上传失败: ${err instanceof Error ? err.message : String(err)}`);
    }
  };

  return (
    <div className="space-y-4">
      {/* Native USB One-Click Flasher Card */}
      <section className="studio-card border-[var(--accent)]/40 p-5">
        <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
          <div className="flex items-center gap-2">
            <Usb className="h-4 w-4 text-[var(--accent)]" />
            <h2 className="text-sm font-semibold">USB 串口一键刷机（保配置防变砖）</h2>
            <InfoTip
              title="对齐 VFD_Flasher.exe 物理跳过 NVS 写法"
              text="全片镜像 full.bin 自动按 0x0(DIO 引导)/0x8000(分区表)/0xE000(boot_app0)/0x10000(app0) 分段写入，物理跳过 0x9000..0xDFFF NVS 分区；刷前自动释放 COM 口防占用冲突！"
            />
          </div>
          {desktopMode && (
            <button type="button" onClick={() => void refreshFlashPorts()} className="studio-btn px-2.5 py-1 text-[11px]">
              刷新串口
            </button>
          )}
        </div>

        {!desktopMode ? (
          <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-3 text-xs text-[var(--text-muted)]">
            原生 USB 一键刷机仅在桌面端 <code>GP1247AI_Studio.exe</code> 中可用，浏览器模式请使用下方无线 OTA 或独立 <code>VFD_Flasher.exe</code>。
          </div>
        ) : (
          <div className="space-y-3">
            <div className="grid gap-3 sm:grid-cols-2">
              <label className="text-xs">
                <span className="text-[var(--text-muted)]">目标 ESP32-S3 串口</span>
                <select
                  value={selPort}
                  onChange={(e) => setSelPort(e.target.value)}
                  className="studio-input mt-1 w-full font-mono text-xs"
                >
                  {ports.length === 0 && <option value="">未检测到串口</option>}
                  {ports.map((p) => (
                    <option key={p.portName} value={p.portName}>
                      {p.portName} {p.isVfd ? '★ ESP32-S3' : ''} {p.product ? `(${p.product})` : ''}
                    </option>
                  ))}
                </select>
              </label>

              <label className="text-xs">
                <span className="text-[var(--text-muted)]">刷写模式</span>
                <select
                  value={flashMode}
                  onChange={(e) => {
                    setFlashMode(e.target.value as 'keep_nvs' | 'erase_all');
                    setConfirmEraseOpen(false);
                  }}
                  className="studio-input mt-1 w-full text-xs"
                >
                  <option value="keep_nvs">保留配置升级（默认推荐 · 跳过 NVS）</option>
                  <option value="erase_all">全新空白板 / 救砖清空整片 Flash</option>
                </select>
              </label>
            </div>

            <div className="flex flex-wrap items-center gap-2 text-xs">
              <button
                type="button"
                onClick={() => setUseBundled(true)}
                className={`studio-btn text-xs ${useBundled ? 'studio-btn-primary' : ''}`}
              >
                <CheckCircle2 className="h-3.5 w-3.5" />
                内置官方封板固件 {bundled?.found ? `(SHA16 ${bundled.sha16})` : '(未找到)'}
              </button>
              <label className={`studio-btn cursor-pointer text-xs ${!useBundled ? 'studio-btn-primary' : ''}`}>
                <FileCode2 className="h-3.5 w-3.5" />
                {customBinFile ? `${customBinFile.name} (${customBinFile.info.kind})` : '选择本地 .bin'}
                <input
                  type="file"
                  accept=".bin"
                  className="hidden"
                  onChange={(e) => {
                    void pickUsbBin(e.target.files?.[0] ?? null);
                    e.target.value = '';
                  }}
                />
              </label>
            </div>

            {confirmEraseOpen && (
              <div className="rounded-lg border border-[var(--danger)] bg-[var(--danger)]/10 p-3 text-xs">
                <div className="flex items-center gap-2 font-semibold text-[var(--danger)]">
                  <AlertTriangle className="h-4 w-4" />
                  危险操作二次确认：将彻底擦除 16MB Flash 并清空 Wi-Fi 与所有设置！
                </div>
                <div className="mt-2 flex gap-2">
                  <button
                    type="button"
                    onClick={() => void triggerUsbFlash()}
                    className="rounded-md bg-[var(--danger)] px-3 py-1 text-xs font-semibold text-white"
                  >
                    确认擦除并全新刷入
                  </button>
                  <button type="button" onClick={() => setConfirmEraseOpen(false)} className="studio-btn text-xs">
                    取消
                  </button>
                </div>
              </div>
            )}

            <div className="flex flex-wrap items-center gap-3">
              <button
                type="button"
                disabled={flashing || !selPort}
                onClick={() => void triggerUsbFlash()}
                className="studio-btn studio-btn-primary text-xs"
              >
                {flashing ? <Loader2 className="h-3.5 w-3.5 animate-spin" /> : <Cpu className="h-3.5 w-3.5" />}
                {flashing ? `正在烧录 ${flashPct}%` : '开始 USB 一键刷机'}
              </button>
              <span className="text-xs text-[var(--text-muted)]">{flashMsg}</span>
            </div>

            {(flashing || flashPct > 0 || flashStage !== 'idle') && (
              <div className="h-2 overflow-hidden rounded-full bg-[var(--surface-alt)]">
                <div
                  className={`h-full transition-all ${flashStage === 'error' ? 'bg-[var(--danger)]' : 'bg-[var(--accent)]'}`}
                  style={{ width: `${flashPct}%` }}
                />
              </div>
            )}

            <button
              type="button"
              onClick={() => setFlashLogOpen((o) => !o)}
              className="flex cursor-pointer items-center gap-1 rounded px-1.5 py-0.5 text-[11px] text-[var(--text-muted)] transition hover:bg-[var(--surface-alt)] hover:text-[var(--accent)]"
            >
              {flashLogOpen ? <ChevronUp className="h-3.5 w-3.5" /> : <ChevronDown className="h-3.5 w-3.5" />}
              esptool 实时终端日志 ({flashLogs.length})
            </button>
            {flashLogOpen && (
              <pre className="max-h-40 overflow-y-auto rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-2.5 font-mono text-[10px] leading-relaxed">
                {flashLogs.length === 0 ? '暂无输出' : flashLogs.join('\n')}
              </pre>
            )}
          </div>
        )}
      </section>

      {/* Wireless Dropzone Card */}
      <section className="studio-card p-5">
        <div className="mb-4 flex flex-wrap items-center justify-between gap-2">
          <div className="flex items-center gap-2">
            <HardDriveUpload className="h-4 w-4 text-[var(--accent)]" />
            <h2 className="text-sm font-semibold">无线通道：OTA 固件、字库与视频上传</h2>
          </div>
          <span
            className={`rounded-full px-2.5 py-0.5 font-mono text-[11px] ${
              status?.otaArmed ? 'bg-[var(--accent-soft)] text-[var(--accent)]' : 'bg-[var(--surface-alt)] text-[var(--text-muted)]'
            }`}
          >
            OTA: {status?.otaArmed ? '已解锁 (ARMED)' : '已锁定'}
          </span>
        </div>

        <div
          {...getRootProps()}
          className={`flex cursor-pointer flex-col items-center justify-center rounded-xl border-2 border-dashed p-6 text-center transition ${
            isDragActive ? 'border-[var(--accent)] bg-[var(--accent-soft)]' : 'border-[var(--border-strong)] bg-[var(--surface-alt)]/60 hover:border-[var(--accent)]'
          }`}
        >
          <input {...getInputProps()} />
          <UploadCloud className="mb-2 h-7 w-7 text-[var(--accent)]" />
          <div className="text-xs font-semibold">拖拽 `.bin` 或 `.vfdv` 到此处，或点击选择</div>
        </div>

        {selectedFile && detectedKind && (
          <div className="mt-3 flex flex-wrap items-center justify-between gap-3 rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-3 text-xs">
            <div className="flex items-center gap-2">
              {detectedKind === 'bin' ? <FileCode2 className="h-4 w-4 text-[var(--accent)]" /> : <Film className="h-4 w-4 text-[var(--teal)]" />}
              <span className="font-mono font-semibold">{selectedFile.name}</span>
              <span className="text-[var(--text-muted)]">({fmtSize(selectedFile.size)})</span>
            </div>
            <div className="flex items-center gap-2">
              {detectedKind === 'bin' && (
                <>
                  <button type="button" onClick={() => setBinTarget('ota')} className={`studio-btn px-2 py-1 text-[11px] ${binTarget === 'ota' ? 'studio-btn-primary' : ''}`}>
                    OTA
                  </button>
                  <button type="button" onClick={() => setBinTarget('font')} className={`studio-btn px-2 py-1 text-[11px] ${binTarget === 'font' ? 'studio-btn-primary' : ''}`}>
                    <Type className="h-3 w-3" /> 字库
                  </button>
                </>
              )}
              <button type="button" disabled={uploading} onClick={() => void startUpload()} className="studio-btn studio-btn-primary text-xs">
                {uploading ? `${progress}%` : '开始无线上传'}
              </button>
            </div>
          </div>
        )}
      </section>

      {/* Lightweight Zero-FFmpeg Video -> .vfdv Transcoder */}
      <section className="studio-card overflow-hidden p-0">
        <button
          type="button"
          onClick={() => setVfdvOpen((v) => !v)}
          className="flex w-full cursor-pointer items-center justify-between p-5 text-left transition hover:bg-[var(--surface-alt)]"
        >
          <div className="flex items-center gap-2">
            <Film className="h-4 w-4 text-[var(--teal)]" />
            <h2 className="text-sm font-semibold">轻量 .vfdv 视频转码工坊（零 FFmpeg 依赖）</h2>
          </div>
          {vfdvOpen ? <ChevronUp className="h-4 w-4 text-[var(--text-muted)]" /> : <ChevronDown className="h-4 w-4 text-[var(--text-muted)]" />}
        </button>

        {vfdvOpen && (
          <div className="space-y-3 border-t border-[var(--border)] p-5 pt-4 text-xs">
            <div className="flex flex-wrap items-center gap-3">
              <label className="studio-btn cursor-pointer text-xs">
                <Film className="h-3.5 w-3.5" />
                {videoSrcFile ? videoSrcFile.name : '选择 .mp4 / .webm 视频'}
                <input
                  type="file"
                  accept="video/mp4,video/webm,.mp4,.webm"
                  className="hidden"
                  onChange={(e) => {
                    setVideoSrcFile(e.target.files?.[0] ?? null);
                    setOutVfdv(null);
                  }}
                />
              </label>
              <select value={ditherMode} onChange={(e) => setDitherMode(e.target.value as DitherMode)} className="studio-input text-xs">
                <option value="bayer4">Bayer 4×4 有序抖动</option>
                <option value="floyd">Floyd-Steinberg 误差扩散</option>
                <option value="threshold">黑白阈值</option>
              </select>
              <select value={vFps} onChange={(e) => setVFps(Number(e.target.value))} className="studio-input font-mono text-xs">
                <option value={10}>10 FPS</option>
                <option value={15}>15 FPS</option>
                <option value={20}>20 FPS</option>
              </select>
              <label className="flex items-center gap-1.5">
                <span className="text-[var(--text-muted)]">前</span>
                <input type="number" min={2} max={60} value={vMaxSec} onChange={(e) => setVMaxSec(Number(e.target.value))} className="studio-input w-14 font-mono text-xs" />
                <span className="text-[var(--text-muted)]">秒</span>
              </label>
            </div>

            <div className="grid gap-3 sm:grid-cols-3">
              <label>
                <span className="text-[var(--text-muted)]">亮度 {vBright}</span>
                <input type="range" min={-80} max={80} value={vBright} onChange={(e) => setVBright(Number(e.target.value))} className="mt-1 w-full accent-[var(--accent)]" />
              </label>
              <label>
                <span className="text-[var(--text-muted)]">对比度 {vContrast.toFixed(1)}</span>
                <input type="range" min={0.4} max={2.2} step={0.1} value={vContrast} onChange={(e) => setVContrast(Number(e.target.value))} className="mt-1 w-full accent-[var(--accent)]" />
              </label>
              <label>
                <span className="text-[var(--text-muted)]">阈值 {vThresh}</span>
                <input type="range" min={30} max={220} value={vThresh} onChange={(e) => setVThresh(Number(e.target.value))} className="mt-1 w-full accent-[var(--accent)]" />
              </label>
            </div>

            <div className="rounded-lg border border-[var(--border)] bg-[#051616] p-2">
              <canvas
                ref={previewCanvasRef}
                width={VFDV_W}
                height={VFDV_H}
                className="mx-auto block w-full max-w-[506px]"
                style={{ imageRendering: 'pixelated' }}
              />
            </div>

            <div className="flex flex-wrap items-center gap-2">
              <button
                type="button"
                disabled={!videoSrcFile || transcoding}
                onClick={() => void transcodeVideo()}
                className="studio-btn studio-btn-primary text-xs"
              >
                {transcoding ? <Loader2 className="h-3.5 w-3.5 animate-spin" /> : <Film className="h-3.5 w-3.5" />}
                {transcoding ? `转码中 ${transcodePct}%` : '开始转码为 .vfdv'}
              </button>
              {outVfdv && (
                <>
                  <button type="button" onClick={downloadVfdv} className="studio-btn text-xs">
                    <Download className="h-3.5 w-3.5" /> 下载 {outVfdv.name} ({fmtSize(outVfdv.bytes.length)})
                  </button>
                  <button type="button" onClick={() => void uploadVfdv()} className="studio-btn text-xs">
                    <UploadCloud className="h-3.5 w-3.5" /> 直传至板端 SD 卡
                  </button>
                </>
              )}
            </div>
          </div>
        )}
      </section>

      {/* Reserved DOOM Dual-Partition Plugin Slot Card */}
      <section className="studio-card border-dashed p-5 opacity-90">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex items-center gap-3">
            <div className="flex h-10 w-10 items-center justify-center rounded-lg border border-[var(--border-strong)] bg-[var(--surface-alt)] text-[var(--accent)]">
              <Gamepad2 className="h-5 w-5" />
            </div>
            <div>
              <div className="flex items-center gap-2">
                <h3 className="text-sm font-semibold">双分区插件槽（app1 / DOOM 扩展位）</h3>
                <span className="inline-flex items-center gap-1 rounded-full border border-[var(--border)] bg-[var(--surface-alt)] px-2 py-0.5 font-mono text-[10px] text-[var(--text-muted)]">
                  <Lock className="h-2.5 w-2.5" /> 预留
                </span>
              </div>
              <p className="mt-0.5 text-xs text-[var(--text-muted)]">
                16MB Flash 独立预留 app1 插件分区，支持未来按需热切换扩展。
              </p>
            </div>
          </div>
          <div className="inline-flex items-center gap-1.5 font-mono text-[11px] text-[var(--text-muted)]">
            <ShieldAlert className="h-3.5 w-3.5" /> 隔离保护
          </div>
        </div>
      </section>
    </div>
  );
}
