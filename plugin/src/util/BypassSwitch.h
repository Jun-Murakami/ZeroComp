// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>

namespace audioutil
{

// BYPASS パラメータの音の切り替え（製品共通・同一内容）。
//  - バイパス中は入力の音をそのまま出す。切り替えは 10ms のクロスフェードなので、プチッと鳴らない。
//  - バイパス中も本体の処理は続けること。コンプの包絡・フィルターの状態・曲の再生位置が止まらず、
//    バイパスを外した瞬間から、ずっと動いていたのと同じ音に戻る。
//  - 6 製品とも遅延が 0 なので、入力の音を遅らせて揃える必要はない。
//  使い方: 本体の処理の前に captureInput、後に apply。どちらも audio thread から、ブロックごとに 1 回ずつ。
class BypassSwitch final
{
public:
    static constexpr double kFadeSeconds = 0.01;

    // prepareToPlay から呼ぶ。始まりはクロスフェードせず、今の設定の音で始める
    void prepare(double sampleRate, int numChannels, int maxBlockSize, bool bypassed)
    {
        input.setSize(numChannels, maxBlockSize);
        inputShare.reset(sampleRate, kFadeSeconds);
        inputShare.setCurrentAndTargetValue(bypassed ? 1.0f : 0.0f);
        active = false;
    }

    // numInputChannels: メイン入力のチャンネル数。入力の無いチャンネルは無音にする
    void captureInput(const juce::AudioBuffer<float>& buffer, int numInputChannels, bool bypassed)
    {
        inputShare.setTargetValue(bypassed ? 1.0f : 0.0f);
        active = bypassed || inputShare.isSmoothing();
        if (! active)
            return;

        const int numChannels = buffer.getNumChannels();
        const int numSamples = buffer.getNumSamples();
        // 約束より長いブロックを渡すホストへの保険（通常は prepare の確保で足りる）
        if (input.getNumChannels() < numChannels || input.getNumSamples() < numSamples)
            input.setSize(numChannels, numSamples, false, false, true);

        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto* dest = input.getWritePointer(ch);
            if (ch >= numInputChannels)
            {
                juce::FloatVectorOperations::clear(dest, numSamples);
                continue;
            }
            const auto* source = buffer.getReadPointer(ch);
            for (int i = 0; i < numSamples; ++i)
                dest[i] = std::isfinite(source[i]) ? source[i] : 0.0f;
        }
    }

    void apply(juce::AudioBuffer<float>& buffer) noexcept
    {
        if (! active)
            return;

        const int numChannels = juce::jmin(buffer.getNumChannels(), input.getNumChannels());
        const int numSamples = juce::jmin(buffer.getNumSamples(), input.getNumSamples());
        if (! inputShare.isSmoothing())
        {
            for (int ch = 0; ch < numChannels; ++ch)
                buffer.copyFrom(ch, 0, input, ch, 0, numSamples);
            return;
        }
        for (int i = 0; i < numSamples; ++i)
        {
            const float share = inputShare.getNextValue();
            for (int ch = 0; ch < numChannels; ++ch)
            {
                auto& sample = buffer.getWritePointer(ch)[i];
                sample += (input.getReadPointer(ch)[i] - sample) * share;
            }
        }
    }

private:
    juce::AudioBuffer<float> input;
    juce::LinearSmoothedValue<float> inputShare { 0.0f }; // 0 = 本体の音、1 = 入力の音
    bool active = false;                                  // このブロックで入力の音を使うか
};

} // namespace audioutil
