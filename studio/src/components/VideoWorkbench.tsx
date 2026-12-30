import { useCallback, useEffect, useRef, useState } from 'react';
import {
  ChevronDown,
  ChevronUp,
  Crosshair,
  Download,
  Film,
  Flag,
  Loader2,
  Pause,
  Play,
  Square,
  UploadCloud,
} from 'lucide-react';
import { toast } from 'sonner';
import type { DeviceStatus, TransportMode } from '../transport/types';
import { blitFramebufferToU32 } from '../transport/codec';
import { fmtBytes as fmtSize } from '../lib/format';
import { transcodeVideoToVfdv } from '../lib/videoTranscoder';
import { DeviceClipLibrary } from './DeviceClipLibrary';
import {
  VFDV_H,
  VFDV_TEMPLATES,
  VFDV_W,
  computePanLimits,
  computeViewfinderRect,
  computeZoomPanSourceRect,
  decodeVfdvFile,
  getVfdvTemplate,
  rgbaToVfdBand,
  rgbaToVfdGray4Band,
  type DecodedVfdvClip,
  type Gray4Mode,
  type MonoDitherMode,
  type VfdvTemplateId,
  type VfdvVideoMode,
} from '../lib/vfdvEncoder';
import { applyTemplateHudOverlay } from '../lib/vfdvHud';

