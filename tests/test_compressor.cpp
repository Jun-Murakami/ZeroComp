// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
// コンプレッサーの静的カーブ、時定数、サイドチェイン。
#include "TestKit.h"
#include "ParameterIDs.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

using namespace testkit;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr double kRate = 48000.0;

struct Settings
{
    float thresholdDb = 0.0f, ratio = 1.0f, kneeDb = 0.0f, attackMs = 1.0f, releaseMs = 100.0f;
    int mode = 0; // 0=VCA / 1=Opto / 2=FET / 3=Vari-Mu
};

std::unique_ptr<juce::AudioProcessor> makeCompressor(const Settings& s)
{
    auto p = makeProcessor();
    setParameter(*p, zc::id::THRESHOLD.getParamID(), s.thresholdDb);
    setParameter(*p, zc::id::RATIO.getParamID(), s.ratio);
    setParameter(*p, zc::id::KNEE_DB.getParamID(), s.kneeDb);
    setParameter(*p, zc::id::ATTACK_MS.getParamID(), s.attackMs);
    setParameter(*p, zc::id::RELEASE_MS.getParamID(), s.releaseMs);
    setParameter(*p, zc::id::MODE.getParamID(), static_cast<float>(s.mode));
    return p;
}

void enableSidechainBus(juce::AudioProcessor& p)
{
    auto layout = p.getBusesLayout();
    layout.inputBuses.getReference(1) = juce::AudioChannelSet::stereo();
    REQUIRE(p.setBusesLayout(layout));
}

// 一定の音量が続いたときの、入力から出力までのゲイン（dB）
double steadyGainDb(const Settings& s, double levelDb)
{
    const auto p = makeCompressor(s);
    const auto output = prepareAndRender(*p, constant(dbToGain(levelDb), 48000), kRate);
    return gainToDb(output.getSample(0, 47999)) - levelDb;
}
} // namespace

TEST_CASE("A new instance does not change the sound", "[compressor]")
{
    const auto processor = makeProcessor();
    const auto input = noise(-1.0, 48000);
    CHECK(identical(prepareAndRender(*processor, input, kRate), input));
}

TEST_CASE("Hard knee: above the threshold the level rises by 1/ratio", "[compressor]")
{
    for (const float threshold : { -40.0f, -20.0f, -6.0f })
        for (const float ratio : { 2.0f, 4.0f, 100.0f })
            for (const double level : { -50.0, -30.0, -10.0, 0.0 })
            {
                INFO("threshold " << threshold << ", ratio " << ratio << ", level " << level);
                const double over = std::max(0.0, level - threshold);
                CHECK_THAT(steadyGainDb({ threshold, ratio }, level), WithinAbs(-over * (1.0 - 1.0 / ratio), 0.05));
            }
}

TEST_CASE("Soft knee: starts half a knee early and joins the hard curve", "[compressor]")
{
    const Settings s { -20.0f, 4.0f, 12.0f };
    CHECK_THAT(steadyGainDb(s, -26.5), WithinAbs(0.0, 0.02));
    // しきい値ちょうどでは slope * knee / 8
    CHECK_THAT(steadyGainDb(s, -20.0), WithinAbs(-0.75 * 12.0 / 8.0, 0.05));
    CHECK_THAT(steadyGainDb(s, -10.0), WithinAbs(-0.75 * 10.0, 0.05));
}

TEST_CASE("Attack and release are the time to get 63 % of the way", "[compressor]")
{
    const Settings s { -20.0f, 4.0f, 0.0f, 20.0f, 200.0f };
    const auto processor = makeCompressor(s);
    // 小さい音 0.5 秒 → 大きい音 1 秒（最大で 15 dB 下がる）→ 小さい音
    Buffer input(2, 48000 * 2);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < input.getNumSamples(); ++i)
            input.setSample(ch, i, i >= 24000 && i < 72000 ? 1.0f : 0.01f);
    const auto output = prepareAndRender(*processor, input, kRate);
    const auto reductionAt = [&](int i) { return -gainToDb(output.getSample(0, i) / input.getSample(0, i)); };

    CHECK_THAT(reductionAt(23999), WithinAbs(0.0, 0.01));
    CHECK_THAT(reductionAt(24000 + 960), WithinAbs(15.0 * (1.0 - std::exp(-1.0)), 0.1));
    CHECK_THAT(reductionAt(71999), WithinAbs(15.0, 0.05));
    CHECK_THAT(reductionAt(72000 + 9600), WithinAbs(15.0 * std::exp(-1.0), 0.1));
}

