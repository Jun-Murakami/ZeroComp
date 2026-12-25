// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
import React, { useEffect, useLayoutEffect, useRef } from 'react';
import { Box, Typography } from '@mui/material';
import { juceBridge } from '../bridge/juce';
import { useJuceSliderValue } from '../hooks/useJuceParam';
import { CANVAS_LAYER_STYLE, canvasDpr, crisp, fitCanvas } from './hiDpiCanvas';

// ============================================================================
// WaveformView
// ============================================================================
//  Pro-C / Pro-L 風のオシロスコープ表示。
//  - 右端が now、左に向かって過去へ流れる（右→左スクロール、約 7 秒ぶん）。
//  - 位相はマージ済みの絶対値（|L|,|R| の max）。
//  - 縦軸は 0 dB (top) ... -60 dB (bottom) の非線形スケール（Threshold フェーダーと揃える）。
//    ZeroComp の THRESHOLD は -80..0 まで動けるが、視覚的に -60 より深い領域は殆ど使わないので
//    既定の表示レンジは -60 までに抑え、それ以下に行ったら画面底にクランプ（線だけ残す）。
//  - Threshold 値に応じて水平線を描き、per-sample gain（Compressor が適用した本当の値）の
//    slice 最小値から dB 換算した GR を、threshold 線から下方向に反転描画する。
//
// データは `waveformUpdate` イベント経由で slice 単位の配列を受け取り、
//  内部のリングバッファ（ref）に書き込む。React state は使わず、rAF で canvas を
//  直接描き直して再レンダーを回避する。
//
// キャンバスを 4 枚重ね、それぞれ変わったときだけ描き直す（下から順に）。
//  - base: 背景・dB グリッド。サイズ（と解像度）が変わったときだけ。
//  - wave: 波形エンベロープ・Threshold 超過部分のグレー・GR の赤。slice が届いたフレームと、
//    Threshold・サイズが変わったとき。勾配は描き直しのたびには作らず、エンベロープのパスは
//    1 度だけ作ってシアンとグレーの両方で塗る。表示中の slice がすべて平坦（無音・GR なし）の
//    まま変わらないときは描き直さない。
//  - labels: 右端内側の dB 目盛りラベル（影付き文字で重い）。サイズ（と解像度）が変わったときだけ。
//  - line: Threshold 水平線。Threshold・サイズが変わったときだけ。

const MIN_DB = -60;
const TARGET_DB_AT_MID = -24; // -24 dB を視覚中央に（Threshold フェーダーの目盛り中央に合わせる）
const LINEAR_AT_TARGET = (TARGET_DB_AT_MID - MIN_DB) / (0 - MIN_DB);
const VISUAL_EXPONENT = Math.log(0.5) / Math.log(Math.max(1e-6, LINEAR_AT_TARGET));

const dbToUnit = (db: number): number => {
  const clamped = Math.max(MIN_DB, Math.min(0, db));
  const linear = (clamped - MIN_DB) / (0 - MIN_DB);
  return Math.pow(linear, VISUAL_EXPONENT);
};
const dbToY = (db: number, h: number): number => h - dbToUnit(db) * h;

// リニア振幅 → dB（min クランプ）
const linToDb = (lin: number): number => {
  if (lin <= 1e-6) return MIN_DB;
  return 20 * Math.log10(lin);
};

// 描画ループで参照する定数は module-level に置いて毎フレームのアロケーションを避ける。
//  ZeroComp の Threshold フェーダー目盛り（0 / -6 / -12 / -24 / -40 / -60 / -80）のうち
//  表示レンジ（-60..0）に収まるものを採用。
const DB_GRID_LEVELS: readonly number[] = [-6, -12, -24, -40];
const DB_SCALE_MARKS: ReadonlyArray<readonly [number, string]> = [
  [  0,   '0'],
  [ -6,  '-6'],
  [-12, '-12'],
  [-24, '-24'],
  [-40, '-40'],
  [-60, '-60'],
];

// waveformUpdate の生データ型
interface WaveformUpdateData {
  sliceHz?: number;
  peaks?: number[];  // linear amplitude per slice
  grDb?: number[];   // gain reduction in dB per slice (>= 0)
}

