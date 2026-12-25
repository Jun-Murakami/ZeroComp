// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
import { useEffect } from 'react';
import { juceBridge } from '../bridge/juce';
import type { MeterUpdateData } from '../types';

// ============================================================================
// メーター値の外部ストア
// ============================================================================
//  meterUpdate（プラグインは 60Hz）の現在値とピークホールドを React の state ではなくここに置く。
//  App が state で持つと、メーターが更新されるたびに App 全体が再レンダする。
//  - メーターのキャンバス（VUMeter のバー、RatioGraph のドット）は subscribeMeters で購読し、
//    フレーム（rAF）ごとに自分の値が変わったときだけ直接描き直す。
//  - ホールドの数値表示は useSyncExternalStore で「表示する文字列」を読み、文字列が変わったとき
//    だけ再レンダする。
//  モード切替時のリセット（ちらつき対策）とホールドのリセットは以前 App にあったものと同じ。

const MIN_DB = -60;
const MIN_LKFS = -60;

export interface MeterValues {
  /** Peak / RMS の現在値（dB） */
  inL: number;
  inR: number;
  outL: number;
  outR: number;
  /** Momentary の現在値（LKFS） */
  inLkfs: number;
  outLkfs: number;
  /** ゲインリダクション（dB、正値） */
  grDb: number;
  /** RatioGraph のドットに使う入力レベル（Momentary 時は LKFS） */
  graphInDb: number;
  /** ピークホールド */
  inHoldL: number;
  inHoldR: number;
  outHoldL: number;
  outHoldR: number;
  grHold: number;
  inLkfsHold: number;
  outLkfsHold: number;
}

/** ストアから表示する値を 1 つ取り出す関数（メーター 1 本ぶん / 数値表示 1 つぶん）。 */
export type MeterReader<T = number> = (m: Readonly<MeterValues>) => T;

const meters: MeterValues = {
  inL: MIN_DB,
  inR: MIN_DB,
  outL: MIN_DB,
  outR: MIN_DB,
  inLkfs: MIN_LKFS,
  outLkfs: MIN_LKFS,
  grDb: 0,
  graphInDb: MIN_DB,
  inHoldL: MIN_DB,
  inHoldR: MIN_DB,
  outHoldL: MIN_DB,
  outHoldR: MIN_DB,
  grHold: 0,
  inLkfsHold: MIN_LKFS,
  outLkfsHold: MIN_LKFS,
};

const listeners = new Set<() => void>();
let frameId: number | null = null;

const flush = () => {
  frameId = null;
  listeners.forEach((listener) => listener());
};

// 変化を購読者へ知らせる。1 フレームに meterUpdate が複数届いても描くのは 1 回（rAF でまとめる）。
const notify = () => {
  if (frameId === null) frameId = requestAnimationFrame(flush);
};

/** 現在のメーター値（読み取り専用。書き換えはこのモジュールだけ）。 */
export const getMeters = (): Readonly<MeterValues> => meters;

/** 値が変わったフレームごとに listener を呼ぶ（useSyncExternalStore の subscribe にも使える）。 */
export function subscribeMeters(listener: () => void): () => void {
  listeners.add(listener);
  return () => {
    listeners.delete(listener);
  };
}

const clampDb = (db: number) => Math.max(MIN_DB, Math.min(0, db));
const clampLkfs = (v: number) => Math.max(MIN_LKFS, Math.min(0, v));

// 指定モードで表示するメーターの現在値とホールドを下限へ戻す（GR はモードに依らないので触らない）。
const clearForMode = (modeIndex: number) => {
  if (modeIndex === 2) {
    meters.inLkfs = MIN_LKFS;
    meters.outLkfs = MIN_LKFS;
    meters.inLkfsHold = MIN_LKFS;
    meters.outLkfsHold = MIN_LKFS;
  } else {
    meters.inL = MIN_DB;
    meters.inR = MIN_DB;
    meters.outL = MIN_DB;
    meters.outR = MIN_DB;
    meters.inHoldL = MIN_DB;
    meters.inHoldR = MIN_DB;
    meters.outHoldL = MIN_DB;
    meters.outHoldR = MIN_DB;
  }
};

/** メーターモードを切り替える直前に呼ぶ（新しいモードのメーターが旧モードの値で一瞬描かれるのを防ぐ）。 */
export function resetMetersForMode(modeIndex: number): void {
  clearForMode(modeIndex);
  notify();
}

export function resetInHold(): void {
  meters.inHoldL = MIN_DB;
  meters.inHoldR = MIN_DB;
  meters.inLkfsHold = MIN_LKFS;
  notify();
}

export function resetOutHold(): void {
  meters.outHoldL = MIN_DB;
  meters.outHoldR = MIN_DB;
  meters.outLkfsHold = MIN_LKFS;
  notify();
}

export function resetGrHold(): void {
  meters.grHold = 0;
  notify();
}

// 直前の meterUpdate のモード。最初のイベントで決まる（それまでは値もホールドも下限のまま）。
let lastMode: number | null = null;

function ingest(m: MeterUpdateData): void {
  const mode = typeof m.meteringMode === 'number' ? m.meteringMode : (lastMode ?? 0);

  // プラグイン側のモードが変わったら、そのモードのメーターを下限からやり直す。
  if (lastMode === null) {
    lastMode = mode;
  } else if (mode !== lastMode) {
    lastMode = mode;
    clearForMode(mode);
  }

  if (mode === 2) {
    const iL = m.input?.momentary ?? MIN_LKFS;
    const oL = m.output?.momentary ?? MIN_LKFS;
    meters.inLkfs = iL;
    meters.outLkfs = oL;
    if (iL > meters.inLkfsHold) meters.inLkfsHold = clampLkfs(iL);
    if (oL > meters.outLkfsHold) meters.outLkfsHold = clampLkfs(oL);
    meters.graphInDb = iL;
  } else {
    const isRms = mode === 1;
    const iL = (isRms ? m.input?.rmsLeft  : m.input?.truePeakLeft)  ?? MIN_DB;
    const iR = (isRms ? m.input?.rmsRight : m.input?.truePeakRight) ?? MIN_DB;
    const oL = (isRms ? m.output?.rmsLeft  : m.output?.truePeakLeft)  ?? MIN_DB;
    const oR = (isRms ? m.output?.rmsRight : m.output?.truePeakRight) ?? MIN_DB;
    meters.inL = iL;
    meters.inR = iR;
    meters.outL = oL;
    meters.outR = oR;
    meters.inHoldL = Math.max(meters.inHoldL, clampDb(iL));
    meters.inHoldR = Math.max(meters.inHoldR, clampDb(iR));
    meters.outHoldL = Math.max(meters.outHoldL, clampDb(oL));
    meters.outHoldR = Math.max(meters.outHoldR, clampDb(oR));
    meters.graphInDb = Math.max(iL, iR);
  }

  const gr = m.grDb ?? 0;
  meters.grDb = gr;
  if (gr > meters.grHold) meters.grHold = gr;

  notify();
}

/** meterUpdate をストアへ流し込む（App で 1 回だけ呼ぶ）。 */
export function useMeterFeed(): void {
  // 外部システム（JUCE のイベント）の購読なので effect で行う。
  useEffect(() => {
    const id = juceBridge.addEventListener('meterUpdate', (d: unknown) => ingest(d as MeterUpdateData));
    return () => juceBridge.removeEventListener(id);
  }, []);
}
