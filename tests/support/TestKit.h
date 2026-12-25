// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
// テスト用の小道具（製品共通・同一内容）: プロセッサの生成、パラメータ操作、信号の生成と測定。
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <memory>

// 各製品の PluginProcessor.cpp が定義する、ホストが使うのと同じ入口
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace testkit
{
using Buffer = juce::AudioBuffer<float>;

std::unique_ptr<juce::AudioProcessor> makeProcessor();

// 実値（dB / Hz / choice の番号 / bool は 0・1）で読み書きする。無い ID ならテストを失敗させる
juce::RangedAudioParameter& parameter(juce::AudioProcessor&, const juce::String& id);
void setParameter(juce::AudioProcessor&, const juce::String& id, float value);
float getParameter(juce::AudioProcessor&, const juce::String& id);

// メイン入力に input を流し、メイン出力を返す。blockSize ごとに分けて processBlock を呼ぶ。
//  sidechain を渡すと 2 本目の入力バスへ流す（バスが有効なとき）。prepareToPlay は呼び出し側で済ませる。
Buffer render(juce::AudioProcessor&, const Buffer& input, int blockSize, const Buffer* sidechain = nullptr);
// prepareToPlay(sampleRate, blockSize) してから render する
Buffer prepareAndRender(juce::AudioProcessor&, const Buffer& input, double sampleRate, int blockSize = 512,
                        const Buffer* sidechain = nullptr);

float dbToGain(double db);
double gainToDb(double gain);

Buffer silence(int numSamples, int numChannels = 2);
Buffer constant(float value, int numSamples, int numChannels = 2);
Buffer impulse(int numSamples, int numChannels = 2);
Buffer sine(double sampleRate, double hz, double peakDb, int numSamples, int numChannels = 2);
// 毎回同じ系列の一様ノイズ（ピークは peakDb 以下、チャンネルごとに独立）
Buffer noise(double peakDb, int numSamples, int numChannels = 2, int seed = 1);

double peakDb(const Buffer&, int startSample = 0);
double peakDb(const Buffer&, int channel, int startSample, int numSamples);
double rmsDb(const Buffer&, int channel, int startSample = 0);
// 正弦波のピーク振幅（dB）。start から整数周期ぶんを測るように呼ぶ
double toneDb(const Buffer&, int channel, double sampleRate, double hz, int startSample, int numSamples);
// インパルス応答から求めた、周波数 hz での振幅特性（dB）
double responseDb(const Buffer& impulseResponse, int channel, double sampleRate, double hz);

bool allFinite(const Buffer&);
bool identical(const Buffer&, const Buffer&);
// サンプルごとの差の最大値
double maxDifference(const Buffer&, const Buffer&);
} // namespace testkit
