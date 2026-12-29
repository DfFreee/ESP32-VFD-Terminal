import { useEffect, useRef } from 'react';
import {
  VFD_FB2_BYTES,
  VFD_FB_BYTES,
  VFD_HEIGHT,
  VFD_WIDTH,
  blitFramebufferToU32,
} from '../transport/codec';
import type { VfdFramePacket } from '../transport/types';

export interface MirrorStats {
  fps: number;
  avgBytes: number;
  seq: number;
  lastFlags: number;
  lastDtMs: number;
  queued: number;
  hasFrame: boolean;
  isGray2?: boolean;
}

interface VfdMirrorCanvasProps {
  /** Ref-like callback subscription register function supplied by App. */
  latestPacketRef: React.MutableRefObject<VfdFramePacket | null>;
  frameVersionRef: React.MutableRefObject<number>;
  /** Light 4-frame smooth buffer (default false = 0-latency direct draw). */
  smoothBuffer: boolean;
  /** Increment to immediately flush any buffered frames (called on user keypress). */
  flushNonce: number;
  showGrid: boolean;
  onStats?: (stats: MirrorStats) => void;
}

// Little-endian ABGR packed 32-bit colors matching GP1247AI 505nm VFD phosphor.
const COL_ON = 0xffdeff62;  // #62FFDE
const COL_OFF = 0xff0a1006; // deep black glass tint
const SMOOTH_CAP = 4;

/**
 * High-speed GP1247AI 253×63 VFD phosphor canvas.
 * Uses preallocated Uint32Array + 8-row band unroll (zero per-frame GC).
 */
export function VfdMirrorCanvas({
  latestPacketRef,
  frameVersionRef,
  smoothBuffer,
  flushNonce,
  showGrid,
  onStats,
}: VfdMirrorCanvasProps) {
  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const smoothRef = useRef(smoothBuffer);
  const onStatsRef = useRef(onStats);
  const flushRef = useRef(flushNonce);
  const queueRef = useRef<Uint8Array[]>([]);
  const metaRef = useRef<Array<{ seq: number; dtMs: number; wireBytes: number; flags: number; isGray2: boolean }>>([]);
  const poolRef = useRef<Uint8Array[]>(
    Array.from({ length: SMOOTH_CAP + 1 }, () => new Uint8Array(VFD_FB2_BYTES)),
  );
  const poolIdxRef = useRef(0);

  smoothRef.current = smoothBuffer;
  onStatsRef.current = onStats;

  useEffect(() => {
    if (flushNonce !== flushRef.current) {
      flushRef.current = flushNonce;
      queueRef.current.length = 0;
      metaRef.current.length = 0;
    }
  }, [flushNonce]);

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    const ctx = canvas.getContext('2d', { alpha: false });
    if (!ctx) return;

    const img = ctx.createImageData(VFD_WIDTH, VFD_HEIGHT);
    const u32 = new Uint32Array(img.data.buffer);
    u32.fill(COL_OFF);
    ctx.putImageData(img, 0, 0);

    let lastSeenVer = -1;
    let rafId = 0;
    let lastDrawAt = 0;
    let winStart = performance.now();
    let winFrames = 0;
    let winBytes = 0;
    let currentFps = 0;
    let currentAvgBytes = 0;
    let lastSeq = 0;
    let lastFlags = 0;
    let lastDtMs = 0;
    let lastIsGray2 = false;
    let hasFrame = false;
    let lastStatsPush = 0;

    const drawFb = (fb: Uint8Array, isGray2: boolean) => {
      blitFramebufferToU32(fb, u32, COL_ON, COL_OFF, isGray2);
      ctx.putImageData(img, 0, 0);
    };

    const tick = (now: number) => {
      const ver = frameVersionRef.current;
      const pkt = latestPacketRef.current;

      if (pkt && ver !== lastSeenVer) {
        lastSeenVer = ver;
        hasFrame = true;
        winFrames++;
        winBytes += pkt.wireBytes;
        lastSeq = pkt.seq;
        lastFlags = pkt.flags;
        lastDtMs = pkt.dtMs;
        lastIsGray2 = Boolean(pkt.isGray2);

        if (smoothRef.current) {
          const slot = poolRef.current[poolIdxRef.current % poolRef.current.length];
          poolIdxRef.current++;
          const copyLen = lastIsGray2 ? VFD_FB2_BYTES : VFD_FB_BYTES;
          slot.set(pkt.framebuffer.subarray(0, copyLen), 0);
          if (queueRef.current.length >= SMOOTH_CAP) {
            queueRef.current.shift();
            metaRef.current.shift();
          }
          queueRef.current.push(slot);
          metaRef.current.push({
            seq: pkt.seq,
            dtMs: pkt.dtMs,
            wireBytes: pkt.wireBytes,
            flags: pkt.flags,
            isGray2: lastIsGray2,
          });
        } else {
          queueRef.current.length = 0;
          metaRef.current.length = 0;
          drawFb(pkt.framebuffer, lastIsGray2);
          lastDrawAt = now;
        }
      }

      if (smoothRef.current && queueRef.current.length > 0) {
        const due = queueRef.current.length >= SMOOTH_CAP || now - lastDrawAt >= 15;
        if (due) {
          const fb = queueRef.current.shift()!;
          const meta = metaRef.current.shift();
          if (meta) {
            lastSeq = meta.seq;
            lastDtMs = meta.dtMs;
            lastFlags = meta.flags;
            lastIsGray2 = meta.isGray2;
          }
          drawFb(fb, lastIsGray2);
          lastDrawAt = now;
        }
      }

      const elapsed = now - winStart;
      if (elapsed >= 500) {
        currentFps = (winFrames * 1000) / elapsed;
        currentAvgBytes = winFrames > 0 ? winBytes / winFrames : currentAvgBytes;
        winFrames = 0;
        winBytes = 0;
        winStart = now;
      }

      if (onStatsRef.current && now - lastStatsPush >= 500) {
        lastStatsPush = now;
        onStatsRef.current({
          fps: Number(currentFps.toFixed(1)),
          avgBytes: Math.round(currentAvgBytes),
          seq: lastSeq,
          lastFlags,
          lastDtMs,
          queued: queueRef.current.length,
          hasFrame,
          isGray2: lastIsGray2,
        });
      }

      rafId = window.requestAnimationFrame(tick);
    };

    rafId = window.requestAnimationFrame(tick);
    return () => window.cancelAnimationFrame(rafId);
  }, [frameVersionRef, latestPacketRef]);

  return (
    <div className="vfd-bezel p-2.5 sm:p-3.5">
      <canvas
        ref={canvasRef}
        width={VFD_WIDTH}
        height={VFD_HEIGHT}
        className="vfd-canvas"
      />
      {showGrid && <div className="vfd-grid-overlay" />}
    </div>
  );
}