interface WaveformViewProps {
  width: number;
  height: number;
  seconds?: number;           // 表示秒数（既定 7）
  sliceHz?: number;           // スライスレート（既定 200）
  isResizing?: boolean;       // ウィンドウリサイズ中は描画をスキップ（負荷軽減）
}

// 表示用リングバッファ（slice 単位）。
//  ピークは届いた時点で縦位置の比率（0..1、サイズに依らない）にしておき、毎フレームの
//  log10 / pow を省く（float32 に丸めたピークから計算するので、以前の描画と同じ値になる）。
interface WaveRing {
  peakUnit: Float64Array;
  grDb: Float32Array;
  writeIdx: number;
  /** 平坦でない slice の数。0 なら wave レイヤには何も見えない。 */
  active: number;
}

const createRing = (len: number): WaveRing => ({
  peakUnit: new Float64Array(len),
  grDb: new Float32Array(len),
  writeIdx: 0,
  active: 0,
});

// 平坦な slice: ピークが表示下限以下（画面底）で GR も無い。塗りの面積が無く何も見えない。
const isFlatSlice = (peakUnit: number, grDb: number): boolean => peakUnit === 0 && grDb <= 0.01;

/** slice を書き込む。描き直しが要るか（平坦なまま変わらないなら false）を返す。 */
const pushSlices = (ring: WaveRing, ps: readonly number[], gs: readonly number[], n: number): boolean => {
  const activeBefore = ring.active;
  const len = ring.peakUnit.length;
  let w = ring.writeIdx;
  for (let i = 0; i < n; ++i) {
    if (!isFlatSlice(ring.peakUnit[w], ring.grDb[w])) ring.active--;
    ring.peakUnit[w] = dbToUnit(linToDb(Math.fround(ps[i])));
    ring.grDb[w] = gs[i];
    if (!isFlatSlice(ring.peakUnit[w], ring.grDb[w])) ring.active++;
    w = (w + 1) % len;
  }
  ring.writeIdx = w;
  return activeBefore > 0 || ring.active > 0;
};

// 縦グラデーション（エンベロープ・グレー・GR で共通のプロファイル）
const FADE_STOPS: readonly number[] = [0.00, 0.35, 0.70, 0.92, 1.00];
const fadeGradient = (
  ctx: CanvasRenderingContext2D,
  y0: number,
  y1: number,
  rgb: string,
  alphas: readonly string[],
): CanvasGradient => {
  const g = ctx.createLinearGradient(0, y0, 0, y1);
  FADE_STOPS.forEach((stop, i) => g.addColorStop(stop, `rgba(${rgb},${alphas[i]})`));
  return g;
};
// 上端はテーマプライマリシアン α=1.0、上〜中段にかけて滑らかにフェードし、
//  下 10% 付近で一気に抜ける非線形カーブ。
//  中段もしっかりグラデーションが見える明るさを保ちつつ、底は暗く沈める。
const ENVELOPE_ALPHAS: readonly string[] = ['1.00', '0.85', '0.50', '0.10', '0.02'];
// GR も同じプロファイル: threshold 線直下は濃い赤、中段まで徐々に薄くなり、底で急抜け。
const GR_ALPHAS: readonly string[] = ['0.75', '0.60', '0.35', '0.07', '0.02'];

// ---- base: 背景 + dB グリッド ----
const drawBase = (ctx: CanvasRenderingContext2D, cssW: number, cssH: number, dpr: number) => {
  // 背景は不透明で全面を塗るので、前回の描画の消去は不要。
  ctx.fillStyle = '#1a1a1a';
  ctx.fillRect(0, 0, cssW, cssH);

  ctx.strokeStyle = 'rgba(255,255,255,0.08)';
  ctx.lineWidth = 1;
  for (const db of DB_GRID_LEVELS) {
    const y = crisp(dbToY(db, cssH), dpr);
    ctx.beginPath();
    ctx.moveTo(0, y);
    ctx.lineTo(cssW, y);
    ctx.stroke();
  }
};

