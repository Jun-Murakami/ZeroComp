// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace zc::id {
    // ゼロレイテンシー・コンプレッサー
    // - THRESHOLD:     -80..0 dBFS  (既定 0 = バイパス相当)
    // - RATIO:         1..100       (既定 4.0, log skew)
    // - KNEE_DB:       0..24 dB     (既定 6.0)
    // - ATTACK_MS:     0.1..500 ms  (既定 10.0, log skew)
    // - RELEASE_MS:    0.1..2000 ms (既定 100.0, log skew)
    // - OUTPUT_GAIN:   -24..+24 dB  (既定 0)
    // - AUTO_MAKEUP:   bool        (既定 OFF) ON 時は threshold/ratio から自動算出した makeup を OUTPUT_GAIN の代わりに適用。
    //                              makeup_dB = -threshold * (1 - 1/ratio)。UI 側では Output フェーダーを無効表示にする。
    // - SIDECHAIN:     bool        (既定 OFF) ON 時は外部サイドチェイン入力（バス 1）を検出ソースにする。
    //                              OFF 時は常にメイン信号を検出ソースにする。ホストのバス有効化挙動
    //                              （Bitwig + CLAP は未接続でもバスを active にする）に依存しないための明示トグル。
    //                              UI と DSP を繋ぐため PluginEditor に WebToggleButtonRelay/Attachment が必要
    //                              （無いと frontend が "unknown to the backend" になりクリックが no-op になる）。
    // - SC_HPF_HZ:     float, 10..24000 Hz, log skew, 既定 10 (= OFF)。SC 検出経路の HPF カットオフ。
    //                              10 で OFF（バイパス）。LPF カットオフを超える値は UI 側で抑止。
    // - SC_HPF_SLOPE:  choice [6,12,18,24] dB/oct, 既定 12。SC HPF の Butterworth 次数。
    // - SC_LPF_HZ:     float, 10..24000 Hz, log skew, 既定 24000 (= OFF)。SC 検出経路の LPF カットオフ。
    //                              24000 で OFF（バイパス）。HPF カットオフ未満の値は UI 側で抑止。
    // - SC_LPF_SLOPE:  choice [6,12,18,24] dB/oct, 既定 12。SC LPF の Butterworth 次数。
    //                              SC_HPF/LPF は SIDECHAIN ON 時のみ UI 表示し、検出（外部 SC）信号に適用する。
    //                              出力音声には掛からない（GR 検出だけを帯域制限）。
    // - MODE:          0=VCA(Clean) / 1=Opto / 2=FET / 3=Vari-Mu（既定 VCA）
    //                  既存の Threshold/Ratio/Knee/Attack/Release をそのまま使い、モードは
    //                  エンベロープ挙動 + 信号経路の色付け（サチュレーション）を切り替える。
    //                  ゼロレイテンシー原則を崩すような処理（lookahead / oversampling）は一切入れない。
    // - METERING_MODE: 0=Peak / 1=RMS / 2=Momentary
    // - DISPLAY_MODE:  中央表示のモード（0=Metering / 1=Waveform、既定 Metering）
    const juce::ParameterID THRESHOLD    {"THRESHOLD",     1};
    const juce::ParameterID RATIO        {"RATIO",         1};
    const juce::ParameterID KNEE_DB      {"KNEE_DB",       1};
    const juce::ParameterID ATTACK_MS    {"ATTACK_MS",     1};
    const juce::ParameterID RELEASE_MS   {"RELEASE_MS",    1};
    const juce::ParameterID OUTPUT_GAIN  {"OUTPUT_GAIN",   1};
    const juce::ParameterID AUTO_MAKEUP  {"AUTO_MAKEUP",   1};
    const juce::ParameterID SIDECHAIN    {"SIDECHAIN",     1};
    const juce::ParameterID SC_HPF_HZ    {"SC_HPF_HZ",     1};
    const juce::ParameterID SC_HPF_SLOPE {"SC_HPF_SLOPE",  1};
    const juce::ParameterID SC_LPF_HZ    {"SC_LPF_HZ",     1};
    const juce::ParameterID SC_LPF_SLOPE {"SC_LPF_SLOPE",  1};
    const juce::ParameterID MODE         {"MODE",          1};
    const juce::ParameterID METERING_MODE{"METERING_MODE", 1};
    const juce::ParameterID DISPLAY_MODE {"DISPLAY_MODE",  1};
    // バイパス（6 製品共通の ID。スマホのバイパスボタンもこの ID を探す）。2 番目の値は AU での並びを決める版で、
    //  後から足したパラメータは大きくする（既存のパラメータの並びを変えないため）
    const juce::ParameterID BYPASS       {"BYPASS",        2};
}  // namespace zc::id
