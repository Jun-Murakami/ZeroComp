// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
import React, { useLayoutEffect, useRef } from 'react';
import { Box, Typography } from '@mui/material';
import { useJuceSliderValue } from '../hooks/useJuceParam';
import { useAutoMakeup } from '../hooks/useAutoMakeup';
import { getMeters, subscribeMeters } from '../store/meterStore';
import { CANVAS_LAYER_STYLE, canvasDpr, fitCanvas } from './hiDpiCanvas';

// コンプレッサー静的カーブ（Input dB → Output dB）の可視化
//  x/y 範囲は 0..-60 dB。threshold, ratio, knee がリアルタイムに反映される。
//  さらに現在の入力ピーク (inputDb) を赤マーカーで、出力ピーク (outputDb) を水平線で重ねる。
//
// キャンバスを 2 枚重ね、それぞれ変わったときだけ描き直す。
//  - graph: 背景・グリッド・ユニティライン・静的カーブ・Threshold マーカー。サイズとパラメータが
//    変わったときだけ。
//  - dot: 現在の動作点ドット。入力レベル（store/meterStore.ts）が変わったフレームだけ
//    （以前はドットを動かすためにグラフ全体を毎回描き直していた）。
// THRESHOLD / RATIO / KNEE_DB / Auto Makeup は本コンポーネントが自分で購読する（App が購読すると
//  フェーダーを動かすたびに App 全体が再レンダする）。

interface RatioGraphProps {
  /** 正方形に描画するときのサイズ。width/height が未指定のときの既定値。 */
  size?: number;
  /** 明示的に幅・高さを個別に指定（非正方形描画）。余った領域いっぱいに広げる用途で使う。 */
  width?: number;
  height?: number;
}

const GRAPH_MIN_DB = -60;
const GRAPH_MAX_DB = 0;

// x 軸 / y 軸を個別の長さで扱う。
//  x 軸: 左端 = GRAPH_MIN_DB, 右端 = GRAPH_MAX_DB
//  y 軸: 下端 = GRAPH_MIN_DB, 上端 = GRAPH_MAX_DB
const dbToX = (db: number, w: number): number => {
  const clamped = Math.max(GRAPH_MIN_DB, Math.min(GRAPH_MAX_DB, db));
  const t = (clamped - GRAPH_MIN_DB) / (GRAPH_MAX_DB - GRAPH_MIN_DB);
  return t * w;
};
const dbToY = (db: number, h: number): number => {
  const clamped = Math.max(GRAPH_MIN_DB, Math.min(GRAPH_MAX_DB, db));
  const t = (clamped - GRAPH_MIN_DB) / (GRAPH_MAX_DB - GRAPH_MIN_DB);
  return h - t * h; // y は下向きが正なので反転
};

const computeOutputDb = (inDb: number, threshold: number, ratio: number, knee: number): number => {
  // Giannoulis/Massberg/Reiss 2012: y = x, x + slope*(x-T)^2/(2K) (soft knee), x + slope*(x-T)
  const slope = 1 - 1 / Math.max(1, ratio);
  if (knee <= 0) {
    if (inDb <= threshold) return inDb;
    return inDb - slope * (inDb - threshold);
  }
  const half = 0.5 * knee;
  const diff = inDb - threshold;
  if (diff < -half) return inDb;
  if (diff > half) return inDb - slope * diff;
  const x = diff + half;
  return inDb - slope * (x * x) / (2 * knee);
};

interface CurveParams {
  thresholdDb: number;
  ratio: number;
  kneeDb: number;
  /** Auto Makeup 有効時の補償量（dB, 正値）。カーブとドットをこの分上にシフト描画する。 */
  makeupDb: number;
}

// graph レイヤ: 背景・グリッド・ユニティライン・静的カーブ・Threshold マーカー
const drawGraph = (ctx: CanvasRenderingContext2D, W: number, H: number, p: CurveParams) => {
  // 背景
  ctx.fillStyle = '#1a1a1a';
  ctx.fillRect(0, 0, W, H);

  // グリッド（6dB ごとに垂直 / 水平）
  ctx.strokeStyle = '#333';
  ctx.lineWidth = 0.5;
  for (let db = -6; db >= GRAPH_MIN_DB; db -= 6) {
    const x = dbToX(db, W);
    const y = dbToY(db, H);
    ctx.beginPath();
    ctx.moveTo(x + 0.5, 0);
    ctx.lineTo(x + 0.5, H);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(0, y + 0.5);
    ctx.lineTo(W, y + 0.5);
    ctx.stroke();
  }

  // ユニティライン（1:1 参照）— x 軸・y 軸が非等長なとき、対角線ではなく
  //  dB 空間上での y=x を描くためサンプリングする（短辺の長さに影響されない）。
  ctx.strokeStyle = 'rgba(120,120,120,0.6)';
  ctx.setLineDash([3, 3]);
  ctx.lineWidth = 1;
  ctx.beginPath();
  {
    const x0 = dbToX(GRAPH_MIN_DB, W);
    const y0 = dbToY(GRAPH_MIN_DB, H);
    const x1 = dbToX(GRAPH_MAX_DB, W);
    const y1 = dbToY(GRAPH_MAX_DB, H);
    ctx.moveTo(x0, y0);
    ctx.lineTo(x1, y1);
    ctx.stroke();
  }
  ctx.setLineDash([]);

  // 静的カーブ
  //  Auto Makeup ON のときは、出力全体を makeupDb 分だけ上にシフトして描画する。
  //  これで「Makeup を有効にすると全体がこれだけ持ち上がる」が視覚的に見える。
  ctx.strokeStyle = '#4fc3f7';
  ctx.lineWidth = 2;
  ctx.beginPath();
  let first = true;
  const step = Math.max(1, Math.floor(W / 240));
  for (let x = 0; x <= W; x += step) {
    const inDb = GRAPH_MIN_DB + (x / W) * (GRAPH_MAX_DB - GRAPH_MIN_DB);
    const outDb = computeOutputDb(inDb, p.thresholdDb, p.ratio, p.kneeDb) + p.makeupDb;
    const yPx = dbToY(outDb, H);
    if (first) {
      ctx.moveTo(x, yPx);
      first = false;
    } else {
      ctx.lineTo(x, yPx);
    }
  }
  ctx.stroke();

  // Threshold マーカー（縦破線）
  {
    const x = dbToX(p.thresholdDb, W);
    ctx.strokeStyle = 'rgba(255,171,0,0.6)';
    ctx.setLineDash([2, 3]);
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(x + 0.5, 0);
    ctx.lineTo(x + 0.5, H);
    ctx.stroke();
    ctx.setLineDash([]);
  }
};

