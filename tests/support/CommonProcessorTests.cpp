// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
// どの製品でも成り立つべき、ホストから見たプラグインの振る舞い（製品共通・同一内容）。
// 製品ごとの違いは ProductConfig.h に書く。
#include "TestKit.h"
#include "ProductConfig.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <limits>

using namespace testkit;

namespace
{
std::vector<juce::RangedAudioParameter*> rangedParameters(juce::AudioProcessor& processor)
{
    std::vector<juce::RangedAudioParameter*> result;
    for (auto* p : processor.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(p);
        REQUIRE(ranged != nullptr);
        result.push_back(ranged);
    }
    return result;
}

bool isSavedParameter(const juce::RangedAudioParameter& p)
{
    const auto& notSaved = product::kParametersNotSaved;
    return std::find(notSaved.begin(), notSaved.end(), p.paramID) == notSaved.end();
}

// 有効数字 4 桁（末尾の 0 は付けない）。%g だけだと、丸めた結果の末尾の 0 を macOS では残すことがある
//  （15005 が 1.5e+04 ではなく 1.500e+04）。どの OS でも同じになるよう、いったん 0 を全部付けてから取る
juce::String shortNumber(float value)
{
    const auto text = juce::String::formatted("%#.4g", static_cast<double>(value));
    const auto digits = text.upToFirstOccurrenceOf("e", false, false);
    return digits.trimCharactersAtEnd("0").trimCharactersAtEnd(".") + text.substring(digits.length());
}

// 1 行 1 パラメータ。並び順も含めて、保存済みのセッションとオートメーションが頼りにしているもの全部
juce::StringArray describeParameters(juce::AudioProcessor& processor)
{
    juce::StringArray lines;
    for (auto* p : rangedParameters(processor))
    {
        juce::StringArray values;
        for (const float norm : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
            values.add(shortNumber(p->convertFrom0to1(norm)));
        juce::String line;
        line << p->paramID << " | " << p->getName(64) << " | " << p->getLabel()
             << " | default " << shortNumber(p->convertFrom0to1(p->getDefaultValue()))
             << " | 0..1: " << values.joinIntoString(" ")
             << " | " << (p->isAutomatable() ? "automatable" : "not automatable") << (p->isMetaParameter() ? ", meta" : "");
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*>(p))
            line << " | " << choice->choices.joinIntoString(", ");
        lines.add(line);
    }
    return lines;
}

juce::MemoryBlock saveState(juce::AudioProcessor& processor)
{
    juce::MemoryBlock data;
    processor.getStateInformation(data);
    return data;
}

void restoreState(juce::AudioProcessor& processor, const juce::MemoryBlock& data)
{
    processor.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
}

void randomiseParameters(juce::AudioProcessor& processor, int seed)
{
    juce::Random random(seed);
    for (auto* p : rangedParameters(processor))
        p->setValueNotifyingHost(p->convertTo0to1(p->convertFrom0to1(random.nextFloat())));
}
} // namespace

// パラメータの ID・順番・範囲・既定値・選択肢が変わると、利用者の保存済みセッションやオートメーションが壊れる。
//  意図した変更なら、環境変数 UPDATE_PARAMETER_SNAPSHOT=1 を付けてテストを 1 回実行し、差分をコミットする。
TEST_CASE("Parameters match tests/parameters.txt", "[processor][snapshot]")
{
    const juce::File file(juce::String::fromUTF8(TESTS_SOURCE_DIR "/parameters.txt"));
    const auto processor = makeProcessor();
    const auto actual = describeParameters(*processor);

    if (juce::SystemStats::getEnvironmentVariable("UPDATE_PARAMETER_SNAPSHOT", {}) == "1")
        REQUIRE(file.replaceWithText(actual.joinIntoString("\n") + "\n", false, false, "\n"));

    juce::StringArray expected;
    expected.addLines(file.loadFileAsString());
    expected.removeEmptyStrings();
    CHECK(actual.size() == expected.size());
    for (int i = 0; i < std::min(actual.size(), expected.size()); ++i)
        CHECK(actual[i] == expected[i]);
}

TEST_CASE("Saved state restores every parameter", "[processor][state]")
{
    for (int seed = 1; seed <= 20; ++seed)
    {
        const auto original = makeProcessor();
        randomiseParameters(*original, seed);
        const auto restored = makeProcessor();
        restoreState(*restored, saveState(*original));

        for (auto* p : rangedParameters(*original))
        {
            if (! isSavedParameter(*p))
                continue;
            INFO("seed " << seed << ", " << p->paramID);
            CHECK_THAT(parameter(*restored, p->paramID).getValue(), Catch::Matchers::WithinAbs(p->getValue(), 1.0e-4));
        }
    }
}