// ---- labels: 右端内側 dB 目盛りラベル ----
const drawLabels = (ctx: CanvasRenderingContext2D, cssW: number, cssH: number) => {
  ctx.clearRect(0, 0, cssW, cssH);
  ctx.save();
  ctx.font = '9px sans-serif';
  ctx.textAlign = 'right';
  ctx.textBaseline = 'middle';
  ctx.lineJoin = 'round';
  ctx.lineWidth = 2.5;
  ctx.strokeStyle = 'rgba(37, 37, 37, 0.5)';
  ctx.fillStyle = 'rgba(255, 255, 255, 1)';
  ctx.shadowColor  = 'rgba(37, 37, 37, 0.75)';
  ctx.shadowBlur   = 3;
  ctx.shadowOffsetX = 0;
  ctx.shadowOffsetY = 1;
  for (const [db, label] of DB_SCALE_MARKS) {
    let y = dbToY(db, cssH);
    const padY = 6;
    y = Math.max(padY, Math.min(cssH - padY, y));
    ctx.strokeText(label, cssW - 3, y);
    const prevShadow = ctx.shadowColor;
    ctx.shadowColor = 'rgba(0, 0, 0, 0)';
    ctx.fillText(label, cssW - 3, y);
    ctx.shadowColor = prevShadow;
  }
  ctx.restore();
};

// ---- line: Threshold 水平線（dashed, white）----
//  threshold が MIN_DB 未満の場合は底に固定。
const drawThresholdLine = (ctx: CanvasRenderingContext2D, cssW: number, cssH: number, dpr: number, threshold: number) => {
  ctx.clearRect(0, 0, cssW, cssH);
  if (threshold < 0) {
    const yThreshold = dbToY(Math.max(MIN_DB, threshold), cssH);
    ctx.strokeStyle = 'rgba(255, 255, 255, 0.9)';
    ctx.lineWidth = 1;
    ctx.setLineDash([4, 3]);
    const y = crisp(yThreshold, dpr);
    ctx.beginPath();
    ctx.moveTo(0, y);
    ctx.lineTo(cssW, y);
    ctx.stroke();
    ctx.setLineDash([]);
  }
};

// base / labels（サイズと解像度だけで決まるレイヤ）を描く。
const paintStaticLayers = (
  baseCanvas: HTMLCanvasElement | null,
  labelsCanvas: HTMLCanvasElement | null,
  cssW: number,
  cssH: number,
  dpr: number,
) => {
  const base = fitCanvas(baseCanvas, cssW, cssH, dpr);
  if (base) drawBase(base, cssW, cssH, dpr);
  const labels = fitCanvas(labelsCanvas, cssW, cssH, dpr);
  if (labels) drawLabels(labels, cssW, cssH);
};

/** wave レイヤの勾配（サイズ・Threshold ごとに 1 度だけ作る）。 */
interface WaveGradients {
  envelope: CanvasGradient | null;
  over: CanvasGradient | null;
  gr: CanvasGradient | null;
}

