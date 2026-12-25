// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
// 共通テスト（support/CommonProcessorTests.cpp）に渡す、この製品の事情。
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <vector>

namespace product
{
inline constexpr bool kSupportsMono = true;
// 入力の NaN / Inf を取り除くか
inline constexpr bool kSanitisesInput = true;
// 再生中だけの値などで、保存しないパラメータの ID
inline const std::vector<juce::String> kParametersNotSaved {};
// 音を比べるテストの前に整えること（特になし）
inline void prepareForRendering(juce::AudioProcessor&) {}
} // namespace product