// 古い版のセッション: 後から足したパラメータは入っていない。既定値のまま読めること
TEST_CASE("State without a newer parameter keeps its default", "[processor][state]")
{
    const auto original = makeProcessor();
    randomiseParameters(*original, 7);
    const auto data = saveState(*original);

    for (auto* missing : rangedParameters(*original))
    {
        if (! isSavedParameter(*missing))
            continue;
        const auto xml = juce::AudioProcessor::getXmlFromBinary(data.getData(), static_cast<int>(data.getSize()));
        REQUIRE(xml != nullptr);
        // 製品によって、パラメータはルート直下か、その子ノードの中にある
        bool removed = false;
        const auto removeFrom = [&](juce::XmlElement& parent)
        {
            if (auto* child = parent.getChildByAttribute("id", missing->paramID); child != nullptr && child->hasTagName("PARAM"))
            {
                parent.removeChildElement(child, true);
                removed = true;
            }
        };
        removeFrom(*xml);
        for (auto* child : xml->getChildIterator())
            removeFrom(*child);
        REQUIRE(removed);

        juce::MemoryBlock older;
        juce::AudioProcessor::copyXmlToBinary(*xml, older);
        const auto restored = makeProcessor();
        restoreState(*restored, older);
        INFO(missing->paramID);
        CHECK_THAT(parameter(*restored, missing->paramID).getValue(),
                   Catch::Matchers::WithinAbs(missing->getDefaultValue(), 1.0e-4));
    }
}

TEST_CASE("Broken state is ignored", "[processor][state]")
{
    const auto reference = makeProcessor();
    const auto check = [&](const void* data, int size)
    {
        const auto processor = makeProcessor();
        processor->setStateInformation(data, size);
        for (auto* p : rangedParameters(*reference))
            CHECK(parameter(*processor, p->paramID).getValue() == p->getValue());
    };

    check(nullptr, 0);
    check("not a plugin state", 18);

    juce::MemoryBlock otherPlugin;
    juce::AudioProcessor::copyXmlToBinary(juce::XmlElement("SomeOtherPlugin"), otherPlugin);
    check(otherPlugin.getData(), static_cast<int>(otherPlugin.getSize()));

    const auto modified = makeProcessor();
    randomiseParameters(*modified, 3);
    const auto state = saveState(*modified);
    check(state.getData(), static_cast<int>(state.getSize() / 2));
}

TEST_CASE("Bus layouts: the ones the product supports, and no others", "[processor]")
{
    const auto processor = makeProcessor();
    const auto accepts = [&](const juce::AudioChannelSet& in, const juce::AudioChannelSet& out)
    {
        auto layout = processor->getBusesLayout();
        layout.inputBuses.getReference(0) = in;
        layout.outputBuses.getReference(0) = out;
        return processor->checkBusesLayoutSupported(layout);
    };
    const auto mono = juce::AudioChannelSet::mono();
    const auto stereo = juce::AudioChannelSet::stereo();
    const auto surround = juce::AudioChannelSet::create5point1();

    CHECK(accepts(stereo, stereo));
    CHECK(accepts(mono, mono) == product::kSupportsMono);
    CHECK_FALSE(accepts(mono, stereo));
    CHECK_FALSE(accepts(surround, surround));
}

TEST_CASE("The plugin adds no latency", "[processor]")
{
    const auto processor = makeProcessor();
    for (const double sampleRate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        processor->setRateAndBufferSizeDetails(sampleRate, 512);
        processor->prepareToPlay(sampleRate, 512);
        CHECK(processor->getLatencySamples() == 0);
    }
}