export interface VideoStudioCardProps {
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

const SRC_CV_W = 480;
const SRC_CV_H = 270;

const PHOSPHOR_4: ReadonlyArray<readonly [number, number, number]> = [
  [0x06, 0x0e, 0x0c],
  [0x14, 0x60, 0x4e],
  [0x2c, 0xb8, 0x94],
  [0x60, 0xff, 0xd6],
];
const PHOSPHOR_4_U32 = new Uint32Array([
  0xff0c0e06, // L0
  0xff4e6014, // L1
  0xff94b82c, // L2
  0xffd6ff60, // L3
]);

function fmtTime(sec: number): string {
  const safe = Number.isFinite(sec) && sec > 0 ? sec : 0;
  const m = Math.floor(safe / 60);
  const s = safe - m * 60;
  return `${String(m).padStart(2, '0')}:${s.toFixed(1).padStart(4, '0')}`;
}

export function VideoWorkbench({ status, mode, wifiHost, onUploadFile }: VideoStudioCardProps) {
  const wifiReady = mode === 'wifi' && Boolean(wifiHost.trim());

  const [open, setOpen] = useState(false);
  const [videoFile, setVideoFile] = useState<File | null>(null);
  const [baseName, setBaseName] = useState('custom');
  const [videoDur, setVideoDur] = useState(0);
  const [videoSize, setVideoSize] = useState<{ w: number; h: number }>({ w: 0, h: 0 });
  const [previewPlaying, setPreviewPlaying] = useState(false);
  const [previewTime, setPreviewTime] = useState(0);

  // Template + zoom/pan framing
  const [tplId, setTplId] = useState<VfdvTemplateId>(3);
  const [zoom, setZoom] = useState(1.0);
  const [pan, setPan] = useState<{ x: number; y: number }>({ x: 0, y: 0 });
  const [overshoot, setOvershoot] = useState(false);

  // Encoding options
  const [videoMode, setVideoMode] = useState<VfdvVideoMode>('gray4');
  const [gray4Mode, setGray4Mode] = useState<Gray4Mode>('gray4_bayer');
  const [monoDither, setMonoDither] = useState<MonoDitherMode>('bayer4');
  const [invert, setInvert] = useState(false);
  const [vBright, setVBright] = useState(0);
  const [vContrast, setVContrast] = useState(1.1);
  const [vGamma, setVGamma] = useState(1.6);
  const [vThresh, setVThresh] = useState(128);
  const [vFps, setVFps] = useState(15);
  const [vStartSec, setVStartSec] = useState(0);
  const [vDurSec, setVDurSec] = useState(15);

  // Encode & encoded playback state
  const [encoding, setEncoding] = useState(false);
  const [encPct, setEncPct] = useState(0);
  const [statMsg, setStatMsg] = useState('请选择任意 MP4 / WEBM / MOV 视频，滚轮缩放并拖拽构图。');
  const [outVfdv, setOutVfdv] = useState<{ name: string; bytes: Uint8Array; frames: number; isGray4: boolean } | null>(null);
  const [playingEncoded, setPlayingEncoded] = useState(false);

  // Persistent DOM & animation refs
  const vidRef = useRef<HTMLVideoElement | null>(null);
  const urlRef = useRef<string | null>(null);
  const srcCvRef = useRef<HTMLCanvasElement | null>(null);
  const prvCvRef = useRef<HTMLCanvasElement | null>(null);
  const workCvRef = useRef<HTMLCanvasElement | null>(null);
  const prvImgRef = useRef<{ img: ImageData; u32: Uint32Array } | null>(null);
  const rafRef = useRef<number | null>(null);
  const dragRef = useRef<{ sx: number; sy: number; px: number; py: number; scX: number; scY: number } | null>(null);
  const snapAnimRef = useRef<{ sx: number; sy: number; tx: number; ty: number; t0: number; dur: number } | null>(null);
  const cancelEncRef = useRef(false);
  const decodedClipRef = useRef<DecodedVfdvClip | null>(null);
  const encPlayStartRef = useRef(0);
  const lastDrawMsRef = useRef(0);
  const lastUiTimeRef = useRef(0);
  const autoPlayedRef = useRef(false);

  const paramsRef = useRef({
    tplId,
    zoom,
    pan,
    overshoot,
    videoMode,
    gray4Mode,
    monoDither,
    invert,
    vBright,
    vContrast,
    vGamma,
    vThresh,
    vFps,
    vStartSec,
    vDurSec,
    videoDur,
    encoding,
    playingEncoded,
  });
  paramsRef.current = {
    tplId,
    zoom,
    pan,
    overshoot,
    videoMode,
    gray4Mode,
    monoDither,
    invert,
    vBright,
    vContrast,
    vGamma,
    vThresh,
    vFps,
    vStartSec,
    vDurSec,
    videoDur,
    encoding,
    playingEncoded,
  };

  const stopRaf = useCallback(() => {
    if (rafRef.current !== null) {
      cancelAnimationFrame(rafRef.current);
      rafRef.current = null;
    }
  }, []);

  const stopSrcPlay = useCallback(() => {
    const vid = vidRef.current;
    if (vid && !vid.paused) vid.pause();
    setPreviewPlaying(false);
  }, []);

  const blitFbToPreview = useCallback((fb: Uint8Array, isGray4: boolean) => {
    const cvs = prvCvRef.current;
    if (!cvs) return;
    const ctx = cvs.getContext('2d');
    if (!ctx) return;
    if (!prvImgRef.current || prvImgRef.current.img.width !== VFDV_W || prvImgRef.current.img.height !== VFDV_H) {
      const img = ctx.createImageData(VFDV_W, VFDV_H);
      prvImgRef.current = { img, u32: new Uint32Array(img.data.buffer) };
    }
    blitFramebufferToU32(
      fb,
      prvImgRef.current.u32,
      PHOSPHOR_4_U32[3],
      PHOSPHOR_4_U32[0],
      isGray4,
      PHOSPHOR_4_U32,
    );
    ctx.putImageData(prvImgRef.current.img, 0, 0);
  }, []);

  /** Renders BOTH left viewfinder canvas and right 505nm template preview canvas. */
  const renderBoth = useCallback(
    (overrideCurTime?: number) => {
      const p = paramsRef.current;
      const srcCv = srcCvRef.current;
      const vid = vidRef.current;
      const tpl = getVfdvTemplate(p.tplId);
      const vf = computeViewfinderRect(SRC_CV_W, SRC_CV_H, tpl.stageW, tpl.stageH);

      // ---- 1) Left fixed-aspect color viewfinder ----
      if (srcCv) {
        const sctx = srcCv.getContext('2d');
        if (sctx) {
          sctx.fillStyle = '#060e0c';
          sctx.fillRect(0, 0, SRC_CV_W, SRC_CV_H);
          if (vid && vid.readyState >= 2 && vid.videoWidth > 0 && vid.videoHeight > 0) {
            const vw = vid.videoWidth;
            const vh = vid.videoHeight;
            const sc = Math.max(vf.w / vw, vf.h / vh) * Math.max(1.0, p.zoom);
            const dw = vw * sc;
            const dh = vh * sc;
            const dx = vf.x + (vf.w - dw) * 0.5 + p.pan.x;
            const dy = vf.y + (vf.h - dh) * 0.5 + p.pan.y;

            sctx.drawImage(vid, dx, dy, dw, dh);
            // Semi-transparent mask outside viewfinder
            sctx.fillStyle = 'rgba(4, 10, 9, 0.72)';
            sctx.fillRect(0, 0, SRC_CV_W, vf.y);
            sctx.fillRect(0, vf.y + vf.h, SRC_CV_W, SRC_CV_H - (vf.y + vf.h));
            sctx.fillRect(0, vf.y, vf.x, vf.h);
            sctx.fillRect(vf.x + vf.w, vf.y, SRC_CV_W - (vf.x + vf.w), vf.h);

            // Subtle rule-of-thirds crosshair inside viewfinder
            sctx.strokeStyle = 'rgba(96, 255, 214, 0.22)';
            sctx.lineWidth = 1;
            sctx.beginPath();
            sctx.moveTo(vf.x + vf.w / 3, vf.y);
            sctx.lineTo(vf.x + vf.w / 3, vf.y + vf.h);
            sctx.moveTo(vf.x + (vf.w * 2) / 3, vf.y);
            sctx.lineTo(vf.x + (vf.w * 2) / 3, vf.y + vf.h);
            sctx.moveTo(vf.x, vf.y + vf.h / 2);
            sctx.lineTo(vf.x + vf.w, vf.y + vf.h / 2);
            sctx.stroke();
          } else {
            sctx.fillStyle = '#5f7f78';
            sctx.font = '12px ui-monospace, monospace';
            sctx.textAlign = 'center';
            sctx.fillText('选择视频后在此滚轮缩放 · 拖拽构图', SRC_CV_W / 2, SRC_CV_H / 2);
          }
          // Viewfinder glowing frame (amber when dragged past edge)
          sctx.strokeStyle = p.overshoot ? '#f5b041' : '#38e8b8';
          sctx.lineWidth = 2;
          sctx.strokeRect(vf.x + 0.5, vf.y + 0.5, vf.w - 1, vf.h - 1);
          sctx.fillStyle = p.overshoot ? '#f5b041' : '#60ffd6';
          sctx.font = '10px ui-monospace, monospace';
          sctx.textAlign = 'left';
          sctx.fillText(`${tpl.stageW}×${tpl.stageH}  ${p.zoom.toFixed(2)}x`, vf.x + 4, Math.max(11, vf.y - 4));
        }
      }

      // ---- 2) Right 505nm VFD template preview (live source frame) ----
      if (p.playingEncoded || !vid || vid.readyState < 2 || vid.videoWidth <= 0) return;

      let work = workCvRef.current;
      if (!work) {
        work = document.createElement('canvas');
        work.width = VFDV_W;
        work.height = VFDV_H;
        workCvRef.current = work;
      }
      const wctx = work.getContext('2d', { willReadFrequently: true });
      if (!wctx) return;

      const srcRect = computeZoomPanSourceRect(
        vid.videoWidth,
        vid.videoHeight,
        vf.w,
        vf.h,
        p.zoom,
        p.pan.x,
        p.pan.y,
      );
      wctx.fillStyle = '#000';
      wctx.fillRect(0, 0, VFDV_W, VFDV_H);
      wctx.drawImage(
        vid,
        srcRect.x,
        srcRect.y,
        srcRect.w,
        srcRect.h,
        tpl.stageX,
        0,
        tpl.stageW,
        tpl.stageH,
      );
      const img = wctx.getImageData(0, 0, VFDV_W, VFDV_H);
      const isGray = p.videoMode === 'gray4';
      const fb = isGray
        ? rgbaToVfdGray4Band(img.data, p.gray4Mode, p.vBright, p.vContrast, p.vGamma, p.invert)
        : rgbaToVfdBand(img.data, p.monoDither, p.vBright, p.vContrast, p.vThresh, p.invert);

      const curS = overrideCurTime ?? vid.currentTime ?? 0;
      const totS = Math.max(1, p.videoDur || Math.ceil(curS));
      const fIdx = Math.floor(curS * p.vFps);
      const fTot = Math.max(1, Math.floor(totS * p.vFps));
      applyTemplateHudOverlay(fb, isGray, p.tplId, curS, totS, fIdx, fTot, p.vFps);
      blitFbToPreview(fb, isGray);
    },
    [blitFbToPreview],
  );

  // Unmount cleanup
  useEffect(() => {
    return () => {
      stopRaf();
      const vid = vidRef.current;
      if (vid) {
        vid.pause();
        vid.removeAttribute('src');
        vid.load();
      }
      if (urlRef.current) {
        URL.revokeObjectURL(urlRef.current);
        urlRef.current = null;
      }
    };
  }, [stopRaf]);

  // Pause & reset loops when collapsed
  useEffect(() => {
    if (!open) {
      stopSrcPlay();
      setPlayingEncoded(false);
    } else {
      renderBoth();
    }
  }, [open, stopSrcPlay, renderBoth]);

  // Immediate repaint whenever any slider / template / mode changes
  useEffect(() => {
    if (open && !playingEncoded) renderBoth();
  }, [
    open,
    playingEncoded,
    tplId,
    zoom,
    pan,
    overshoot,
    videoMode,
    gray4Mode,
    monoDither,
    invert,
    vBright,
    vContrast,
    vGamma,
    vThresh,
    vFps,
    renderBoth,
  ]);

  // Unified rAF loop for: (1) elastic snapback, (2) live source playback, (3) encoded .vfdv playback
  const needsLoop = open && (previewPlaying || playingEncoded || overshoot || snapAnimRef.current !== null);
  useEffect(() => {
    if (!needsLoop && snapAnimRef.current === null) {
      stopRaf();
      return;
    }
    lastDrawMsRef.current = 0;
    lastUiTimeRef.current = 0;
    const tick = (now: number) => {
      let keepGoing = false;

      // 1) 170ms elastic ease-out snapback when released outside pan limits
      const anim = snapAnimRef.current;
      if (anim) {
        const t = Math.min(1, (now - anim.t0) / anim.dur);
        const ease = 1 - Math.pow(1 - t, 3);
        const nx = anim.sx + (anim.tx - anim.sx) * ease;
        const ny = anim.sy + (anim.ty - anim.sy) * ease;
        paramsRef.current.pan = { x: nx, y: ny };
        setPan({ x: nx, y: ny });
        if (t >= 1) {
          snapAnimRef.current = null;
          setOvershoot(false);
        } else {
          keepGoing = true;
        }
        renderBoth();
      }

      // 2) Encoded .vfdv playback preview (true decoded v1/v2 frame stream!)
      if (paramsRef.current.playingEncoded && decodedClipRef.current) {
        const clip = decodedClipRef.current;
        const fps = clip.fpsNum / Math.max(1, clip.fpsDen);
        const elapsed = (now - encPlayStartRef.current) / 1000;
        const idx = Math.floor(elapsed * fps) % clip.frames.length;
        if (now - lastDrawMsRef.current >= 1000 / Math.max(1, fps) - 2) {
          lastDrawMsRef.current = now;
          const fb = new Uint8Array(clip.frames[idx]);
          applyTemplateHudOverlay(
            fb,
            clip.isGray4,
            clip.templateId,
            idx / fps,
            clip.durationMs / 1000,
            idx,
            clip.frameCount,
            Math.round(fps),
          );
          blitFbToPreview(fb, clip.isGray4);
        }
        keepGoing = true;
      } else {
        // 3) Live source video playback throttled to selected vFps
        const vid = vidRef.current;
        if (vid && !vid.paused) {
          const interval = 1000 / Math.max(1, paramsRef.current.vFps);
          if (now - lastDrawMsRef.current >= interval) {
            lastDrawMsRef.current = now;
            renderBoth(vid.currentTime || 0);
          }
          if (now - lastUiTimeRef.current >= 90) {
            lastUiTimeRef.current = now;
            setPreviewTime(vid.currentTime || 0);
          }
          keepGoing = true;
        }
      }

      if (keepGoing || snapAnimRef.current !== null) {
        rafRef.current = requestAnimationFrame(tick);
      } else {
        rafRef.current = null;
      }
    };
    rafRef.current = requestAnimationFrame(tick);
    return stopRaf;
  }, [needsLoop, open, renderBoth, blitFbToPreview, stopRaf]);

  const clampPan = useCallback(
    (animate: boolean, nextZoom?: number, rawPan?: { x: number; y: number }) => {
      const vid = vidRef.current;
      const z = nextZoom ?? paramsRef.current.zoom;
      const pCur = rawPan ?? paramsRef.current.pan;
      if (!vid || vid.videoWidth <= 0) {
        setPan({ x: 0, y: 0 });
        setOvershoot(false);
        return;
      }
      const tpl = getVfdvTemplate(paramsRef.current.tplId);
      const vf = computeViewfinderRect(SRC_CV_W, SRC_CV_H, tpl.stageW, tpl.stageH);
      const lim = computePanLimits(vid.videoWidth, vid.videoHeight, vf.w, vf.h, z);
      const tx = Math.max(-lim.maxX, Math.min(lim.maxX, pCur.x));
      const ty = Math.max(-lim.maxY, Math.min(lim.maxY, pCur.y));
      if (!animate || (Math.abs(tx - pCur.x) < 0.5 && Math.abs(ty - pCur.y) < 0.5)) {
        snapAnimRef.current = null;
        setPan({ x: tx, y: ty });
        setOvershoot(false);
        return;
      }
      snapAnimRef.current = { sx: pCur.x, sy: pCur.y, tx, ty, t0: performance.now(), dur: 170 };
      setOvershoot(true);
    },
    [],
  );

  // Wheel zoom listener (non-passive so page does not scroll!)
  useEffect(() => {
    const cv = srcCvRef.current;
    if (!cv || !open) return;
    const onWheel = (e: WheelEvent) => {
      if (!videoFile) return;
      e.preventDefault();
      e.stopPropagation();
      setPlayingEncoded(false);
      setZoom((prev) => {
        const next = Math.max(1.0, Math.min(5.0, prev * (e.deltaY < 0 ? 1.12 : 0.89)));
        clampPan(false, next);
        return next;
      });
    };
    cv.addEventListener('wheel', onWheel, { passive: false });
    return () => cv.removeEventListener('wheel', onWheel);
  }, [open, videoFile, clampPan]);

  const onSrcPointerDown = (e: React.PointerEvent<HTMLCanvasElement>) => {
    if (!videoFile) return;
    snapAnimRef.current = null;
    setPlayingEncoded(false);
    const cv = e.currentTarget;
    const r = cv.getBoundingClientRect();
    dragRef.current = {
      sx: e.clientX,
      sy: e.clientY,
      px: pan.x,
      py: pan.y,
      scX: SRC_CV_W / Math.max(1, r.width),
      scY: SRC_CV_H / Math.max(1, r.height),
    };
    cv.setPointerCapture?.(e.pointerId);
  };

  const onSrcPointerMove = (e: React.PointerEvent<HTMLCanvasElement>) => {
    const d = dragRef.current;
    const vid = vidRef.current;
    if (!d || !vid || vid.videoWidth <= 0) return;
    const rawX = d.px + (e.clientX - d.sx) * d.scX;
    const rawY = d.py + (e.clientY - d.sy) * d.scY;
    const tpl = getVfdvTemplate(tplId);
    const vf = computeViewfinderRect(SRC_CV_W, SRC_CV_H, tpl.stageW, tpl.stageH);
    const lim = computePanLimits(vid.videoWidth, vid.videoHeight, vf.w, vf.h, zoom);
    const bend = (v: number, m: number) =>
      v > m ? m + (v - m) * 0.28 : v < -m ? -m + (v + m) * 0.28 : v;
    setPan({ x: bend(rawX, lim.maxX), y: bend(rawY, lim.maxY) });
    setOvershoot(Math.abs(rawX) > lim.maxX + 0.5 || Math.abs(rawY) > lim.maxY + 0.5);
  };

  const onSrcPointerUp = () => {
    if (!dragRef.current) return;
    dragRef.current = null;
    if (overshoot) clampPan(true);
  };

  const selectFile = (file: File | null) => {
    stopSrcPlay();
    setPlayingEncoded(false);
    setOutVfdv(null);
    decodedClipRef.current = null;
    setVideoFile(file);
    setVideoDur(0);
    setPreviewTime(0);
    setVStartSec(0);
    setZoom(1.0);
    setPan({ x: 0, y: 0 });
    setOvershoot(false);
    autoPlayedRef.current = false;
    if (urlRef.current) {
      URL.revokeObjectURL(urlRef.current);
      urlRef.current = null;
    }
    const vid = vidRef.current;
    if (!file || !vid) {
      if (vid) {
        vid.removeAttribute('src');
        vid.load();
      }
      return;
    }
    setBaseName(file.name.replace(/\.[^.]+$/, '').replace(/[^a-zA-Z0-9_-]/g, '_').slice(0, 20) || 'clip');
    const u = URL.createObjectURL(file);
    urlRef.current = u;
    vid.src = u;
    vid.currentTime = 0;
    vid.load();
  };

  const resetFraming = () => {
    setZoom(1.0);
    setPan({ x: 0, y: 0 });
    setOvershoot(false);
    snapAnimRef.current = null;
  };

  const selectTemplate = (id: VfdvTemplateId) => {
    setTplId(id);
    setPan({ x: 0, y: 0 });
    setOvershoot(false);
    snapAnimRef.current = null;
    setPlayingEncoded(false);
  };

  const toggleSrcPlay = async () => {
    const vid = vidRef.current;
    if (!vid || !videoFile || encoding) return;
    setPlayingEncoded(false);
    if (previewPlaying || !vid.paused) {
      stopSrcPlay();
      setPreviewTime(vid.currentTime || 0);
      return;
    }
    try {
      await vid.play();
      setPreviewPlaying(true);
    } catch (err) {
      toast.error(`无法播放预览：${err instanceof Error ? err.message : String(err)}`);
    }
  };

  const scrub = (t: number) => {
    const vid = vidRef.current;
    if (!vid || !videoFile) return;
    setPlayingEncoded(false);
    const clamped = Math.max(0, Math.min(videoDur || t, t));
    vid.currentTime = clamped;
    setPreviewTime(clamped);
  };

  const markStart = () => {
    const maxS = Math.max(0, videoDur - 0.5);
    const next = Number(Math.max(0, Math.min(maxS, previewTime)).toFixed(1));
    setVStartSec(next);
    setStatMsg(`起始时间已设为 ${fmtTime(next)}`);
  };

  const setFullDuration = () => {
    if (videoDur <= 0) return;
    const rem = Math.max(1, Math.min(120, Math.ceil(videoDur - vStartSec)));
    setVDurSec(rem);
    setStatMsg(`时长已设为 ${rem}s（上限 120s）`);
  };

  const toggleEncodedPlay = () => {
    if (!outVfdv) return;
    if (playingEncoded) {
      setPlayingEncoded(false);
      renderBoth();
      return;
    }
    stopSrcPlay();
    try {
      if (!decodedClipRef.current) {
        decodedClipRef.current = decodeVfdvFile(outVfdv.bytes);
      }
      encPlayStartRef.current = performance.now();
      setPlayingEncoded(true);
      setStatMsg(`正在试播已压成片：${outVfdv.name} (${decodedClipRef.current.frameCount} 帧)`);
    } catch (err) {
      toast.error(`解码预览失败：${err instanceof Error ? err.message : String(err)}`);
    }
  };

  const runEncode = async (uploadAfter: boolean) => {
    if (!videoFile || encoding) return;
    stopSrcPlay();
    setPlayingEncoded(false);
    setEncoding(true);
    setEncPct(0);
    cancelEncRef.current = false;
    decodedClipRef.current = null;
    const p = paramsRef.current;
    try {
      const result = await transcodeVideoToVfdv(
        videoFile,
        {
          srcViewW: SRC_CV_W,
          srcViewH: SRC_CV_H,
          tplId: p.tplId,
          zoom: p.zoom,
          pan: p.pan,
          videoMode: p.videoMode,
          gray4Mode: p.gray4Mode,
          monoDither: p.monoDither,
          invert: p.invert,
          vBright: p.vBright,
          vContrast: p.vContrast,
          vGamma: p.vGamma,
          vThresh: p.vThresh,
          vFps: p.vFps,
          vStartSec: p.vStartSec,
          vDurSec: p.vDurSec,
        },
        {
          isCancelled: () => cancelEncRef.current,
          onProgress: (frameIdx, totalFrames, pct, previewFb, isGray) => {
            blitFbToPreview(previewFb, isGray);
            setEncPct(pct);
            setStatMsg(`压缩中 ${frameIdx}/${totalFrames} 帧 (${pct}%)`);
          },
        },
      );
      if (!result) {
        setStatMsg('已停止压缩');
        toast.info('已停止视频压缩');
        return;
      }
      const outName = `${baseName}${result.isGray4 ? '_g4' : ''}.vfdv`;
      setOutVfdv({ name: outName, bytes: result.bytes, frames: result.frames, isGray4: result.isGray4 });
      decodedClipRef.current = null;
      setStatMsg(`完成：${outName} · ${result.isGray4 ? 'VFDV v2 4G' : 'VFDV v1 1B'} · ${result.frames} 帧 · ${fmtSize(result.bytes.length)}`);
      toast.success(`压缩完成：${outName} (${fmtSize(result.bytes.length)})`);

      if (uploadAfter) {
        const f = new File([result.bytes.slice().buffer as ArrayBuffer], outName, { type: 'application/octet-stream' });
        const reply = await onUploadFile('/api/upload', f, 'video', setEncPct);
        toast.success(`已直传 ${outName} (${reply.slice(0, 40)})`);
      }
    } catch (err) {
      const msg = err instanceof Error ? err.message : String(err);
      setStatMsg(`失败：${msg}`);
      toast.error(`转码失败：${msg}`);
    } finally {
      setEncoding(false);
    }
  };

  const downloadEncoded = () => {
    if (!outVfdv) return;
    const blob = new Blob([outVfdv.bytes.slice().buffer as ArrayBuffer], { type: 'application/octet-stream' });
    const u = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = u;
    a.download = outVfdv.name;
    a.click();
    URL.revokeObjectURL(u);
  };

  return (
    <section className="studio-card overflow-hidden p-0">
      <button
        type="button"
        onClick={() => setOpen((v) => !v)}
        className="flex w-full cursor-pointer items-center justify-between p-5 text-left transition hover:bg-[var(--surface-alt)]"
      >
        <div className="flex items-center gap-2">
          <Film className="h-4 w-4 text-[var(--teal)]" />
          <h2 className="text-sm font-semibold">
            复古视频转码工作台 &amp; 机内片库（5 模板 · 滚轮缩放取景器 · 75Hz 四级灰度 VFDV v2）
          </h2>
        </div>
        {open ? <ChevronUp className="h-4 w-4 text-[var(--text-muted)]" /> : <ChevronDown className="h-4 w-4 text-[var(--text-muted)]" />}
      </button>

      {open && (
        <div className="space-y-4 border-t border-[var(--border)] p-5 pt-4 text-xs">
          {/* Persistent DOM-visible (1x1px near-transparent) video element so WebView2 never suspends decode! */}
          <video
            ref={vidRef}
            muted
            playsInline
            loop
            preload="auto"
            style={{
              position: 'fixed',
              width: 1,
              height: 1,
              opacity: 0.001,
              pointerEvents: 'none',
              left: -10,
              top: -10,
            }}
            onLoadedMetadata={(e) => {
              const v = e.currentTarget;
              const dur = Number.isFinite(v.duration) ? v.duration : 0;
              setVideoDur(dur);
              setVideoSize({ w: v.videoWidth || 0, h: v.videoHeight || 0 });
              const initT = dur > 0 ? Math.min(dur * 0.15, 2, Math.max(0, dur - 0.1)) : 0;
              setVStartSec(0);
              if (dur > 0) setVDurSec(Math.max(1, Math.min(30, Math.ceil(dur))));
              setStatMsg(`已加载 (${v.videoWidth}×${v.videoHeight}, ${dur.toFixed(1)}s) — 自动循环预览中`);
              v.currentTime = initT;
            }}
            onLoadedData={(e) => {
              const v = e.currentTarget;
              renderBoth(v.currentTime || 0);
              if (!autoPlayedRef.current && videoFile && !encoding) {
                autoPlayedRef.current = true;
                void v.play().catch(() => {
                  // autoplay fallback: user can click play manually
                });
              }
            }}
            onPlay={() => {
              setPreviewPlaying(true);
            }}
            onPause={() => {
              setPreviewPlaying(false);
            }}
            onTimeUpdate={(e) => {
              if (!encoding && !playingEncoded) {
                setPreviewTime(e.currentTarget.currentTime || 0);
              }
            }}
            onSeeked={(e) => {
              setPreviewTime(e.currentTarget.currentTime || 0);
              renderBoth(e.currentTarget.currentTime || 0);
            }}
          />

          {/* Row 1: File picker + Reset framing only (player bar lives right under left video!) */}
          <div className="flex flex-wrap items-center gap-2">
            <label className="studio-btn cursor-pointer text-xs">
              <Film className="h-3.5 w-3.5" />
              {videoFile ? `${videoFile.name} (${videoSize.w}×${videoSize.h})` : '选择 .mp4 / .webm / .mov 视频'}
              <input
                type="file"
                accept="video/*"
                className="hidden"
                onChange={(e) => {
                  selectFile(e.target.files?.[0] ?? null);
                  e.target.value = '';
                }}
              />
            </label>
            <button type="button" onClick={resetFraming} disabled={!videoFile} className="studio-btn px-2.5 py-1 text-xs">
              <Crosshair className="h-3.5 w-3.5" /> 居中复原
            </button>
          </div>

          {/* 5 Retro Templates */}
          <div className="grid grid-cols-2 gap-2 sm:grid-cols-3 lg:grid-cols-5">
            {VFDV_TEMPLATES.map((t) => (
              <button
                key={t.id}
                type="button"
                onClick={() => selectTemplate(t.id)}
                className={`cursor-pointer rounded-lg border px-2.5 py-2 text-left transition ${
                  tplId === t.id
                    ? 'border-[var(--teal)] bg-[var(--teal)]/15 text-[var(--text)]'
                    : 'border-[var(--border)] bg-[var(--surface-alt)] text-[var(--text-muted)] hover:border-[var(--border-strong)]'
                }`}
              >
                <div className="text-[11px] font-semibold leading-tight">{t.name}</div>
                <div className="mt-0.5 text-[10px] opacity-80">{t.desc}</div>
              </button>
            ))}
          </div>

          {/* Dual Canvas Workbench */}
          <div className="grid grid-cols-1 gap-4 lg:grid-cols-[1.12fr_1fr]">
            {/* Left: Fixed-Aspect Zoom/Pan Viewfinder */}
            <div className="space-y-2.5 rounded-xl border border-[var(--border)] bg-[var(--surface-alt)]/50 p-3">
              <div className="flex flex-wrap items-center justify-between gap-2 text-[11px] text-[var(--text-muted)]">
                <span>固定比例取景框（画布内滚轮缩放 · 拖拽构图 · 双击播/停）</span>
                <div className="flex items-center gap-1">
                  <button
                    type="button"
                    disabled={!videoFile || zoom <= 1.001}
                    onClick={() => {
                      setZoom((prev) => {
                        const next = Math.max(1.0, Number((prev - 0.25).toFixed(2)));
                        clampPan(false, next);
                        return next;
                      });
                    }}
                    className="studio-btn px-1.5 py-0.5 font-mono text-[11px] leading-none"
                    title="缩小取景"
                  >
                    -
                  </button>
                  <span className="w-11 text-center font-mono text-[11px] text-[var(--teal)]">{zoom.toFixed(2)}x</span>
                  <button
                    type="button"
                    disabled={!videoFile || zoom >= 4.999}
                    onClick={() => {
                      setZoom((prev) => {
                        const next = Math.min(5.0, Number((prev + 0.25).toFixed(2)));
                        clampPan(false, next);
                        return next;
                      });
                    }}
                    className="studio-btn px-1.5 py-0.5 font-mono text-[11px] leading-none"
                    title="放大取景"
                  >
                    +
                  </button>
                </div>
              </div>
              <div
                className="overflow-hidden overscroll-none rounded-lg border border-[var(--border)] bg-[#060e0c]"
                style={{ overscrollBehavior: 'contain' }}
              >
                <canvas
                  ref={srcCvRef}
                  width={SRC_CV_W}
                  height={SRC_CV_H}
                  onPointerDown={onSrcPointerDown}
                  onPointerMove={onSrcPointerMove}
                  onPointerUp={onSrcPointerUp}
                  onPointerCancel={onSrcPointerUp}
                  onDoubleClick={() => void toggleSrcPlay()}
                  className="block w-full cursor-grab touch-none overscroll-none active:cursor-grabbing"
                />
              </div>

              {/* Standard Video Player Progress Bar (ONLY long bar directly beneath video!) */}
              <div className="flex flex-wrap items-center gap-2 rounded-lg border border-[var(--border)] bg-[var(--surface)]/80 px-2.5 py-1.5">
                <button
                  type="button"
                  onClick={() => void toggleSrcPlay()}
                  disabled={!videoFile || encoding}
                  className="studio-btn px-2 py-1 text-[11px]"
                  title={previewPlaying ? '暂停预览' : '播放预览'}
                >
                  {previewPlaying ? <Pause className="h-3.5 w-3.5" /> : <Play className="h-3.5 w-3.5" />}
                </button>
                <input
                  type="range"
                  min={0}
                  max={videoDur > 0 ? videoDur : 1}
                  step={0.1}
                  value={videoDur > 0 ? Math.min(previewTime, videoDur) : 0}
                  disabled={!videoFile || videoDur <= 0}
                  onChange={(e) => scrub(Number(e.target.value))}
                  className="min-w-[120px] flex-1 accent-[var(--teal)]"
                />
                <span className="font-mono text-[11px] text-[var(--text-muted)]">
                  {fmtTime(previewTime)}/{fmtTime(videoDur)}
                </span>
                <button
                  type="button"
                  onClick={markStart}
                  disabled={!videoFile || videoDur <= 0}
                  className="studio-btn px-2 py-1 text-[11px]"
                >
                  <Flag className="h-3 w-3" /> 设为起点
                </button>
              </div>

              <div className="flex flex-wrap items-center gap-2">
                <button
                  type="button"
                  onClick={() => setVideoMode('gray4')}
                  className={`studio-btn px-2.5 py-1 text-[11px] ${videoMode === 'gray4' ? 'studio-btn-primary' : ''}`}
                >
                  4 级灰度 (VFDV v2)
                </button>
                <button
                  type="button"
                  onClick={() => setVideoMode('mono1')}
                  className={`studio-btn px-2.5 py-1 text-[11px] ${videoMode === 'mono1' ? 'studio-btn-primary' : ''}`}
                >
                  1-bit 黑白 (VFDV v1)
                </button>
                {videoMode === 'gray4' ? (
                  <select value={gray4Mode} onChange={(e) => setGray4Mode(e.target.value as Gray4Mode)} className="studio-input py-1 text-[11px]">
                    <option value="gray4_bayer">Bayer 4×4 有序抖动</option>
                    <option value="gray4_clean">4 级平滑直量化</option>
                  </select>
                ) : (
                  <select value={monoDither} onChange={(e) => setMonoDither(e.target.value as MonoDitherMode)} className="studio-input py-1 text-[11px]">
                    <option value="bayer4">Bayer 4×4 抖动</option>
                    <option value="otsu">Otsu 自适应（剪影首推）</option>
                    <option value="floyd">Floyd 误差扩散</option>
                    <option value="threshold">固定阈值</option>
                  </select>
                )}
                <select value={vFps} onChange={(e) => setVFps(Number(e.target.value))} className="studio-input py-1 font-mono text-[11px]">
                  <option value={10}>10 FPS</option>
                  <option value={15}>15 FPS</option>
                  <option value={24}>24 FPS</option>
                  <option value={30}>30 FPS</option>
                </select>
                <label className="flex cursor-pointer items-center gap-1 text-[11px]">
                  <input type="checkbox" checked={invert} onChange={(e) => setInvert(e.target.checked)} className="accent-[var(--teal)]" />
                  反色
                </label>
              </div>

              <div className="grid grid-cols-3 gap-2">
                <label>
                  <span className="text-[10px] text-[var(--text-muted)]">亮度 {vBright}</span>
                  <input type="range" min={-80} max={80} value={vBright} onChange={(e) => setVBright(Number(e.target.value))} className="mt-0.5 w-full accent-[var(--accent)]" />
                </label>
                <label>
                  <span className="text-[10px] text-[var(--text-muted)]">对比度 {vContrast.toFixed(1)}</span>
                  <input type="range" min={0.4} max={2.2} step={0.1} value={vContrast} onChange={(e) => setVContrast(Number(e.target.value))} className="mt-0.5 w-full accent-[var(--accent)]" />
                </label>
                {videoMode === 'gray4' ? (
                  <label>
                    <span className="text-[10px] text-[var(--text-muted)]">Gamma {vGamma.toFixed(1)}</span>
                    <input type="range" min={1.0} max={2.4} step={0.1} value={vGamma} onChange={(e) => setVGamma(Number(e.target.value))} className="mt-0.5 w-full accent-[var(--accent)]" />
                  </label>
                ) : (
                  <label>
                    <span className="text-[10px] text-[var(--text-muted)]">阈值 {vThresh}</span>
                    <input type="range" min={25} max={230} value={vThresh} onChange={(e) => setVThresh(Number(e.target.value))} className="mt-0.5 w-full accent-[var(--accent)]" />
                  </label>
                )}
              </div>
            </div>

            {/* Right: 505nm VFD Real-Time Template Preview & Export */}
            <div className="space-y-3 rounded-xl border border-[var(--border)] bg-[var(--surface-alt)]/50 p-3">
              <div className="flex items-center justify-between text-[11px] text-[var(--text-muted)]">
                <span>实时 505nm 实屏模板预览（253×63）</span>
                {videoMode === 'gray4' && (
                  <span className="flex items-center gap-1">
                    {PHOSPHOR_4.map((rgb, i) => (
                      <span
                        key={i}
                        className="inline-block h-2.5 w-3.5 rounded-sm border border-white/15"
                        style={{ backgroundColor: `rgb(${rgb[0]},${rgb[1]},${rgb[2]})` }}
                        title={`L${i}`}
                      />
                    ))}
                  </span>
                )}
              </div>

              <div className="rounded-lg border border-[var(--border)] bg-[#060e0c] p-2.5">
                <canvas
                  ref={prvCvRef}
                  width={VFDV_W}
                  height={VFDV_H}
                  className="mx-auto block w-full"
                  style={{ imageRendering: 'pixelated' }}
                />
              </div>

              <div className="flex flex-wrap items-center gap-2">
                <label className="flex items-center gap-1">
                  <span className="text-[var(--text-muted)]">起始</span>
                  <input
                    type="number"
                    min={0}
                    max={Math.max(0, Number((videoDur - 0.5).toFixed(1)))}
                    step={0.5}
                    value={vStartSec}
                    onChange={(e) => setVStartSec(Math.max(0, Number(e.target.value) || 0))}
                    className="studio-input w-16 py-1 font-mono text-xs"
                  />
                  <span className="text-[var(--text-muted)]">s</span>
                </label>
                <label className="flex items-center gap-1">
                  <span className="text-[var(--text-muted)]">时长</span>
                  <input
                    type="number"
                    min={1}
                    max={120}
                    value={vDurSec}
                    onChange={(e) => setVDurSec(Math.max(1, Math.min(120, Number(e.target.value) || 15)))}
                    className="studio-input w-16 py-1 font-mono text-xs"
                  />
                  <span className="text-[var(--text-muted)]">s</span>
                </label>
                <button type="button" onClick={setFullDuration} disabled={!videoFile || videoDur <= 0} className="studio-btn px-2 py-1 text-[11px]">
                  全片
                </button>
              </div>

              <div className="flex flex-wrap items-center gap-2">
                <button type="button" disabled={!videoFile || encoding} onClick={() => void runEncode(false)} className="studio-btn studio-btn-primary text-xs">
                  {encoding ? <Loader2 className="h-3.5 w-3.5 animate-spin" /> : <Download className="h-3.5 w-3.5" />}
                  {encoding ? `压缩中 ${encPct}%` : '压缩并导出 .vfdv'}
                </button>
                <button type="button" disabled={!videoFile || encoding || !wifiReady} onClick={() => void runEncode(true)} className="studio-btn text-xs">
                  <UploadCloud className="h-3.5 w-3.5" /> 压缩并直传设备
                </button>
                {encoding && (
                  <button type="button" onClick={() => { cancelEncRef.current = true; }} className="studio-btn border-[var(--danger)]/60 text-[var(--danger)] text-xs">
                    <Square className="h-3 w-3" /> 停止压缩
                  </button>
                )}
              </div>

              {outVfdv && (
                <div className="flex flex-wrap items-center gap-2">
                  <button type="button" onClick={toggleEncodedPlay} className={`studio-btn px-2.5 py-1 text-[11px] ${playingEncoded ? 'studio-btn-primary' : ''}`}>
                    {playingEncoded ? <Pause className="h-3 w-3" /> : <Play className="h-3 w-3" />}
                    {playingEncoded ? '停止试播' : '试播已压成片'}
                  </button>
                  <button type="button" onClick={downloadEncoded} className="studio-btn px-2.5 py-1 text-[11px]">
                    <Download className="h-3 w-3" /> 再次下载 {outVfdv.name}
                  </button>
                </div>
              )}

              {(encoding || encPct > 0) && (
                <div className="h-1.5 overflow-hidden rounded-full bg-[var(--surface)]">
                  <div className="h-full bg-[var(--teal)] transition-all" style={{ width: `${encPct}%` }} />
                </div>
              )}

              <div className="rounded-md border border-[var(--border)] bg-[var(--surface)] px-2.5 py-1.5 font-mono text-[11px] text-[var(--teal)]">
                {statMsg}
              </div>
            </div>
          </div>

          <DeviceClipLibrary status={status} mode={mode} wifiHost={wifiHost} />
        </div>
      )}
    </section>
  );
}
