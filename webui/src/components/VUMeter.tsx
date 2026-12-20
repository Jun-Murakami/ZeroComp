// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
import React, { useLayoutEffect, useRef, useSyncExternalStore } from 'react';
import { Box, Typography, type SxProps, type Theme } from '@mui/material';
import { getMeters, subscribeMeters, type MeterReader } from '../store/meterStore';
import { canvasDpr, crisp, fitCanvas } from './hiDpiCanvas';

// メーター描画定数
//  レンジは Threshold/Output フェーダー・GR メーターと揃えて 0..-30 dB。
//  中点(-15)に設定して VISUAL_EXPONENT=1 の線形マッピングになる（GR と視覚的に揃う）。
const METER_HEIGHT = 160;
const DEFAULT_BAR_WIDTH = 24;
const MIN_DB = -30;
const TARGET_DB_AT_MID = -15;
const LINEAR_AT_TARGET = (TARGET_DB_AT_MID - MIN_DB) / (0 - MIN_DB);
const VISUAL_EXPONENT = Math.log(0.5) / Math.log(Math.max(1e-6, LINEAR_AT_TARGET));

const dbToUnit = (db: number): number => {
  const clamped = Math.max(MIN_DB, Math.min(0, db));
  const linear = (clamped - MIN_DB) / (0 - MIN_DB);
  return Math.pow(linear, VISUAL_EXPONENT);
};
const dbToY = (db: number, h: number): number => h - dbToUnit(db) * h;

// メーターの値は React の state にしない（store/meterStore.ts）。各バーは read でストアから自分の値を
//  取り出し、メーターのフレーム（rAF）ごとに、値か解像度が変わったときだけ直接描き直す（React の
//  再レンダは通さない）。キャンバスのサイズ合わせと勾配・目盛りの用意はサイズか解像度が変わったときだけ。

// レベル / ラウドネスメーター共通の縦グラデーション（下端シアン → 黄 → 上端赤）。
const makeLevelGradient = (ctx: CanvasRenderingContext2D, cssH: number): CanvasGradient => {
  const grad = ctx.createLinearGradient(0, cssH, 0, 0);
  grad.addColorStop(0, '#4fc3f7');
  grad.addColorStop(0.6, '#4fc3f7');
  grad.addColorStop(0.8, '#ffeb3b');
  grad.addColorStop(1, '#ff5252');
  return grad;
};

// ============================
// レベルメーター（dB, 上=0dBFS）
// ============================
// GR メーターと同じ目盛り値（0 と最下端を省いた中間値）
const LEVEL_MARKS_DB: readonly number[] = [-3, -6, -9, -12, -18, -24];

export const LevelMeterBar: React.FC<{ read: MeterReader; label: string; width?: number; height?: number }> = ({
  read,
  label,
  width,
  height,
}) => {
  const canvasRef = useRef<HTMLCanvasElement>(null);
  const cssW = width ?? DEFAULT_BAR_WIDTH;
  const cssH = height ?? METER_HEIGHT;

  useLayoutEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    let dpr = 0;
    let level = Number.NaN;
    let grad: CanvasGradient | null = null;

    const paint = () => {
      const nextDpr = canvasDpr();
      const nextLevel = Math.max(MIN_DB, Math.min(0, read(getMeters())));
      if (nextDpr === dpr && nextLevel === level) return;
      const ctx = fitCanvas(canvas, cssW, cssH, nextDpr);
      if (!ctx) return;
      dpr = nextDpr;
      level = nextLevel;

      // 背景は不透明で全面を塗るので、前回の描画の消去は不要。
      ctx.fillStyle = '#333';
      ctx.fillRect(0, 0, cssW, cssH);

      if (!grad) grad = makeLevelGradient(ctx, cssH);
      const yTop = dbToY(level, cssH);
      ctx.fillStyle = grad;
      ctx.fillRect(0, yTop, cssW, cssH - yTop);

      // GR メーターと同じ目盛り値（0 と最下端を省いた中間値）を、
      //  左側のみ短い線で引く。
      ctx.strokeStyle = '#666';
      ctx.lineWidth = 0.5;
      LEVEL_MARKS_DB.forEach((db) => {
        const y = dbToY(db, cssH);
        ctx.beginPath();
        const ya = crisp(y, dpr);
        ctx.moveTo(0, ya);
        ctx.lineTo(cssW * 0.25, ya);
        ctx.stroke();
      });
    };

    paint();
    return subscribeMeters(paint);
  }, [read, cssW, cssH]);

  return (
    <Box sx={{ display: 'flex', flexDirection: 'column', alignItems: 'center' }}>
      <Box sx={{ height: 36, display: 'flex', alignItems: 'flex-end', justifyContent: 'center', pb: 0.25 }}>
        <Typography variant='caption' sx={{ fontSize: '9px', color: 'text.secondary', fontWeight: 500, lineHeight: 1 }}>
          {label}
        </Typography>
      </Box>
      <canvas
        ref={canvasRef}
        style={{ borderRadius: 2, border: '1px solid #333', width: cssW, height: cssH }}
      />
    </Box>
  );
};

