// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
import type React from 'react';

// HiDPI キャンバスの共通処理（VUMeter / RatioGraph / WaveformView で共有）。
//  キャンバスのサイズ（= バッキングストア）は変わったときだけ設定し直す。同じ値でも代入すると
//  バッキングストアの作り直しになるので、描くたびに代入すると重い。解像度は CSS ピクセルの最大 2 倍。

/** キャンバス解像度の上限（CSS ピクセルに対する倍率）。 */
const MAX_DPR = 2;

/** 描画に使う解像度（devicePixelRatio を 1..MAX_DPR に収めたもの）。 */
export const canvasDpr = (): number => Math.min(MAX_DPR, Math.max(1, window.devicePixelRatio || 1));

/**
 * キャンバスを CSS サイズ × 解像度に合わせ（変わったときだけ）、CSS ピクセル座標の ctx を返す。
 *  サイズを変えなかったときは前回の描画状態（fillStyle など）が残るので、描く側は使う状態を毎回設定する。
 */
export function fitCanvas(
  canvas: HTMLCanvasElement | null,
  cssW: number,
  cssH: number,
  dpr: number,
): CanvasRenderingContext2D | null {
  if (!canvas) return null;
  const pw = Math.round(cssW * dpr);
  const ph = Math.round(cssH * dpr);
  if (canvas.width !== pw || canvas.height !== ph) {
    canvas.width = pw;
    canvas.height = ph;
  }
  const ctx = canvas.getContext('2d');
  if (!ctx) return null;
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  ctx.imageSmoothingEnabled = false;
  return ctx;
}

/** 細い線をデバイスピクセルの中心に合わせる。 */
export const crisp = (v: number, dpr: number): number => Math.round(v * dpr) / dpr + 0.5 / dpr;

/**
 * 重ねたキャンバスの 1 枚ぶんのスタイル。枠（border-box・1px の枠線）の内側いっぱいに置く。
 *  以前の 1 枚のキャンバス（枠線付き border-box）と同じく、バッキングストアは枠線ぶん縮めて表示される。
 */
export const CANVAS_LAYER_STYLE: React.CSSProperties = {
  position: 'absolute',
  top: 0,
  left: 0,
  width: '100%',
  height: '100%',
  display: 'block',
};