// ---- wave: 波形エンベロープ + Threshold 超過のグレー + GR ----
const drawWave = (
  ctx: CanvasRenderingContext2D,
  cssW: number,
  cssH: number,
  threshold: number,
  ring: WaveRing,
  grads: WaveGradients,
) => {
  ctx.clearRect(0, 0, cssW, cssH);
  // すべて平坦なら塗る面積が無い（以前の描画でも何も見えない）。
  if (ring.active === 0) return;

  const { peakUnit, grDb: grDbs, writeIdx } = ring;
  const len = peakUnit.length;
  const pxPerSlice = cssW / len;

  // ---- 波形エンベロープ ----
  //  ZeroEQ のスペアナと揃えて縦グラデーションで塗る（上端が濃く、底にかけてフェード）。
  //  スペアナと違い波形ラン表示にはアウトライン（境界線）は引かない。
  //  パスは 1 度だけ作り、Threshold 超過部分のグレーでも同じパスを塗る。
  const envelope = new Path2D();
  envelope.moveTo(0, cssH);
  for (let i = 0; i < len; ++i) {
    const bufIdx = (writeIdx + i) % len;
    const y = cssH - peakUnit[bufIdx] * cssH;
    const x = i * pxPerSlice;
    envelope.lineTo(x, y);
  }
  envelope.lineTo(cssW, cssH);
  envelope.closePath();
  grads.envelope ??= fadeGradient(ctx, 0, cssH, '79,195,247', ENVELOPE_ALPHAS);
  ctx.fillStyle = grads.envelope;
  ctx.fill(envelope);

  // ---- Threshold 超過部分のハイライト（threshold より上を薄グレーで塗り直す） ----
  //  Threshold が表示下限より下の場合（-80..-60 の領域）は画面底にクランプ扱いで線だけ引く。
  //  エンベロープと同じく縦グラデーションで濃度を揃える。
  const yThreshold = dbToY(Math.max(MIN_DB, threshold), cssH);
  if (yThreshold > 0) {
    ctx.save();
    ctx.beginPath();
    ctx.rect(0, 0, cssW, yThreshold);
    ctx.clip();

    // グレーは控えめにして下のシアンが透けるようにする。エンベロープと同じ曲線に揃える。
    grads.over ??= fadeGradient(ctx, 0, cssH, '160,160,160', ENVELOPE_ALPHAS);
    ctx.fillStyle = grads.over;
    ctx.fill(envelope);
    ctx.restore();
  }

  // ---- GR を threshold 線から下方向に反転描画 ----
  //  縦グラデーションは threshold 線起点で、下に向かってフェード。深い GR ほど薄く残る。
  if (yThreshold < cssH) {
    grads.gr ??= fadeGradient(ctx, yThreshold, cssH, '255,82,82', GR_ALPHAS);
    ctx.fillStyle = grads.gr;
    ctx.beginPath();
    ctx.moveTo(0, yThreshold);
    for (let i = 0; i < len; ++i) {
      const bufIdx = (writeIdx + i) % len;
      const gr = grDbs[bufIdx];
      if (gr <= 0.01) {
        const x = i * pxPerSlice;
        ctx.lineTo(x, yThreshold);
        continue;
      }
      const reducedDb = Math.max(MIN_DB, Math.max(MIN_DB, threshold) - gr);
      const y = dbToY(reducedDb, cssH);
      const x = i * pxPerSlice;
      ctx.lineTo(x, y);
    }
    ctx.lineTo(cssW, yThreshold);
    ctx.closePath();
    ctx.fill();
  }
};

