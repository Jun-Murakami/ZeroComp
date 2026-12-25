// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
import { useJuceSliderValue, useJuceToggleValue } from './useJuceParam';

// Auto Makeup（AUTO_MAKEUP）の ON/OFF と自動補償量（ハーフ補償、DSP 側と同じ式）。
//   makeup_dB = -threshold * (1 - 1/ratio) * 0.5
//  グラフのカーブはこの値だけ上にシフトする。Output Gain はグラフに反映しない
//  （Output は単なる post-comp trim で、コンプの静的カーブ自体を変えるものではないため）。
//  RatioGraph と Auto Makeup ボタンがそれぞれ呼ぶ（App で購読すると、Threshold / Ratio を
//  動かすたびに App 全体が再レンダする）。
export function useAutoMakeup(): { on: boolean; setOn: (v: boolean) => void; makeupDb: number } {
  const { value: on, setValue: setOn } = useJuceToggleValue('AUTO_MAKEUP', false);
  const { value: thresholdDb } = useJuceSliderValue('THRESHOLD');
  const { value: ratio } = useJuceSliderValue('RATIO');
  const makeupDb = on ? Math.max(0, -thresholdDb * (1 - 1 / Math.max(1, ratio)) * 0.5) : 0;
  return { on, setOn, makeupDb };
}
