// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
#include "TestKit.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>

namespace testkit
{
std::unique_ptr<juce::AudioProcessor> makeProcessor()
{
    return std::unique_ptr<juce::AudioProcessor>(createPluginFilter());
}

juce::RangedAudioParameter& parameter(juce::AudioProcessor& processor, const juce::String& id)
{
    for (auto* p : processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(p))
            if (ranged->paramID == id)
                return *ranged;
    FAIL("no such parameter: " << id);
    throw std::runtime_error("unreachable");
}

void setParameter(juce::AudioProcessor& processor, const juce::String& id, float value)
{
    auto& p = parameter(processor, id);
    p.setValueNotifyingHost(p.convertTo0to1(value));
}

float getParameter(juce::AudioProcessor& processor, const juce::String& id)
{
    auto& p = parameter(processor, id);
    return p.convertFrom0to1(p.getValue());
}

Buffer render(juce::AudioProcessor& processor, const Buffer& input, int blockSize, const Buffer* sidechain)
{
    const int numSamples = input.getNumSamples();
    const int mainIn = processor.getMainBusNumInputChannels();
    const int mainOut = processor.getMainBusNumOutputChannels();
    const int total = std::max(processor.getTotalNumInputChannels(), processor.getTotalNumOutputChannels());
    REQUIRE(input.getNumChannels() == mainIn);

    Buffer output(mainOut, numSamples);
    juce::MidiBuffer midi;
    for (int start = 0; start < numSamples; start += blockSize)
    {
        const int n = std::min(blockSize, numSamples - start);
        Buffer block(total, n);
        block.clear();
        for (int ch = 0; ch < mainIn; ++ch)
            block.copyFrom(ch, 0, input, ch, start, n);
        if (sidechain != nullptr)
            for (int ch = 0; ch < std::min(sidechain->getNumChannels(), processor.getTotalNumInputChannels() - mainIn); ++ch)
                block.copyFrom(mainIn + ch, 0, *sidechain, ch, start, n);
        processor.processBlock(block, midi);
        for (int ch = 0; ch < mainOut; ++ch)
            output.copyFrom(ch, start, block, ch, 0, n);
    }
    return output;
}

Buffer prepareAndRender(juce::AudioProcessor& processor, const Buffer& input, double sampleRate, int blockSize,
                        const Buffer* sidechain)
{
    processor.setRateAndBufferSizeDetails(sampleRate, blockSize);
    processor.prepareToPlay(sampleRate, blockSize);
    return render(processor, input, blockSize, sidechain);
}

float dbToGain(double db) { return static_cast<float>(std::pow(10.0, db / 20.0)); }
double gainToDb(double gain) { return gain > 0.0 ? 20.0 * std::log10(gain) : -std::numeric_limits<double>::infinity(); }

Buffer silence(int numSamples, int numChannels) { return constant(0.0f, numSamples, numChannels); }

Buffer constant(float value, int numSamples, int numChannels)
{
    Buffer b(numChannels, numSamples);
    for (int ch = 0; ch < numChannels; ++ch)
        juce::FloatVectorOperations::fill(b.getWritePointer(ch), value, numSamples);
    return b;
}

Buffer impulse(int numSamples, int numChannels)
{
    auto b = silence(numSamples, numChannels);
    for (int ch = 0; ch < numChannels; ++ch)
        b.setSample(ch, 0, 1.0f);
    return b;
}

Buffer sine(double sampleRate, double hz, double peak, int numSamples, int numChannels)
{
    Buffer b(numChannels, numSamples);
    const double gain = std::pow(10.0, peak / 20.0);
    for (int i = 0; i < numSamples; ++i)
    {
        const auto v = static_cast<float>(gain * std::sin(juce::MathConstants<double>::twoPi * hz * i / sampleRate));
        for (int ch = 0; ch < numChannels; ++ch)
            b.setSample(ch, i, v);
    }
    return b;
}

Buffer noise(double peak, int numSamples, int numChannels, int seed)
{
    Buffer b(numChannels, numSamples);
    juce::Random random(seed);
    const float gain = dbToGain(peak);
    for (int ch = 0; ch < numChannels; ++ch)
        for (int i = 0; i < numSamples; ++i)
            b.setSample(ch, i, gain * (random.nextFloat() * 2.0f - 1.0f));
    return b;
}

double peakDb(const Buffer& b, int startSample)
{
    return gainToDb(b.getMagnitude(startSample, b.getNumSamples() - startSample));
}

double peakDb(const Buffer& b, int channel, int startSample, int numSamples)
{
    return gainToDb(b.getMagnitude(channel, startSample, numSamples));
}

double rmsDb(const Buffer& b, int channel, int startSample)
{
    double sum = 0.0;
    for (int i = startSample; i < b.getNumSamples(); ++i)
        sum += static_cast<double>(b.getSample(channel, i)) * b.getSample(channel, i);
    return gainToDb(std::sqrt(sum / (b.getNumSamples() - startSample)));
}

static std::complex<double> correlate(const Buffer& b, int channel, double sampleRate, double hz, int start, int n)
{
    const double w = juce::MathConstants<double>::twoPi * hz / sampleRate;
    std::complex<double> sum;
    for (int i = 0; i < n; ++i)
        sum += static_cast<double>(b.getSample(channel, start + i)) * std::polar(1.0, -w * i);
    return sum;
}

double toneDb(const Buffer& b, int channel, double sampleRate, double hz, int startSample, int numSamples)
{
    return gainToDb(2.0 * std::abs(correlate(b, channel, sampleRate, hz, startSample, numSamples)) / numSamples);
}

double responseDb(const Buffer& ir, int channel, double sampleRate, double hz)
{
    return gainToDb(std::abs(correlate(ir, channel, sampleRate, hz, 0, ir.getNumSamples())));
}

bool allFinite(const Buffer& b)
{
    for (int ch = 0; ch < b.getNumChannels(); ++ch)
        for (int i = 0; i < b.getNumSamples(); ++i)
            if (! std::isfinite(b.getSample(ch, i)))
                return false;
    return true;
}

bool identical(const Buffer& a, const Buffer& b) { return maxDifference(a, b) == 0.0; }

double maxDifference(const Buffer& a, const Buffer& b)
{
    if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
        return std::numeric_limits<double>::infinity();
    double worst = 0.0;
    for (int ch = 0; ch < a.getNumChannels(); ++ch)
        for (int i = 0; i < a.getNumSamples(); ++i)
        {
            const double d = std::abs(static_cast<double>(a.getSample(ch, i)) - b.getSample(ch, i));
            if (! (d <= worst))
                worst = std::isfinite(d) ? d : std::numeric_limits<double>::infinity();
        }
    return worst;
}
} // namespace testkit
