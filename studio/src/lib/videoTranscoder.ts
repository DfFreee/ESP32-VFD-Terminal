import {
  VFDV_H,
  VFDV_W,
  computeViewfinderRect,
  computeZoomPanSourceRect,
  encodeVfdvFile,
  encodeVfdvV2File,
  getVfdvTemplate,
  rgbaToVfdBand,
  rgbaToVfdGray4Band,
  type Gray4Mode,
  type MonoDitherMode,
  type VfdvTemplateId,
  type VfdvVideoMode,
} from './vfdvEncoder';
import { applyTemplateHudOverlay } from './vfdvHud';

export interface VideoTranscodeParams {
  srcViewW: number;
  srcViewH: number;
  tplId: VfdvTemplateId;
  zoom: number;
  pan: { x: number; y: number };
  videoMode: VfdvVideoMode;
  gray4Mode: Gray4Mode;
  monoDither: MonoDitherMode;
  invert: boolean;
  vBright: number;
  vContrast: number;
  vGamma: number;
  vThresh: number;
  vFps: number;
  vStartSec: number;
  vDurSec: number;
}

export interface VideoTranscodeResult {
  bytes: Uint8Array;
  frames: number;
  isGray4: boolean;
}

export interface VideoTranscodeCallbacks {
  isCancelled: () => boolean;
  onProgress: (frameIdx: number, totalFrames: number, pct: number, previewFb: Uint8Array, isGray: boolean) => void;
}

/**
 * Pure offscreen <video> seek-and-encode pipeline producing VFDV v1 (1-bit) or v2 (2-bit 4-gray) binaries.
 */
export async function transcodeVideoToVfdv(
  file: File,
  params: VideoTranscodeParams,
  cbs: VideoTranscodeCallbacks,
): Promise<VideoTranscodeResult | null> {
  const tpl = getVfdvTemplate(params.tplId);
  const vf = computeViewfinderRect(params.srcViewW, params.srcViewH, tpl.stageW, tpl.stageH);
  const isGray = params.videoMode === 'gray4';
  const url = URL.createObjectURL(file);
  try {
    const vid = document.createElement('video');
    vid.src = url;
    vid.muted = true;
    vid.playsInline = true;
    await new Promise<void>((res, rej) => {
      vid.onloadedmetadata = () => res();
      vid.onerror = () => rej(new Error('无法解码视频文件'));
    });

    const rawDur = Number.isFinite(vid.duration) && vid.duration > 0 ? vid.duration : params.vDurSec;
    const startS = Math.max(0, Math.min(params.vStartSec, Math.max(0, rawDur - 0.2)));
    const clipDur = Math.min(Math.max(1, Math.min(120, params.vDurSec)), Math.max(0.2, rawDur - startS));
    const totalFrames = Math.max(1, Math.floor(clipDur * params.vFps));

    const work = document.createElement('canvas');
    work.width = VFDV_W;
    work.height = VFDV_H;
    const wctx = work.getContext('2d', { willReadFrequently: true });
    if (!wctx) throw new Error('Canvas 不可用');

    const srcRect = computeZoomPanSourceRect(
      vid.videoWidth || VFDV_W,
      vid.videoHeight || VFDV_H,
      vf.w,
      vf.h,
      params.zoom,
      params.pan.x,
      params.pan.y,
    );

    const frames: Uint8Array[] = [];
    for (let i = 0; i < totalFrames; i++) {
      if (cbs.isCancelled()) return null;
      vid.currentTime = Math.min(Math.max(0, rawDur - 0.01), startS + i / params.vFps);
      await new Promise<void>((res) => {
        let done = false;
        const finish = () => {
          if (!done) {
            done = true;
            res();
          }
        };
        vid.onseeked = finish;
        window.setTimeout(finish, 400);
      });
      wctx.fillStyle = '#000';
      wctx.fillRect(0, 0, VFDV_W, VFDV_H);
      wctx.drawImage(vid, srcRect.x, srcRect.y, srcRect.w, srcRect.h, tpl.stageX, 0, tpl.stageW, tpl.stageH);
      const img = wctx.getImageData(0, 0, VFDV_W, VFDV_H);
      const fb = isGray
        ? rgbaToVfdGray4Band(img.data, params.gray4Mode, params.vBright, params.vContrast, params.vGamma, params.invert)
        : rgbaToVfdBand(img.data, params.monoDither, params.vBright, params.vContrast, params.vThresh, params.invert);
      frames.push(fb);
      if (i % 4 === 0 || i === totalFrames - 1) {
        const prv = new Uint8Array(fb);
        applyTemplateHudOverlay(prv, isGray, params.tplId, startS + i / params.vFps, rawDur, i, totalFrames, params.vFps);
        const pct = Math.round(((i + 1) * 100) / totalFrames);
        cbs.onProgress(i + 1, totalFrames, pct, prv, isGray);
      }
    }

    const bytes = isGray
      ? encodeVfdvV2File(frames, params.vFps, 30, params.tplId)
      : encodeVfdvFile(frames, params.vFps, 30, params.tplId);
    return { bytes, frames: frames.length, isGray4: isGray };
  } finally {
    URL.revokeObjectURL(url);
  }
}