// ============================
// GR メーター（上=0dB、下方向にリダクション量）
// ============================
//  Threshold/Output フェーダーのスケールに合わせて 0..-30 dB 範囲で描画。
const GR_MAX_DB = 30; // 表示上限（フェーダー側と揃える）
const grToUnit = (grDb: number): number => Math.max(0, Math.min(1, grDb / GR_MAX_DB));
const GR_MARKS_DB: readonly number[] = [3, 6, 9, 12, 18, 24];

// GR メーターの目盛り（線と数値）。動かないので、バーと同じ解像度の画像へサイズごとに 1 度だけ描き、
//  毎フレームはその画像をバーの上に重ねる（数値の文字描画が重いため）。
const renderGrMarks = (
  pw: number,
  ph: number,
  cssW: number,
  cssH: number,
  dpr: number,
  compact: boolean,
): HTMLCanvasElement => {
  const image = document.createElement('canvas');
  image.width = pw;
  image.height = ph;
  const ctx = image.getContext('2d');
  if (!ctx) return image;
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);

  // compact: Waveform モードの細い GR バー用。ラベル省略、左端から短いチックのみ。
  // 通常: 数値の両脇に水平線を引く。0 と -30 は省略。
  if (compact) {
    ctx.strokeStyle = 'rgba(255,255,255,0.22)';
    ctx.lineWidth = 0.5;
    GR_MARKS_DB.forEach((db) => {
      const y = grToUnit(db) * cssH;
      const ya = crisp(y, dpr);
      ctx.beginPath();
      ctx.moveTo(0, ya);
      ctx.lineTo(cssW * 0.35, ya);
      ctx.stroke();
    });
  } else {
    ctx.font = '9px sans-serif';
    const tickColor = 'rgba(255,255,255,0.28)';
    ctx.fillStyle = tickColor;
    ctx.strokeStyle = tickColor;
    ctx.lineWidth = 1;
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    const centerX = cssW / 2;
    GR_MARKS_DB.forEach((db) => {
      const y = grToUnit(db) * cssH;
      const labelText = `-${db}`;
      const textWidth = Math.ceil(ctx.measureText(labelText).width);
      const halfGap = textWidth / 2 + 3;

      const ya = crisp(y, dpr);
      ctx.beginPath();
      ctx.moveTo(0, ya);
      ctx.lineTo(centerX - halfGap, ya);
      ctx.stroke();
      ctx.beginPath();
      ctx.moveTo(centerX + halfGap, ya);
      ctx.lineTo(cssW, ya);
      ctx.stroke();

      ctx.fillText(labelText, centerX, y);
    });
  }
  return image;
};

export const GainReductionMeterBar: React.FC<{ read: MeterReader; width?: number; height?: number; compact?: boolean }> = ({
  read,
  width,
  height,
  compact = false,
}) => {
  const canvasRef = useRef<HTMLCanvasElement>(null);
  const cssW = width ?? DEFAULT_BAR_WIDTH * 2;
  const cssH = height ?? METER_HEIGHT;

  useLayoutEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    let dpr = 0;
    let unit = Number.NaN;
    let grad: CanvasGradient | null = null;
    let marks: HTMLCanvasElement | null = null;

    const paint = () => {
      const nextDpr = canvasDpr();
      const nextUnit = grToUnit(read(getMeters()));
      if (nextDpr === dpr && nextUnit === unit) return;
      const ctx = fitCanvas(canvas, cssW, cssH, nextDpr);
      if (!ctx) return;
      if (!marks || nextDpr !== dpr) marks = renderGrMarks(canvas.width, canvas.height, cssW, cssH, nextDpr, compact);
      dpr = nextDpr;
      unit = nextUnit;

      ctx.fillStyle = '#333';
      ctx.fillRect(0, 0, cssW, cssH);

      const barHeight = unit * cssH;
      // GR バーは上から下へ伸びる（上端 = 0 dB GR、下端 = 最大 GR）。
      //  バーが長いほど = 圧縮量が大きいほど赤が自然なので、上端オレンジ → 下端赤の 2 ストップ リニア。
      if (!grad) {
        grad = ctx.createLinearGradient(0, 0, 0, cssH);
        grad.addColorStop(0, '#ffab00'); // 上端（浅い圧縮側） = オレンジ
        grad.addColorStop(1, '#ff5252'); // 下端（深い圧縮側） = 赤
      }
      ctx.fillStyle = grad;
      ctx.fillRect(0, 0, cssW, barHeight);

      // 目盛りの画像はバーと同じピクセル数なので、変換なしで等倍に重ねる。
      if (marks.width > 0 && marks.height > 0) {
        ctx.setTransform(1, 0, 0, 1, 0, 0);
        ctx.drawImage(marks, 0, 0);
      }
    };

    paint();
    return subscribeMeters(paint);
  }, [read, cssW, cssH, compact]);

  return (
    <Box sx={{ display: 'flex', flexDirection: 'column', alignItems: 'center' }}>
      <Box sx={{ height: 36, display: 'flex', alignItems: 'flex-end', justifyContent: 'center', pb: 0.25 }}>
        <Typography variant='caption' sx={{ fontSize: '9px', color: 'text.secondary', fontWeight: 500, lineHeight: 1 }}>
          GR
        </Typography>
      </Box>
      <canvas
        ref={canvasRef}
        style={{ borderRadius: 2, border: '1px solid #333', width: cssW, height: cssH }}
      />
    </Box>
  );
};


