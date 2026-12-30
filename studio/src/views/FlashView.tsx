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
  HardDriveUpload,
  Loader2,
  Type,
  UploadCloud,
  Usb,
  Wifi,
} from 'lucide-react';
import { toast } from 'sonner';
import type { DeviceStatus, TransportMode } from '../transport/types';
import { isTauri, tauriInvoke } from '../transport/tauriEnv';
import { InfoTip } from '../components/InfoTip';
import { PluginSlotCard } from '../components/PluginSlotCard';
import {
  VFDV_FB_BYTES,
  VFDV_H,
  VFDV_W,
  encodeVfdvFile,
  encodeVfdvV2File,
  rgbaToVfdBand,
  rgbaToVfdGray4Band,
  type Gray4Mode,
  type VfdvVideoMode,
} from '../lib/vfdvEncoder';

interface FlashViewProps {
  status: DeviceStatus | null;
  mode: TransportMode;
  wifiHost: string;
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

interface OtaProgEvent {
  stage: string;
  percent: number;
  message: string;
}

interface WifiOtaResp {
  status: number;
  ok: boolean;
  body: string;
  sliceKind: string;
  appBytes: number;
  sha16: string;
}

type BinTarget = 'ota' | 'font';
type MonoDitherMode = 'bayer4' | 'floyd' | 'threshold';

// True 505nm 4-level phosphor palette: L0, L1, L2, L3
const PHOSPHOR_4: ReadonlyArray<readonly [number, number, number]> = [
  [0x06, 0x0e, 0x0c],
  [0x14, 0x60, 0x4e],
  [0x2c, 0xb8, 0x94],
  [0x60, 0xff, 0xd6],
];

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

/** Browser-mode fallback slicer: extracts app0 at 0x10000 when user drops a merged full.bin. */
function sliceFullBinBrowser(raw: Uint8Array): { bytes: Uint8Array; sliced: boolean } {
  const isPart = raw.length > 0x10000 && raw[0x8000] === 0xaa && raw[0x8001] === 0x50;
  if (isPart && raw[0x10000] === 0xe9) {
    return { bytes: raw.subarray(0x10000), sliced: true };
  }
  return { bytes: raw, sliced: false };
}

export function FlashView({ status, mode, wifiHost, onUploadFile }: FlashViewProps) {
  const desktopMode = isTauri();
  const wifiReady = mode === 'wifi' && Boolean(wifiHost.trim());
  const runningPart = status?.runningPart || '';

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

  // ---- Wireless One-Click HTTP OTA State (v1.2.2) ----
  const [otaBusy, setOtaBusy] = useState(false);
  const [otaPct, setOtaPct] = useState(0);
  const [otaMsg, setOtaMsg] = useState('免插线走 HTTP :80 升级主固件，自动识别 full.bin 切片并 100% 保留 NVS');
  const [otaStage, setOtaStage] = useState<'idle' | 'slicing' | 'uploading' | 'rebooting' | 'done' | 'error'>('idle');
  const [otaCustomFile, setOtaCustomFile] = useState<File | null>(null);

  // ---- Wireless OTA / Font / Upload Dropzone State ----
  const [selectedFile, setSelectedFile] = useState<File | null>(null);
  const [detectedKind, setDetectedKind] = useState<'bin' | 'video' | null>(null);
  const [binTarget, setBinTarget] = useState<BinTarget>('ota');
  const [uploading, setUploading] = useState(false);
  const [progress, setProgress] = useState(0);

  // ---- Lightweight .vfdv Video Transcoder State (v1.2.2: 4-GRAY VFDV v2 + 1-BIT VFDV v1) ----
  const [vfdvOpen, setVfdvOpen] = useState(false);
  const [videoSrcFile, setVideoSrcFile] = useState<File | null>(null);
  const [videoMode, setVideoMode] = useState<VfdvVideoMode>('gray4');
  const [gray4Mode, setGray4Mode] = useState<Gray4Mode>('gray4_bayer');
  const [monoDither, setMonoDither] = useState<MonoDitherMode>('bayer4');
  const [vBright, setVBright] = useState(0);
  const [vContrast, setVContrast] = useState(1.1);
  const [vGamma, setVGamma] = useState(1.6);
  const [vThresh, setVThresh] = useState(128);
  const [vFps, setVFps] = useState(15);
  const [vMaxSec, setVMaxSec] = useState(15);
  const [transcoding, setTranscoding] = useState(false);
  const [transcodePct, setTranscodePct] = useState(0);
  const [outVfdv, setOutVfdv] = useState<{ name: string; bytes: Uint8Array; frames: number; isGray4: boolean } | null>(null);
  const previewCanvasRef = useRef<HTMLCanvasElement | null>(null);
  const sampleRgbaRef = useRef<Uint8ClampedArray | null>(null);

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

    let unlistenFlash: (() => void) | null = null;
    let unlistenOta: (() => void) | null = null;
    void import('@tauri-apps/api/event').then(async ({ listen }) => {
      unlistenFlash = await listen<FlashProgEvent>('vfd://flash-progress', (ev) => {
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
      unlistenOta = await listen<OtaProgEvent>('vfd://ota-progress', (ev) => {
        const p = ev.payload;
        if (!p) return;
        setOtaPct(p.percent);
        setOtaMsg(p.message);
        if (p.stage === 'slicing' || p.stage === 'uploading' || p.stage === 'rebooting') {
          setOtaStage(p.stage);
        } else if (p.stage === 'error') {
          setOtaStage('error');
        }
      });
    });
    return () => {
      unlistenFlash?.();
      unlistenOta?.();
    };
  }, [desktopMode, refreshFlashPorts]);

  const pollDeviceReboot = useCallback(async (targetHost: string) => {
    setOtaStage('rebooting');
    setOtaPct(94);
    setOtaMsg('设备已接受升级，正在重启并等待重新上线...');
    const start = Date.now();
    await new Promise((r) => setTimeout(r, 2800));
    while (Date.now() - start < 25000) {
      try {
        let ok = false;
        let part = '';
        if (isTauri()) {
          const r = await tauriInvoke<{ status: number; ok: boolean; body: string }>('vfd_http_request', {
            target: targetHost,
            path: '/api/status',
            method: 'GET',
          });
          if (r.ok) {
            ok = true;
            part = (JSON.parse(r.body) as DeviceStatus).runningPart || '';
          }
        } else {
          const r = await fetch(`/vfd-api/api/status`, {
            cache: 'no-store',
            headers: { 'X-VFD-Target': targetHost },
          });
          if (r.ok) {
            ok = true;
            part = ((await r.json()) as DeviceStatus).runningPart || '';
          }
        }
        if (ok) {
          setOtaStage('done');
          setOtaPct(100);
          setOtaMsg(`无线升级成功！设备已重新上线（当前运行分区：${part || 'unknown'}）`);
          toast.success(`无线 OTA 升级成功，当前运行分区：${part || 'unknown'}`);
          return;
        }
      } catch {
        // still rebooting
      }
      await new Promise((r) => setTimeout(r, 1200));
    }
    setOtaStage('done');
    setOtaPct(100);
    setOtaMsg('已发送重启指令，若状态未自动刷新请稍候手动重连');
  }, []);

  const runWifiOta = async (useBuiltin: boolean) => {
    if (!wifiReady) {
      toast.warning('请先切换到 Wi-Fi 模式并连接设备');
      return;
    }
    const target = wifiHost.trim();
    setOtaBusy(true);
    setOtaPct(10);
    setOtaStage('slicing');
    try {
      if (useBuiltin) {
        if (!desktopMode) {
          throw new Error('内置固件无线一键升级仅在桌面端 GP1247AI_Studio.exe 中可用，浏览器模式请拖入本地 .bin');
        }
        const res = await tauriInvoke<WifiOtaResp>('wifi_ota_upload_bundled', { target });
        if (!res.ok) throw new Error(`HTTP ${res.status}: ${res.body}`);
        await pollDeviceReboot(target);
      } else if (otaCustomFile) {
        const raw = new Uint8Array(await otaCustomFile.arrayBuffer());
        if (desktopMode) {
          const res = await tauriInvoke<WifiOtaResp>('wifi_ota_upload_bytes', {
            target,
            fileName: otaCustomFile.name,
            bytesB64: bytesToBase64(raw),
          });
          if (!res.ok) throw new Error(`HTTP ${res.status}: ${res.body}`);
        } else {
          const { bytes, sliced } = sliceFullBinBrowser(raw);
          setOtaStage('uploading');
          setOtaMsg(sliced ? `已从 full.bin 自动切出 App 镜像 (${fmtSize(bytes.length)})，上传中...` : `上传 ${otaCustomFile.name} 中...`);
          const f = new File([bytes.slice().buffer as ArrayBuffer], 'gp1247ai_app.bin', { type: 'application/octet-stream' });
          await onUploadFile('/api/ota/upload', f, 'firmware', setOtaPct);
        }
        await pollDeviceReboot(target);
      } else {
        toast.warning('请先选择本地 firmware.bin 或 full.bin');
      }
    } catch (err) {
      const msg = err instanceof Error ? err.message : String(err);
      setOtaStage('error');
      setOtaPct(0);
      setOtaMsg(`无线升级失败：${msg}`);
      toast.error(`无线升级失败：${msg}`);
    } finally {
      setOtaBusy(false);
    }
  };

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
    setUploading(true);
    setProgress(0);
    try {
      if (detectedKind === 'bin' && binTarget === 'ota') {
        const raw = new Uint8Array(await selectedFile.arrayBuffer());
        if (desktopMode && wifiReady) {
          const res = await tauriInvoke<WifiOtaResp>('wifi_ota_upload_bytes', {
            target: wifiHost.trim(),
            fileName: selectedFile.name,
            bytesB64: bytesToBase64(raw),
          });
          if (!res.ok) throw new Error(`HTTP ${res.status}: ${res.body}`);
          setProgress(100);
          toast.success(`OTA 上传成功 (${res.sliceKind === 'sliced_from_full' ? '已从 full.bin 切片' : '纯 App'})，设备正在重启...`);
          void pollDeviceReboot(wifiHost.trim());
        } else {
          const { bytes, sliced } = sliceFullBinBrowser(raw);
          const f = new File([bytes.slice().buffer as ArrayBuffer], 'gp1247ai_app.bin', { type: 'application/octet-stream' });
          const reply = await onUploadFile('/api/ota/upload', f, 'firmware', setProgress);
          toast.success(`OTA 上传完成${sliced ? '（已自动切片）' : ''}: ${reply.slice(0, 60)}`);
          if (wifiReady) void pollDeviceReboot(wifiHost.trim());
        }
      } else {
        const path = detectedKind === 'video' ? '/api/upload' : '/api/font';
        const fieldName = detectedKind === 'video' ? 'video' : 'file';
        const reply = await onUploadFile(path, selectedFile, fieldName, setProgress);
        toast.success(
          detectedKind === 'video'
            ? `视频上传完成 (${reply.slice(0, 48)})，可在「扩展模块 → 复古视频」播放！`
            : `字库上传完成 (${path}): ${reply.slice(0, 60)}`,
        );
      }
    } catch (err) {
      toast.error(`上传失败: ${err instanceof Error ? err.message : String(err)}`);
    } finally {
      setUploading(false);
    }
  };