TEST_CASE("Both channels get the same gain", "[compressor]")
{
    const auto processor = makeCompressor({ -30.0f, 4.0f });
    auto input = constant(0.5f, 24000);
    for (int i = 0; i < input.getNumSamples(); ++i)
        input.setSample(1, i, 0.05f);
    const auto output = prepareAndRender(*processor, input, kRate);
    CHECK_THAT(output.getSample(1, 23999) / output.getSample(0, 23999), WithinAbs(0.1, 1.0e-4));
}

TEST_CASE("Every mode reduces a loud signal and never boosts it", "[compressor]")
{
    for (int mode = 0; mode < 4; ++mode)
    {
        INFO("mode " << mode);
        const auto processor = makeCompressor({ -30.0f, 4.0f, 6.0f, 5.0f, 80.0f, mode });
        const auto input = sine(kRate, 100.0, 0.0, 96000);
        const auto output = prepareAndRender(*processor, input, kRate);
        CHECK(peakDb(output, 48000) < -12.0);
        CHECK(peakDb(output, 48000) > -40.0);
    }
}

TEST_CASE("Auto makeup adds half of the reduction at 0 dBFS, output gain comes on top", "[compressor]")
{
    const auto processor = makeCompressor({ -20.0f, 4.0f });
    setParameter(*processor, zc::id::AUTO_MAKEUP.getParamID(), 1.0f);
    setParameter(*processor, zc::id::OUTPUT_GAIN.getParamID(), -2.0f);
    // しきい値より下の音には makeup とトリムだけがかかる
    const auto output = prepareAndRender(*processor, constant(dbToGain(-40.0), 24000), kRate);
    CHECK_THAT(gainToDb(output.getSample(0, 23999)), WithinAbs(-40.0 + 20.0 * 0.75 * 0.5 - 2.0, 0.05));
}

TEST_CASE("Sidechain: the other input decides, the main one is what gets reduced", "[compressor][sidechain]")
{
    const auto processor = makeCompressor({ -20.0f, 4.0f });
    enableSidechainBus(*processor);
    const auto quiet = constant(dbToGain(-40.0), 24000);
    const auto loud = constant(1.0f, 24000);

    // OFF のあいだは、サイドチェインに何が来ても無視する
    CHECK(identical(prepareAndRender(*processor, quiet, kRate, 512, &loud), quiet));

    setParameter(*processor, zc::id::SIDECHAIN.getParamID(), 1.0f);
    const auto ducked = prepareAndRender(*processor, quiet, kRate, 512, &loud);
    CHECK_THAT(gainToDb(ducked.getSample(0, 23999)), WithinAbs(-40.0 - 15.0, 0.05));
    // サイドチェインが無音なら、メインが大きくてもかからない
    CHECK(identical(prepareAndRender(*processor, loud, kRate, 512), loud));
}

TEST_CASE("Sidechain ON without a sidechain bus does not compress", "[compressor][sidechain]")
{
    const auto processor = makeCompressor({ -20.0f, 4.0f });
    setParameter(*processor, zc::id::SIDECHAIN.getParamID(), 1.0f);
    const auto loud = constant(1.0f, 24000);
    CHECK(identical(prepareAndRender(*processor, loud, kRate), loud));
}

TEST_CASE("Sidechain filters shape what is detected, not what is heard", "[compressor][sidechain]")
{
    const auto processor = makeCompressor({ -20.0f, 4.0f });
    enableSidechainBus(*processor);
    setParameter(*processor, zc::id::SIDECHAIN.getParamID(), 1.0f);
    setParameter(*processor, zc::id::SC_HPF_HZ.getParamID(), 1000.0f);
    setParameter(*processor, zc::id::SC_HPF_SLOPE.getParamID(), 3.0f); // 24 dB/oct
    const auto quiet = constant(dbToGain(-40.0), 48000);
    const auto low = sine(kRate, 50.0, 0.0, 48000);
    const auto high = sine(kRate, 5000.0, 0.0, 48000);
    CHECK_THAT(gainToDb(prepareAndRender(*processor, quiet, kRate, 512, &low).getSample(0, 47999)), WithinAbs(-40.0, 0.05));
    CHECK(gainToDb(prepareAndRender(*processor, quiet, kRate, 512, &high).getSample(0, 47999)) < -50.0);

    setParameter(*processor, zc::id::SC_HPF_HZ.getParamID(), 10.0f); // 端 = OFF
    setParameter(*processor, zc::id::SC_LPF_HZ.getParamID(), 200.0f);
    setParameter(*processor, zc::id::SC_LPF_SLOPE.getParamID(), 3.0f);
    CHECK(gainToDb(prepareAndRender(*processor, quiet, kRate, 512, &low).getSample(0, 47999)) < -50.0);
    CHECK_THAT(gainToDb(prepareAndRender(*processor, quiet, kRate, 512, &high).getSample(0, 47999)), WithinAbs(-40.0, 0.05));
}
