// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
// Web デモの DSP（wasm/src、JUCE を使わない移植）がプラグインと同じ音を出すこと。
#include "TestKit.h"
#include "ParameterIDs.h"
#include "dsp_engine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace testkit;

TEST_CASE("The web demo sounds like the plugin", "[web-demo]")
{
    const double sampleRate = 48000.0;
    const int numSamples = 48000;
    const auto input = noise(0.0, numSamples);

    for (int seed = 1; seed <= 24; ++seed)
    {
        const auto processor = makeProcessor();
        zc_wasm::DspEngine demo;
        demo.prepare(sampleRate, 128);

        juce::Random random(seed);
        const auto pick = [&](const juce::ParameterID& id)
        {
            parameter(*processor, id.getParamID()).setValueNotifyingHost(random.nextFloat());
            return getParameter(*processor, id.getParamID());
        };
        demo.setThresholdDb(pick(zc::id::THRESHOLD));
        demo.setRatio(pick(zc::id::RATIO));
        demo.setKneeDb(pick(zc::id::KNEE_DB));
        demo.setAttackMs(pick(zc::id::ATTACK_MS));
        demo.setReleaseMs(pick(zc::id::RELEASE_MS));
        demo.setAutoMakeup(pick(zc::id::AUTO_MAKEUP) > 0.5f);
        setParameter(*processor, zc::id::OUTPUT_GAIN.getParamID(), -6.0f);
        demo.setOutputGainDb(-6.0f);
        setParameter(*processor, zc::id::MODE.getParamID(), static_cast<float>(seed % 4));
        demo.setMode(seed % 4);

        demo.loadSource(input.getReadPointer(0), input.getReadPointer(1), numSamples, sampleRate);
        demo.setPlaying(true);
        Buffer fromDemo(2, numSamples);
        for (int start = 0; start < numSamples; start += 128)
            demo.processBlock(fromDemo.getWritePointer(0, start), fromDemo.getWritePointer(1, start),
                              std::min(128, numSamples - start));

        INFO("seed " << seed << ", mode " << seed % 4);
        CHECK(maxDifference(prepareAndRender(*processor, input, sampleRate), fromDemo) < 1.0e-4);
    }
}