// ============================
// ラウドネス（Momentary LKFS）メーター
// ============================
//  単一バーで -60..0 LKFS を非線形スケール（dbToUnit と同じ視覚カーブ）
const LOUDNESS_MIN_LKFS = -60;
const LOUDNESS_MARKS_LKFS: readonly number[] = [0, -6, -12, -18, -24, -30, -40, -50, -60];

const lkfsToUnit = (lkfs: number): number => {
  const clamped = Math.max(LOUDNESS_MIN_LKFS, Math.min(0, lkfs));
  const linear = (clamped - LOUDNESS_MIN_LKFS) / (0 - LOUDNESS_MIN_LKFS);
  return Math.pow(linear, VISUAL_EXPONENT);
};
const lkfsToY = (lkfs: number, h: number): number => h - lkfsToUnit(lkfs) * h;

export const LoudnessMeterBar: React.FC<{ read: MeterReader; width?: number; height?: number; label?: string }> = ({
  read,
  width,
  height,
  label,
}) => {
  const canvasRef = useRef<HTMLCanvasElement>(null);
  const cssW = width ?? DEFAULT_BAR_WIDTH * 2 + 4;
  const cssH = height ?? METER_HEIGHT;

  useLayoutEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    let dpr = 0;
    let lkfs = Number.NaN;
    let grad: CanvasGradient | null = null;

    const paint = () => {
      const nextDpr = canvasDpr();
      const nextLkfs = Math.max(LOUDNESS_MIN_LKFS, Math.min(0, read(getMeters())));
      if (nextDpr === dpr && nextLkfs === lkfs) return;
      const ctx = fitCanvas(canvas, cssW, cssH, nextDpr);
      if (!ctx) return;
      dpr = nextDpr;
      lkfs = nextLkfs;

      ctx.fillStyle = '#333';
      ctx.fillRect(0, 0, cssW, cssH);

      if (!grad) grad = makeLevelGradient(ctx, cssH);
      const yTop = lkfsToY(lkfs, cssH);
      ctx.fillStyle = grad;
      ctx.fillRect(0, yTop, cssW, cssH - yTop);

      ctx.strokeStyle = '#666';
      ctx.lineWidth = 0.5;
      LOUDNESS_MARKS_LKFS.forEach((lk) => {
        const y = lkfsToY(lk, cssH);
        ctx.beginPath();
        const ya = crisp(y, dpr);
        ctx.moveTo(0, ya);
        ctx.lineTo(cssW * 0.15, ya);
        ctx.stroke();
      });
    };

    paint();
    return subscribeMeters(paint);
  }, [read, cssW, cssH]);

  return (
    <Box sx={{ display: 'flex', flexDirection: 'column', alignItems: 'center' }}>
      {/* Momentary モードは 1 段ラベル。下端に寄せてメーターにくっつける。 */}
      <Box sx={{ height: 36, display: 'flex', alignItems: 'flex-end', justifyContent: 'center', pb: 0.25 }}>
        <Typography variant='caption' sx={{ fontSize: '9px', color: 'text.secondary', fontWeight: 500, lineHeight: 1 }}>
          {label ?? 'LKFS'}
        </Typography>
      </Box>
      <canvas
        ref={canvasRef}
        style={{ borderRadius: 2, border: '1px solid #333', width: cssW, height: cssH }}
      />
    </Box>
  );
};

// ============================
// ピークホールドの数値表示
// ============================
//  read はホールド値を表示する文字列にして返す。useSyncExternalStore で文字列を読むので、
//  再レンダするのは表示が変わったときだけ（メーターのフレームごとには再レンダしない）。
export const MeterHoldText: React.FC<{ read: MeterReader<string>; sx?: SxProps<Theme> }> = ({ read, sx }) => {
  const text = useSyncExternalStore(subscribeMeters, () => read(getMeters()));
  return (
    <Typography variant='caption' sx={sx}>
      {text}
    </Typography>
  );
};

// 数値フォーマッタ（formatDb / formatLkfs）は Fast Refresh 制約により ./meterFormat へ分離。