export const WaveformView: React.FC<WaveformViewProps> = ({
  width,
  height,
  seconds = 7,
  sliceHz = 200,
  isResizing = false,
}) => {
  // Threshold をここで購読。App.tsx は購読しないことで Threshold ドラッグ中の
  //  App 全体の再レンダーを避ける（ZeroLimit の Link と同じ方針）。
  const { value: thresholdDb } = useJuceSliderValue('THRESHOLD');
  const baseRef = useRef<HTMLCanvasElement>(null);
  const waveRef = useRef<HTMLCanvasElement>(null);
  const labelsRef = useRef<HTMLCanvasElement>(null);
  const lineRef = useRef<HTMLCanvasElement>(null);

  // 表示用リングバッファ（slice 単位）。サイズはスライスレート × 秒数。
  //  render 中の ref アクセス（react-hooks/refs）を避けるため確保は layout effect 内で行い、
  //  bufferLen が変わった時だけ再確保する（旧 lazy-init と同じく確保は最小回数）。
  const bufferLen = Math.max(16, Math.round(sliceHz * seconds));
  const ringRef = useRef<WaveRing | null>(null);

  useLayoutEffect(() => {
    if (!ringRef.current || ringRef.current.peakUnit.length !== bufferLen) {
      ringRef.current = createRing(bufferLen);
    }
  }, [bufferLen]);

  // base / labels を描いたときの解像度（解像度が変わったら wave の描き直しのついでに描き直す）。
  const staticDprRef = useRef(0);

  // base / labels: サイズが変わったときだけ。
  //  リサイズ中は canvas bitmap 再確保 + 描画をスキップ（枠の CSS サイズだけ追従し、キャンバスは伸び縮みする）。
  useLayoutEffect(() => {
    if (isResizing) return;
    const dpr = canvasDpr();
    paintStaticLayers(baseRef.current, labelsRef.current, width, height, dpr);
    staticDprRef.current = dpr;
  }, [width, height, isResizing]);

  // wave / line を描く関数（rAF から最新のものを呼ぶ）。リサイズ中は何もしない。
  const paintWaveRef = useRef<() => void>(() => {});
  const rafRef = useRef<number | null>(null);

  // wave / line: サイズ・Threshold が変わったとき（以後 slice が届いたフレームは wave だけ）。
  useLayoutEffect(() => {
    if (isResizing) {
      paintWaveRef.current = () => {};
      return;
    }
    const grads: WaveGradients = { envelope: null, over: null, gr: null };
    let lineDpr = 0;
    const paint = () => {
      const dpr = canvasDpr();
      if (dpr !== staticDprRef.current) {
        paintStaticLayers(baseRef.current, labelsRef.current, width, height, dpr);
        staticDprRef.current = dpr;
      }
      if (dpr !== lineDpr) {
        const line = fitCanvas(lineRef.current, width, height, dpr);
        if (line) drawThresholdLine(line, width, height, dpr, thresholdDb);
        lineDpr = dpr;
      }
      const ring = ringRef.current;
      const wave = fitCanvas(waveRef.current, width, height, dpr);
      if (wave && ring) drawWave(wave, width, height, thresholdDb, ring, grads);
    };
    paintWaveRef.current = paint;
    paint();
  }, [width, height, isResizing, thresholdDb]);

  // waveformUpdate 購読。ring buffer に書き込み、次の rAF で wave レイヤを描き直す。
  //  イベント配信元 (C++ 側 60Hz タイマ) が描画トリガーを兼ねる。
  //
  //  60Hz 化のちらつき対策: 新しい slice が無い / ペイロードが空のイベントが届いた場合は
  //  早期 return で redraw を走らせない。canvas 画素は前フレームのまま残るので、
  //  "描画データが落ちた場合は前のフレームを保持" という挙動になる。
  //  C++ 側も available == 0 のときは emit しないので、通常この分岐には落ちない想定。
  useEffect(() => {
    const id = juceBridge.addEventListener('waveformUpdate', (d: unknown) => {
      const wf = d as WaveformUpdateData;
      const ps = wf.peaks;
      const gs = wf.grDb;
      if (!ps || !gs) return;
      const n = Math.min(ps.length, gs.length);
      if (n === 0) return;  // 前フレーム保持

      const ring = ringRef.current;
      if (!ring) return;
      if (!pushSlices(ring, ps, gs, n)) return;  // 平坦なまま（無音）なら描き直さない
      if (rafRef.current === null) {
        rafRef.current = requestAnimationFrame(() => {
          rafRef.current = null;
          paintWaveRef.current();
        });
      }
    });
    return () => {
      juceBridge.removeEventListener(id);
      if (rafRef.current !== null) cancelAnimationFrame(rafRef.current);
      rafRef.current = null;
    };
  }, []);

  return (
    <Box sx={{ display: 'flex', flexDirection: 'column', alignItems: 'center' }}>
      {/* 36px ヘッダ — ParameterFader / RatioGraph / VUMeter と同じ高さに合わせて
           canvas の上端を他の slider / メーターバーの上端と垂直にアラインさせる。 */}
      <Box sx={{ height: 36, display: 'flex', alignItems: 'flex-end', justifyContent: 'center', pb: 0.25 }}>
        <Typography variant='caption' sx={{ fontSize: '9px', color: 'text.secondary', fontWeight: 500, lineHeight: 1 }}>
          WAVEFORM
        </Typography>
      </Box>
      {/* 4 枚のキャンバスを重ねる枠。枠線・角丸・サイズは以前の 1 枚のキャンバスと同じ。 */}
      <div
        style={{
          position: 'relative',
          flexShrink: 0,
          width,
          height,
          borderRadius: 2,
          border: '1px solid #333',
          overflow: 'hidden',
        }}
      >
        <canvas ref={baseRef} style={CANVAS_LAYER_STYLE} />
        <canvas ref={waveRef} style={CANVAS_LAYER_STYLE} />
        <canvas ref={labelsRef} style={CANVAS_LAYER_STYLE} />
        <canvas ref={lineRef} style={CANVAS_LAYER_STYLE} />
      </div>
    </Box>
  );
};