// ホストは約束より大きい・小さい・空のブロックを渡してくることがある。落ちず、有限の値を返すこと
TEST_CASE("Any sample rate and block size gives finite audio", "[processor][audio]")
{
    for (const double sampleRate : { 22050.0, 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        const auto processor = makeProcessor();
        randomiseParameters(*processor, static_cast<int>(sampleRate));
        processor->setRateAndBufferSizeDetails(sampleRate, 256);
        processor->prepareToPlay(sampleRate, 256);
        const auto input = noise(0.0, 4096, processor->getMainBusNumInputChannels());
        for (const int blockSize : { 1, 17, 256, 1024, 4096 })
        {
            INFO(sampleRate << " Hz, blocks of " << blockSize);
            CHECK(allFinite(render(*processor, input, blockSize)));
        }
        Buffer empty(std::max(processor->getTotalNumInputChannels(), processor->getTotalNumOutputChannels()), 0);
        juce::MidiBuffer midi;
        processor->processBlock(empty, midi);
        processor->releaseResources();
    }
}

TEST_CASE("The block size does not change the sound", "[processor][audio]")
{
    const auto renderWith = [](int blockSize)
    {
        const auto processor = makeProcessor();
        randomiseParameters(*processor, 11);
        product::prepareForRendering(*processor);
        setParameter(*processor, "BYPASS", 0.0f);
        return prepareAndRender(*processor, noise(-6.0, 12000, processor->getMainBusNumInputChannels()), 48000.0, blockSize);
    };
    const auto reference = renderWith(480);
    for (const int blockSize : { 32, 441, 4096 })
    {
        INFO("blocks of " << blockSize);
        CHECK(maxDifference(reference, renderWith(blockSize)) < 1.0e-5);
    }
}

// 上流のプラグインが NaN / Inf を 1 サンプル出しても、その後の音が壊れたままにならないこと
TEST_CASE("The sound recovers from NaN and infinity in the input", "[processor][audio]")
{
    if (! product::kSanitisesInput)
        SKIP("the input goes straight to the output in this product");

    for (const float bypass : { 0.0f, 1.0f })
    {
        INFO("BYPASS " << bypass);
        const auto processor = makeProcessor();
        auto input = noise(-12.0, 48000, processor->getMainBusNumInputChannels());
        input.setSample(0, 1000, std::numeric_limits<float>::quiet_NaN());
        input.setSample(input.getNumChannels() - 1, 2000, std::numeric_limits<float>::infinity());
        input.setSample(0, 3000, -std::numeric_limits<float>::infinity());
        randomiseParameters(*processor, 5);
        setParameter(*processor, "BYPASS", bypass);
        CHECK(allFinite(prepareAndRender(*processor, input, 48000.0)));
    }
}

// ---- バイパス ----

namespace
{
const juce::String kBypass { "BYPASS" };

Buffer slice(const Buffer& source, int start, int numSamples)
{
    Buffer part(source.getNumChannels(), numSamples);
    for (int ch = 0; ch < source.getNumChannels(); ++ch)
        part.copyFrom(ch, 0, source, ch, start, numSamples);
    return part;
}

// どのサンプルも a と b の間にあるか（float の丸めの分だけ許す。a か b が大きいほど丸めも大きい）
bool liesBetween(const Buffer& sound, const Buffer& a, const Buffer& b)
{
    for (int ch = 0; ch < sound.getNumChannels(); ++ch)
        for (int i = 0; i < sound.getNumSamples(); ++i)
        {
            const float x = a.getSample(ch, i), y = b.getSample(ch, i), s = sound.getSample(ch, i);
            const float rounding = 1.0e-6f * std::max({ 1.0f, std::abs(x), std::abs(y) });
            if (s < std::min(x, y) - rounding || s > std::max(x, y) + rounding)
                return false;
        }
    return true;
}
} // namespace

// DAW のバイパスとスマホのバイパスボタンが、同じパラメータを動かすこと
TEST_CASE("The host's bypass is the BYPASS parameter", "[processor][bypass]")
{
    const auto processor = makeProcessor();
    CHECK(processor->getBypassParameter() == &parameter(*processor, kBypass));
    CHECK(getParameter(*processor, kBypass) == 0.0f);
}

TEST_CASE("Bypassed, the input comes out untouched", "[processor][bypass]")
{
    for (int seed = 1; seed <= 10; ++seed)
    {
        const auto processor = makeProcessor();
        randomiseParameters(*processor, seed);
        setParameter(*processor, kBypass, 1.0f);
        const auto input = noise(-3.0, 24000, processor->getMainBusNumInputChannels());
        INFO("seed " << seed);
        CHECK(identical(prepareAndRender(*processor, input, 48000.0), input));
        CHECK(identical(render(*processor, input, 4096), input)); // 約束（512）より長いブロック
    }
}

// 切り替えの間は 2 つの音の中間だけが出て（プチッと鳴らない）、外したあとは、ずっと動いていたのと同じ音に戻ること
TEST_CASE("Switching the bypass fades, and the sound comes back as if it had never been bypassed", "[processor][bypass]")
{
    constexpr int kFade = 480; // 10 ms
    for (int seed = 1; seed <= 10; ++seed)
    {
        INFO("seed " << seed);
        const auto make = [seed]
        {
            auto processor = makeProcessor();
            randomiseParameters(*processor, seed);
            product::prepareForRendering(*processor);
            setParameter(*processor, kBypass, 0.0f);
            return processor;
        };
        const auto reference = make();
        const auto input = noise(-6.0, 48000, reference->getMainBusNumInputChannels());
        const auto processed = prepareAndRender(*reference, input, 48000.0, 480);

        const auto processor = make();
        CHECK(identical(prepareAndRender(*processor, slice(input, 0, 9600), 48000.0, 480), slice(processed, 0, 9600)));

        setParameter(*processor, kBypass, 1.0f);
        const auto bypassed = render(*processor, slice(input, 9600, 14400), 480);
        CHECK(liesBetween(slice(bypassed, 0, kFade), slice(input, 9600, kFade), slice(processed, 9600, kFade)));
        CHECK(identical(slice(bypassed, kFade, 14400 - kFade), slice(input, 9600 + kFade, 14400 - kFade)));

        setParameter(*processor, kBypass, 0.0f);
        const auto back = render(*processor, slice(input, 24000, 24000), 480);
        CHECK(liesBetween(slice(back, 0, kFade), slice(input, 24000, kFade), slice(processed, 24000, kFade)));
        CHECK(identical(slice(back, kFade, 24000 - kFade), slice(processed, 24000 + kFade, 24000 - kFade)));
    }
}