  // Preview 1 frame helper (true 4-level 505nm phosphor palette for VFDV v2)
  const drawFramePreview = useCallback((fb: Uint8Array, isGray4: boolean) => {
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
        const msbCol = fb[base + x];
        const lsbCol = isGray4 ? fb[VFDV_FB_BYTES + base + x] : msbCol;
        for (let bit = 0; bit < maxBits; bit++) {
          const mask = 0x80 >> bit;
          const lv = ((msbCol & mask) ? 2 : 0) | ((lsbCol & mask) ? 1 : 0);
          const rgb = PHOSPHOR_4[lv];
          const idx = ((y0 + bit) * VFDV_W + x) * 4;
          img.data[idx] = rgb[0];
          img.data[idx + 1] = rgb[1];
          img.data[idx + 2] = rgb[2];
          img.data[idx + 3] = 255;
        }
      }
    }
    ctx.putImageData(img, 0, 0);
  }, []);

  // Re-render live preview immediately whenever sliders/mode change after selecting a video
  useEffect(() => {
    const sample = sampleRgbaRef.current;
    if (!sample) return;
    if (videoMode === 'gray4') {
      drawFramePreview(rgbaToVfdGray4Band(sample, gray4Mode, vBright, vContrast, vGamma), true);
    } else {
      drawFramePreview(rgbaToVfdBand(sample, monoDither, vBright, vContrast, vThresh), false);
    }
  }, [videoMode, gray4Mode, monoDither, vBright, vContrast, vGamma, vThresh, drawFramePreview]);

  const loadVideoSampleFrame = async (file: File) => {
    const url = URL.createObjectURL(file);
    try {
      const vid = document.createElement('video');
      vid.src = url;
      vid.muted = true;
      vid.playsInline = true;
      await new Promise<void>((res, rej) => {
        vid.onloadedmetadata = () => res();
        vid.onerror = () => rej(new Error('无法读取视频帧'));
      });
      vid.currentTime = Math.min(0.5, (vid.duration || 1) * 0.25);
      await new Promise<void>((res) => {
        vid.onseeked = () => res();
      });
      const off = document.createElement('canvas');
      off.width = VFDV_W;
      off.height = VFDV_H;
      const octx = off.getContext('2d', { willReadFrequently: true });
      if (!octx) return;
      const vw = vid.videoWidth || VFDV_W;
      const vh = vid.videoHeight || VFDV_H;
      const scale = Math.max(VFDV_W / vw, VFDV_H / vh);
      const dw = vw * scale;
      const dh = vh * scale;
      octx.fillStyle = '#000';
      octx.fillRect(0, 0, VFDV_W, VFDV_H);
      octx.drawImage(vid, (VFDV_W - dw) / 2, (VFDV_H - dh) / 2, dw, dh);
      const img = octx.getImageData(0, 0, VFDV_W, VFDV_H);
      sampleRgbaRef.current = new Uint8ClampedArray(img.data);
      if (videoMode === 'gray4') {
        drawFramePreview(rgbaToVfdGray4Band(img.data, gray4Mode, vBright, vContrast, vGamma), true);
      } else {
        drawFramePreview(rgbaToVfdBand(img.data, monoDither, vBright, vContrast, vThresh), false);
      }
    } catch {
      // silent preview failure
    } finally {
      URL.revokeObjectURL(url);
    }
  };

  const transcodeVideo = async () => {
    if (!videoSrcFile) return;
    setTranscoding(true);
    setTranscodePct(0);
    setOutVfdv(null);
    const url = URL.createObjectURL(videoSrcFile);
    const isGray = videoMode === 'gray4';
    try {
      const vid = document.createElement('video');
      vid.src = url;
      vid.muted = true;
      vid.playsInline = true;
      await new Promise<void>((res, rej) => {
        vid.onloadedmetadata = () => res();
        vid.onerror = () => rej(new Error('无法解码视频文件'));
      });
      const dur = Math.min(vid.duration || vMaxSec, Math.max(2, Math.min(60, vMaxSec)));
      const totalFrames = Math.max(1, Math.floor(dur * vFps));
      const off = document.createElement('canvas');
      off.width = VFDV_W;
      off.height = VFDV_H;
      const octx = off.getContext('2d', { willReadFrequently: true });
      if (!octx) throw new Error('Canvas 不可用');

      const frames: Uint8Array[] = [];
      for (let i = 0; i < totalFrames; i++) {
        vid.currentTime = i / vFps;
        await new Promise<void>((res) => {
          vid.onseeked = () => res();
        });
        const vw = vid.videoWidth || VFDV_W;
        const vh = vid.videoHeight || VFDV_H;
        const scale = Math.max(VFDV_W / vw, VFDV_H / vh);
        const dw = vw * scale;
        const dh = vh * scale;
        octx.fillStyle = '#000';
        octx.fillRect(0, 0, VFDV_W, VFDV_H);
        octx.drawImage(vid, (VFDV_W - dw) / 2, (VFDV_H - dh) / 2, dw, dh);
        const img = octx.getImageData(0, 0, VFDV_W, VFDV_H);
        if (i === 0) sampleRgbaRef.current = new Uint8ClampedArray(img.data);
        const fb = isGray
          ? rgbaToVfdGray4Band(img.data, gray4Mode, vBright, vContrast, vGamma)
          : rgbaToVfdBand(img.data, monoDither, vBright, vContrast, vThresh);
        frames.push(fb);
        if (i % 4 === 0 || i === totalFrames - 1) {
          drawFramePreview(fb, isGray);
          setTranscodePct(Math.round(((i + 1) * 100) / totalFrames));
        }
      }
      const bin = isGray ? encodeVfdvV2File(frames, vFps, 30) : encodeVfdvFile(frames, vFps, 30);
      const suffix = isGray ? '_g4.vfdv' : '.vfdv';
      const baseName = videoSrcFile.name.replace(/\.[^.]+$/, '') + suffix;
      setOutVfdv({ name: baseName, bytes: bin, frames: frames.length, isGray4: isGray });
      toast.success(`转码完成：${baseName} (${isGray ? 'VFDV v2 4级灰度' : 'VFDV v1 1-bit'} · ${frames.length} 帧 · ${fmtSize(bin.length)})`);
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
      toast.success(`已上传 ${outVfdv.name} (${r.slice(0, 48)})，可在「扩展模块 → 复古视频」立即播放！`);
    } catch (err) {
      toast.error(`上传失败: ${err instanceof Error ? err.message : String(err)}`);
    }
  };

  return (
    <div className="space-y-4">
      {/* v1.2.2: One-Click Pure HTTP Wireless OTA Card */}
      <section className="studio-card border-[var(--teal)]/45 p-5">
        <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
          <div className="flex items-center gap-2">
            <Wifi className="h-4 w-4 text-[var(--teal)]" />
            <h2 className="text-sm font-semibold">Wi-Fi 无线一键升级主固件（免拆线 · 保 NVS）</h2>
            <InfoTip
              title="纯 HTTP :80 通道无线 OTA"
              text="直接流式上传至 /api/ota/upload，绕过 Windows 防火墙拦截 :3232 端口；自动识别 full.bin 并从 0x10000 提取纯 App 段写入空闲分区，100% 保留 Wi-Fi、天气与卡片配置！"
            />
          </div>
          <span className="rounded-full bg-[var(--surface-alt)] px-2.5 py-0.5 font-mono text-[11px] text-[var(--text-muted)]">
            当前分区：{runningPart || (wifiReady ? '检测中' : '未连 Wi-Fi')}
          </span>
        </div>

        {!wifiReady ? (
          <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-3 text-xs text-[var(--text-muted)]">
            当前处于 USB 模式或未连接 Wi-Fi 设备。切换到顶栏 <b>Wi-Fi</b> 模式并连上设备（如 <code>vfd.local</code>）后即可免插线一键升级！
          </div>
        ) : (
          <div className="space-y-3">
            {runningPart === 'app1' && (
              <div className="rounded-lg border border-[var(--warn)]/50 bg-[var(--warn)]/10 px-3 py-2 text-xs text-[var(--warn)]">
                提示：当前固件运行在 <b>app1 (ota_1)</b>，暂时占用了独立插件槽。再点击一次无线升级即可跳回 <b>app0</b>，自动腾空 4MB 独立插件槽！
              </div>
            )}

            <div className="flex flex-wrap items-center gap-2">
              {desktopMode && (
                <button
                  type="button"
                  disabled={otaBusy || !bundled?.found}
                  onClick={() => void runWifiOta(true)}
                  className="studio-btn studio-btn-primary text-xs"
                >
                  {otaBusy ? <Loader2 className="h-3.5 w-3.5 animate-spin" /> : <UploadCloud className="h-3.5 w-3.5" />}
                  一键无线升级内置最新 v1.2.2 固件 {bundled?.found ? `(SHA16 ${bundled.sha16})` : ''}
                </button>
              )}
              <label className="studio-btn cursor-pointer text-xs">
                <FileCode2 className="h-3.5 w-3.5" />
                {otaCustomFile ? `${otaCustomFile.name} (${fmtSize(otaCustomFile.size)})` : '选择本地 firmware.bin / full.bin'}
                <input
                  type="file"
                  accept=".bin"
                  className="hidden"
                  onChange={(e) => {
                    setOtaCustomFile(e.target.files?.[0] ?? null);
                    e.target.value = '';
                  }}
                />
              </label>
              {otaCustomFile && (
                <button
                  type="button"
                  disabled={otaBusy}
                  onClick={() => void runWifiOta(false)}
                  className="studio-btn studio-btn-primary text-xs"
                >
                  {otaBusy ? <Loader2 className="h-3.5 w-3.5 animate-spin" /> : <Wifi className="h-3.5 w-3.5" />}
                  无线升级此文件
                </button>
              )}
            </div>

            {(otaBusy || otaPct > 0 || otaStage !== 'idle') && (
              <div className="h-2 overflow-hidden rounded-full bg-[var(--surface-alt)]">
                <div
                  className={`h-full transition-all ${otaStage === 'error' ? 'bg-[var(--danger)]' : 'bg-[var(--teal)]'}`}
                  style={{ width: `${otaPct}%` }}
                />
              </div>
            )}
            <div className="text-xs text-[var(--text-muted)]">{otaMsg}</div>
          </div>
        )}
      </section>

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
            原生 USB 一键刷机仅在桌面端 <code>GP1247AI_Studio.exe</code> 中可用，浏览器模式请使用上方无线 OTA 或独立 <code>VFD_Flasher.exe</code>。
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
            <h2 className="text-sm font-semibold">拖拽上传：OTA 固件、字库与 .vfdv 视频</h2>
          </div>
          <span
            className={`rounded-full px-2.5 py-0.5 font-mono text-[11px] ${
              status?.otaArmed ? 'bg-[var(--accent-soft)] text-[var(--accent)]' : 'bg-[var(--surface-alt)] text-[var(--text-muted)]'
            }`}
          >
            ArduinoOTA: {status?.otaArmed ? '已解锁' : '待机 (HTTP直连可用)'}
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
          <div className="text-xs font-semibold">拖拽 `.bin`（自动切片 full.bin）或 `.vfdv` 到此处</div>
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
                    HTTP OTA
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

      {/* Lightweight Zero-FFmpeg Video -> .vfdv Transcoder (v1.2.2: 4-GRAY VFDV v2 default!) */}
      <section className="studio-card overflow-hidden p-0">
        <button
          type="button"
          onClick={() => setVfdvOpen((v) => !v)}
          className="flex w-full cursor-pointer items-center justify-between p-5 text-left transition hover:bg-[var(--surface-alt)]"
        >
          <div className="flex items-center gap-2">
            <Film className="h-4 w-4 text-[var(--teal)]" />
            <h2 className="text-sm font-semibold">轻量 .vfdv 视频转码工坊（支持 75Hz 四级灰度 VFDV v2 · 零 FFmpeg）</h2>
          </div>
          {vfdvOpen ? <ChevronUp className="h-4 w-4 text-[var(--text-muted)]" /> : <ChevronDown className="h-4 w-4 text-[var(--text-muted)]" />}
        </button>

        {vfdvOpen && (
          <div className="space-y-3 border-t border-[var(--border)] p-5 pt-4 text-xs">
            <div className="flex flex-wrap items-center gap-2">
              <label className="studio-btn cursor-pointer text-xs">
                <Film className="h-3.5 w-3.5" />
                {videoSrcFile ? videoSrcFile.name : '选择 .mp4 / .webm 视频'}
                <input
                  type="file"
                  accept="video/mp4,video/webm,.mp4,.webm"
                  className="hidden"
                  onChange={(e) => {
                    const f = e.target.files?.[0] ?? null;
                    setVideoSrcFile(f);
                    setOutVfdv(null);
                    if (f) void loadVideoSampleFrame(f);
                  }}
                />
              </label>

              <button
                type="button"
                onClick={() => setVideoMode('gray4')}
                className={`studio-btn px-2.5 py-1 text-xs ${videoMode === 'gray4' ? 'studio-btn-primary' : ''}`}
              >
                4 级灰度 (VFDV v2 · 推荐)
              </button>
              <button
                type="button"
                onClick={() => setVideoMode('mono1')}
                className={`studio-btn px-2.5 py-1 text-xs ${videoMode === 'mono1' ? 'studio-btn-primary' : ''}`}
              >
                1-bit 黑白 (VFDV v1)
              </button>

              {videoMode === 'gray4' ? (
                <select value={gray4Mode} onChange={(e) => setGray4Mode(e.target.value as Gray4Mode)} className="studio-input text-xs">
                  <option value="gray4_bayer">4 级有序抖动 (Bayer 4×4)</option>
                  <option value="gray4_clean">4 级平滑直量化</option>
                </select>
              ) : (
                <select value={monoDither} onChange={(e) => setMonoDither(e.target.value as MonoDitherMode)} className="studio-input text-xs">
                  <option value="bayer4">Bayer 4×4 有序抖动</option>
                  <option value="floyd">Floyd-Steinberg 误差扩散</option>
                  <option value="threshold">黑白阈值</option>
                </select>
              )}

              <select value={vFps} onChange={(e) => setVFps(Number(e.target.value))} className="studio-input font-mono text-xs">
                <option value={10}>10 FPS</option>
                <option value={15}>15 FPS</option>
                <option value={24}>24 FPS</option>
                <option value={30}>30 FPS</option>
              </select>
              <label className="flex items-center gap-1.5">
                <span className="text-[var(--text-muted)]">最长</span>
                <input
                  type="number"
                  min={2}
                  max={60}
                  value={vMaxSec}
                  onChange={(e) => setVMaxSec(Math.max(2, Math.min(60, Number(e.target.value) || 15)))}
                  className="studio-input w-14 font-mono text-xs"
                />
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
              {videoMode === 'gray4' ? (
                <label>
                  <span className="text-[var(--text-muted)]">Gamma {vGamma.toFixed(1)}</span>
                  <input type="range" min={1.0} max={2.4} step={0.1} value={vGamma} onChange={(e) => setVGamma(Number(e.target.value))} className="mt-1 w-full accent-[var(--accent)]" />
                </label>
              ) : (
                <label>
                  <span className="text-[var(--text-muted)]">阈值 {vThresh}</span>
                  <input type="range" min={30} max={220} value={vThresh} onChange={(e) => setVThresh(Number(e.target.value))} className="mt-1 w-full accent-[var(--accent)]" />
                </label>
              )}
            </div>

            <div className="rounded-lg border border-[var(--border)] bg-[#060e0c] p-2">
              <canvas
                ref={previewCanvasRef}
                width={VFDV_W}
                height={VFDV_H}
                className="mx-auto block w-full max-w-[506px]"
                style={{ imageRendering: 'pixelated' }}
              />
              <div className="mt-1.5 flex items-center justify-center gap-3 text-[10px] text-[var(--text-muted)]">
                <span>505nm 实时预览 ({videoMode === 'gray4' ? '真 4 级灰度' : '1-bit 黑白'})</span>
                {videoMode === 'gray4' && (
                  <span className="flex items-center gap-1">
                    {PHOSPHOR_4.map((rgb, i) => (
                      <span
                        key={i}
                        className="inline-block h-2.5 w-4 rounded-sm border border-white/15"
                        style={{ backgroundColor: `rgb(${rgb[0]},${rgb[1]},${rgb[2]})` }}
                        title={`L${i}`}
                      />
                    ))}
                  </span>
                )}
              </div>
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
                    <UploadCloud className="h-3.5 w-3.5" /> 上传至设备 LittleFS
                  </button>
                </>
              )}
            </div>
          </div>
        )}
      </section>

      {/* #V12-B: Active ota_1 4MB Offline Standalone Plugin Slot Card */}
      <PluginSlotCard selPort={selPort} wifiHost={status?.ip} onUploadFile={onUploadFile} />
    </div>
  );
}