// dot レイヤ: 現在の動作点ドット。
//  IN と OUT のピーク値は独立に減衰していて「同一瞬間の値」ではないため、
//  単純に (inputDb, outputDb) の十字を引くとカーブ表示からズレる。
//  そこで入力 dB からカーブの理論出力値を計算し、カーブ上に必ず乗るドットで示す。
const drawDot = (ctx: CanvasRenderingContext2D, W: number, H: number, p: CurveParams, inputDb: number) => {
  ctx.clearRect(0, 0, W, H);
  if (!(inputDb > GRAPH_MIN_DB)) return;
  const outDbOnCurve = computeOutputDb(inputDb, p.thresholdDb, p.ratio, p.kneeDb) + p.makeupDb;
  const dotX = dbToX(inputDb, W);
  const dotY = dbToY(outDbOnCurve, H);
  // 外周（視認性のためのハロ）
  ctx.fillStyle = 'rgba(0,0,0,0.6)';
  ctx.beginPath();
  ctx.arc(dotX, dotY, 6, 0, Math.PI * 2);
  ctx.fill();
  // 本体（プライマリブルー）
  ctx.fillStyle = '#4fc3f7';
  ctx.beginPath();
  ctx.arc(dotX, dotY, 4, 0, Math.PI * 2);
  ctx.fill();
};

export const RatioGraph: React.FC<RatioGraphProps> = ({
  size,
  width,
  height,
}) => {
  const { value: thresholdDb } = useJuceSliderValue('THRESHOLD');
  const { value: ratio } = useJuceSliderValue('RATIO');
  const { value: kneeDb } = useJuceSliderValue('KNEE_DB');
  const { makeupDb } = useAutoMakeup();
  const graphRef = useRef<HTMLCanvasElement>(null);
  const dotRef = useRef<HTMLCanvasElement>(null);
  const W = width ?? size ?? 160;
  const H = height ?? size ?? 160;

  // サイズ・パラメータが変わったら graph とドットを描き、以後はメーターのフレームごとに
  //  入力レベルが変わったときだけドットを描き直す（解像度が変わったときは graph も）。
  useLayoutEffect(() => {
    const graph = graphRef.current;
    const dot = dotRef.current;
    if (!graph || !dot) return;
    const params: CurveParams = { thresholdDb, ratio, kneeDb, makeupDb };
    let dpr = 0;
    let inputDb = Number.NaN;

    const paint = () => {
      const nextDpr = canvasDpr();
      const nextInput = getMeters().graphInDb;
      if (nextDpr !== dpr) {
        const ctx = fitCanvas(graph, W, H, nextDpr);
        if (ctx) drawGraph(ctx, W, H, params);
      } else if (nextInput === inputDb || (!(nextInput > GRAPH_MIN_DB) && !(inputDb > GRAPH_MIN_DB))) {
        // ドットの位置が同じ（またはドットを出さないまま）なら描き直さない。
        return;
      }
      dpr = nextDpr;
      inputDb = nextInput;
      const ctx = fitCanvas(dot, W, H, nextDpr);
      if (ctx) drawDot(ctx, W, H, params, inputDb);
    };

    paint();
    return subscribeMeters(paint);
  }, [W, H, thresholdDb, ratio, kneeDb, makeupDb]);

  return (
    <Box sx={{ display: 'flex', flexDirection: 'column', alignItems: 'center' }}>
      <Box sx={{ height: 36, display: 'flex', alignItems: 'flex-end', justifyContent: 'center', pb: 0.25 }}>
        <Typography variant='caption' sx={{ fontSize: '9px', color: 'text.secondary', fontWeight: 500, lineHeight: 1 }}>
          CURVE
        </Typography>
      </Box>
      {/* graph / dot を重ねる枠。枠線・角丸・サイズは以前の 1 枚のキャンバスと同じ。 */}
      <div
        style={{
          position: 'relative',
          flexShrink: 0,
          width: W,
          height: H,
          borderRadius: 4,
          border: '1px solid #333',
          overflow: 'hidden',
        }}
      >
        <canvas ref={graphRef} style={CANVAS_LAYER_STYLE} />
        <canvas ref={dotRef} style={CANVAS_LAYER_STYLE} />
      </div>
    </Box>
  );
};
