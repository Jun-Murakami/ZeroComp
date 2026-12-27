// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Version.h"
#include "util/DiagnosticLog.h"

#include <cmath>
#include <algorithm>
#include <memory>
#include <vector>

namespace {
    inline void atomicMaxFloat(std::atomic<float>& slot, float candidate) noexcept
    {
        float prev = slot.load(std::memory_order_relaxed);
        while (candidate > prev &&
               !slot.compare_exchange_weak(prev, candidate,
                                           std::memory_order_acq_rel,
                                           std::memory_order_relaxed))
        { /* retry */ }
    }

    inline void atomicMinFloat(std::atomic<float>& slot, float candidate) noexcept
    {
        float prev = slot.load(std::memory_order_relaxed);
        while (candidate < prev &&
               !slot.compare_exchange_weak(prev, candidate,
                                           std::memory_order_acq_rel,
                                           std::memory_order_relaxed))
        { /* retry */ }
    }

    inline float sanitizeFinite(float v, float fallback = 0.0f) noexcept
    {
        return std::isfinite(v) ? v : fallback;
    }

    inline float clampFinite(float v, float lo, float hi, float fallback) noexcept
    {
        return juce::jlimit(lo, hi, sanitizeFinite(v, fallback));
    }

    inline void sanitizeBufferFinite(juce::AudioBuffer<float>& buffer, int numChannels, int numSamples) noexcept
    {
        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto* data = buffer.getWritePointer(ch);
            for (int i = 0; i < numSamples; ++i)
            {
                if (! std::isfinite(data[i]))
                    data[i] = 0.0f;
            }
        }
    }

    // SC フィルタの slope choice index (0..3) → dB/oct (6/12/18/24)。
    inline int scSlopeDbFromIndex(int idx) noexcept
    {
        static constexpr int kSlopes[] = { 6, 12, 18, 24 };
        return kSlopes[juce::jlimit(0, 3, idx)];
    }

    // 対数スキュー（等比マッピング）付き NormalisableRange を組み立てる。
    juce::NormalisableRange<float> makeLogRange(float start, float end, float interval = 0.0f)
    {
        return juce::NormalisableRange<float>(
            start, end,
            [](float a, float b, float t)  { return a * std::pow(b / a, t); },
            [](float a, float b, float v)  { return std::log(v / a) / std::log(b / a); },
            [interval](float a, float b, float v)
            {
                v = juce::jlimit(a, b, v);
                if (interval > 0.0f)
                    v = a * std::pow(b / a, std::round(std::log(v / a) / std::log(b / a) / interval) * interval);
                return v;
            });
    }
}

ZeroCompAudioProcessor::ZeroCompAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput ("Input",     juce::AudioChannelSet::stereo(), true)
                         .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)
                         .withOutput("Output",    juce::AudioChannelSet::stereo(), true)),
      parameters(*this, nullptr, juce::Identifier("ZeroComp"), createParameterLayout())
{
    // WebView 起動診断ログ + Linux 描画/起動緩和策（エディタ生成より前に実行）
    wvdiag::DiagnosticLog::install(ZEROCOMP_PRODUCT_NAME, ZEROCOMP_VERSION_STRING);

#if ZEROCOMP_ENABLE_REMOTE
    // 作るだけでは通信しない。読み込みから 1.5 秒たってから JmRemote Hub を探し、見つけたらつなぐ
    //  （プラグインスキャンで一瞬だけ作られるインスタンスはつながらない）。
    remote = std::make_unique<jmremote::JuceRemoteSession>(*this, parameters, zc::remote::makeProduct(*this));
#endif
}

ZeroCompAudioProcessor::~ZeroCompAudioProcessor()
{
#if ZEROCOMP_ENABLE_REMOTE
    remote.reset();
#endif
    meterSnapshotTimer.stopTimer();
}

void ZeroCompAudioProcessor::pushWaveformSample(float absPeakSample, float perSampleGainLin) noexcept
{
    if (absPeakSample > waveformSlicePeakAccum)
        waveformSlicePeakAccum = absPeakSample;
    if (perSampleGainLin < waveformSliceMinGainAccum)
        waveformSliceMinGainAccum = perSampleGainLin;

    if (++waveformSliceSampleCount >= waveformSliceSize)
    {
        // SPSC: 満杯時は黙って捨てる（30Hz で数十 slice しか消費しないため、2048 slot では現実にはあふれない）
        int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
        waveformFifo.prepareToWrite(1, start1, size1, start2, size2);
        if (size1 > 0)
        {
            waveformPeakBuffer   [static_cast<size_t>(start1)] = waveformSlicePeakAccum;
            waveformMinGainBuffer[static_cast<size_t>(start1)] = waveformSliceMinGainAccum;
            waveformFifo.finishedWrite(1);
        }
        // スマホリモート用の 2 本目（受信中だけ）。満杯なら同じく最新を捨てる
        if (remoteWaveformEnabled.load(std::memory_order_relaxed))
        {
            int r1 = 0, rs1 = 0, r2 = 0, rs2 = 0;
            remoteWaveformFifo.prepareToWrite(1, r1, rs1, r2, rs2);
            if (rs1 > 0)
            {
                remoteWaveformPeakBuffer   [static_cast<size_t>(r1)] = waveformSlicePeakAccum;
                remoteWaveformMinGainBuffer[static_cast<size_t>(r1)] = waveformSliceMinGainAccum;
                remoteWaveformFifo.finishedWrite(1);
            }
        }
        waveformSliceSampleCount  = 0;
        waveformSlicePeakAccum    = 0.0f;
        waveformSliceMinGainAccum = 1.0f;
    }
}

void ZeroCompAudioProcessor::setRemoteWaveformEnabled(bool enabled) noexcept
{
    if (enabled)
    {
        // 前回の受信の残りを読み捨ててから書き込みを始めてもらう（消費側の操作だけで済ませる）
        const int stale = remoteWaveformFifo.getNumReady();
        if (stale > 0)
        {
            int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
            remoteWaveformFifo.prepareToRead(stale, s1, n1, s2, n2);
            remoteWaveformFifo.finishedRead(n1 + n2);
        }
    }
    remoteWaveformEnabled.store(enabled, std::memory_order_relaxed);
}

int ZeroCompAudioProcessor::readRemoteWaveform(float* peaks, float* grDbs, int maxSlices) noexcept
{
    if (maxSlices <= 0)
        return 0;
    int ready = remoteWaveformFifo.getNumReady();
    // 受信が滞って溜まりすぎたら古い分を捨てる（スマホの表示を今に追いつかせる）
    if (ready > maxSlices * 3)
    {
        int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
        remoteWaveformFifo.prepareToRead(ready - maxSlices, s1, n1, s2, n2);
        remoteWaveformFifo.finishedRead(n1 + n2);
        ready = remoteWaveformFifo.getNumReady();
    }
    const int count = juce::jmin(ready, maxSlices);
    if (count <= 0)
        return 0;
    int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
    remoteWaveformFifo.prepareToRead(count, s1, n1, s2, n2);
    int out = 0;
    auto copy = [&](int start, int size)
    {
        for (int i = 0; i < size; ++i, ++out)
        {
            const auto idx = static_cast<size_t>(start + i);
            const float gLin = remoteWaveformMinGainBuffer[idx];
            peaks[out] = remoteWaveformPeakBuffer[idx];
            grDbs[out] = (gLin >= 1.0f) ? 0.0f : -juce::Decibels::gainToDecibels(gLin, -60.0f);
        }
    };
    copy(s1, n1);
    copy(s2, n2);
    remoteWaveformFifo.finishedRead(n1 + n2);
    return out;
}

void ZeroCompAudioProcessor::acquireMeterSnapshot()
{
    jassert(juce::MessageManager::existsAndIsCurrentThread());
    if (meterSnapshotUsers++ == 0)
        meterSnapshotTimer.startTimerHz(60);
}

void ZeroCompAudioProcessor::releaseMeterSnapshot()
{
    jassert(juce::MessageManager::existsAndIsCurrentThread());
    if (meterSnapshotUsers > 0 && --meterSnapshotUsers == 0)
        meterSnapshotTimer.stopTimer();
}

ZeroCompAudioProcessor::MeterSnapshot ZeroCompAudioProcessor::getMeterSnapshot() const noexcept
{
    MeterSnapshot s;
    s.inPeakL = snapInPeakL.load(std::memory_order_acquire);
    s.inPeakR = snapInPeakR.load(std::memory_order_acquire);
    s.outPeakL = snapOutPeakL.load(std::memory_order_acquire);
    s.outPeakR = snapOutPeakR.load(std::memory_order_acquire);
    s.inRmsL = snapInRmsL.load(std::memory_order_acquire);
    s.inRmsR = snapInRmsR.load(std::memory_order_acquire);
    s.outRmsL = snapOutRmsL.load(std::memory_order_acquire);
    s.outRmsR = snapOutRmsR.load(std::memory_order_acquire);
    s.minGainLin = snapMinGain.load(std::memory_order_acquire);
    return s;
}

void ZeroCompAudioProcessor::updateMeterSnapshot()
{
    // ここが区間最大の唯一の読み手（以前は Editor の timerCallback が読んでいた。係数も同じ）。
    //  60Hz で約 20 dB/sec のリリースカーブ相当。
    //  - Peak/RMS: processBlock が atomicMaxFloat で突き上げ、ここで毎フレーム係数を掛けて戻す。
    //  - GR:       1.0（リダクション無し）に向かってインバース減衰する。
    constexpr float kPeakDecay = 0.965f;
    constexpr float kRmsDecay  = 0.965f;
    constexpr float kGrDecay   = 0.965f;

    auto readAndDecayMax = [](std::atomic<float>& slot, float decay) noexcept
    {
        float cur = slot.load(std::memory_order_relaxed);
        float next = cur * decay;
        while (! slot.compare_exchange_weak(cur, next,
                                             std::memory_order_acq_rel,
                                             std::memory_order_relaxed))
            next = cur * decay;
        return cur;
    };

    auto readAndDecayTowardsOne = [](std::atomic<float>& slot, float decay) noexcept
    {
        float cur = slot.load(std::memory_order_relaxed);
        float next = 1.0f - (1.0f - cur) * decay;
        while (! slot.compare_exchange_weak(cur, next,
                                             std::memory_order_acq_rel,
                                             std::memory_order_relaxed))
            next = 1.0f - (1.0f - cur) * decay;
        return cur;
    };

    snapInPeakL.store(readAndDecayMax(inPeakAccumL, kPeakDecay), std::memory_order_release);
    snapInPeakR.store(readAndDecayMax(inPeakAccumR, kPeakDecay), std::memory_order_release);
    snapOutPeakL.store(readAndDecayMax(outPeakAccumL, kPeakDecay), std::memory_order_release);
    snapOutPeakR.store(readAndDecayMax(outPeakAccumR, kPeakDecay), std::memory_order_release);
    snapInRmsL.store(readAndDecayMax(inRmsAccumL, kRmsDecay), std::memory_order_release);
    snapInRmsR.store(readAndDecayMax(inRmsAccumR, kRmsDecay), std::memory_order_release);
    snapOutRmsL.store(readAndDecayMax(outRmsAccumL, kRmsDecay), std::memory_order_release);
    snapOutRmsR.store(readAndDecayMax(outRmsAccumR, kRmsDecay), std::memory_order_release);
    snapMinGain.store(readAndDecayTowardsOne(minGainAccum, kGrDecay), std::memory_order_release);
}

juce::AudioProcessorValueTreeState::ParameterLayout ZeroCompAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    // THRESHOLD: -80..0 dBFS（既定 0 = バイパス相当）
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        zc::id::THRESHOLD,
        "Threshold",
        juce::NormalisableRange<float>(-80.0f, 0.0f, 0.1f),
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")));

    // SIDECHAIN: bool。既定 OFF。ON 時のみ外部サイドチェイン入力（バス 1）を検出ソースにする。
    //  ホストのバス有効化挙動（Bitwig + CLAP は未接続でもバスを active 化する）に依存しないための明示トグル。
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        zc::id::SIDECHAIN,
        "Sidechain",
        false));

    // SC_HPF_HZ / SC_LPF_HZ: 検出（サイドチェイン）経路の帯域制限フィルタ。
    //  10..24000 Hz（log skew）。端の値（HPF=10 / LPF=24000）は OFF（バイパス）扱い。
    //  既定は両方 OFF。お互いの値を超えない制約は UI 側でクランプする（DSP は素直に適用）。
    //  log 変換は HorizontalParameter 側（valueToNorm/normToValue）で行うため、
    //  ここは plugin/Web 双方で「scaled 値 ⇔ 線形正規化」往復になる前提で makeLogRange を使う。
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        zc::id::SC_HPF_HZ,
        "SC HPF",
        makeLogRange(10.0f, 24000.0f),
        10.0f,
        juce::AudioParameterFloatAttributes().withLabel("Hz")));

    // SC_HPF_SLOPE: 6/12/18/24 dB/oct（Butterworth 次数）。既定 12。
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        zc::id::SC_HPF_SLOPE,
        "SC HPF Slope",
        juce::StringArray{ "6", "12", "18", "24" },
        1));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        zc::id::SC_LPF_HZ,
        "SC LPF",
        makeLogRange(10.0f, 24000.0f),
        24000.0f,
        juce::AudioParameterFloatAttributes().withLabel("Hz")));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        zc::id::SC_LPF_SLOPE,
        "SC LPF Slope",
        juce::StringArray{ "6", "12", "18", "24" },
        1));

    // RATIO: 1..100（log skew）
    //  内部は 1:1 〜 100:1 のリニア値。UI には "N:1" 表示を任せる。
    //  既定 1:1 = スルー相当（ユーザが明示的に動かすまでは圧縮しない）。
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        zc::id::RATIO,
        "Ratio",
        makeLogRange(1.0f, 100.0f),
        1.0f,
        juce::AudioParameterFloatAttributes().withLabel(":1")));

    // KNEE_DB: 0..24 dB（リニア）
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        zc::id::KNEE_DB,
        "Knee",
        juce::NormalisableRange<float>(0.0f, 24.0f, 0.1f),
        6.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")));

    // ATTACK_MS: 0.1..500 ms（log skew）
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        zc::id::ATTACK_MS,
        "Attack",
        makeLogRange(0.1f, 500.0f),
        10.0f,
        juce::AudioParameterFloatAttributes().withLabel("ms")));

    // RELEASE_MS: 0.1..2000 ms（log skew）
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        zc::id::RELEASE_MS,
        "Release",
        makeLogRange(0.1f, 2000.0f),
        100.0f,
        juce::AudioParameterFloatAttributes().withLabel("ms")));

    // OUTPUT_GAIN: -24..+24 dB
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        zc::id::OUTPUT_GAIN,
        "Output Gain",
        juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f),
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")));

    // AUTO_MAKEUP: bool。既定 OFF。ON 時は threshold/ratio から自動算出した makeup を適用。
    //  UI 側では Output Gain を無効表示にする。
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        zc::id::AUTO_MAKEUP,
        "Auto Makeup",
        false));

    // MODE: VCA(Clean) / Opto / FET / Vari-Mu
    //  いずれもゼロレイテンシー動作で、エンベロープ挙動 + 後段サチュレーションの切替。
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        zc::id::MODE,
        "Mode",
        juce::StringArray{ "VCA", "Opto", "FET", "Vari-Mu" },
        0));

    // METERING_MODE: Peak / RMS / Momentary
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        zc::id::METERING_MODE,
        "Metering Mode",
        juce::StringArray{ "Peak", "RMS", "Momentary" },
        0));

    // DISPLAY_MODE: 中央表示を Metering（従来の IN/GR/OUT + Curve）or Waveform（Pro-L 風オシロ）で切替。
    //  UI のみの切替で DSP には影響しないが、プリセット保存・復帰を自然にするため APVTS で持つ。
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        zc::id::DISPLAY_MODE,
        "Display Mode",
        juce::StringArray{ "Metering", "Waveform" },
        0));

    // BYPASS: DAW のバイパスとスマホのバイパスボタン。
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        zc::id::BYPASS,
        "Bypass",
        false));

    return { params.begin(), params.end() };
}

const juce::String ZeroCompAudioProcessor::getName() const { return JucePlugin_Name; }
bool ZeroCompAudioProcessor::acceptsMidi() const           { return false; }
bool ZeroCompAudioProcessor::producesMidi() const          { return false; }
bool ZeroCompAudioProcessor::isMidiEffect() const          { return false; }
double ZeroCompAudioProcessor::getTailLengthSeconds() const{ return 0.0; }

int ZeroCompAudioProcessor::getNumPrograms() { return 1; }
int ZeroCompAudioProcessor::getCurrentProgram() { return 0; }
void ZeroCompAudioProcessor::setCurrentProgram(int) {}
const juce::String ZeroCompAudioProcessor::getProgramName(int) { return {}; }
void ZeroCompAudioProcessor::changeProgramName(int, const juce::String&) {}

juce::AudioProcessorParameter* ZeroCompAudioProcessor::getBypassParameter() const
{
    // LV2 では DAW のバイパスが別の口（lv2:enabled）で届き、ここで返したパラメータは毎ブロック上書きされて
    //  スマホから切り替えられない。返さなければ、DAW のバイパスは JUCE が、スマホのバイパスは processBlock が扱う
    if (wrapperType == wrapperType_LV2)
        return nullptr;
    return parameters.getParameter(zc::id::BYPASS.getParamID());
}

void ZeroCompAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    compressor.prepare(sampleRate, getTotalNumOutputChannels());
    bypassSwitch.prepare(sampleRate, getMainBusNumOutputChannels(), samplesPerBlock,
                         parameters.getRawParameterValue(zc::id::BYPASS.getParamID())->load() > 0.5f);

    if (auto* p = parameters.getRawParameterValue(zc::id::THRESHOLD.getParamID()))
        compressor.setThresholdDb(p->load());
    if (auto* p = parameters.getRawParameterValue(zc::id::RATIO.getParamID()))
        compressor.setRatio(p->load());
    if (auto* p = parameters.getRawParameterValue(zc::id::KNEE_DB.getParamID()))
        compressor.setKneeDb(p->load());
    if (auto* p = parameters.getRawParameterValue(zc::id::ATTACK_MS.getParamID()))
        compressor.setAttackMs(p->load());
    if (auto* p = parameters.getRawParameterValue(zc::id::RELEASE_MS.getParamID()))
        compressor.setReleaseMs(p->load());
    if (auto* p = parameters.getRawParameterValue(zc::id::MODE.getParamID()))
    {
        const int idx = juce::jlimit(0, 3, static_cast<int>(p->load() + 0.5f));
        compressor.setMode(static_cast<zc::dsp::Compressor::Mode>(idx));
    }

    // 検出フィルタ（SC HPF/LPF）。検出ソースはモノ/ステレオどちらもあり得るので 2ch ぶん用意。
    detectorFilter.prepare(sampleRate, 2, samplesPerBlock);
    if (auto* p = parameters.getRawParameterValue(zc::id::SC_HPF_HZ.getParamID()))
    {
        const int slope = scSlopeDbFromIndex(static_cast<int>(
            parameters.getRawParameterValue(zc::id::SC_HPF_SLOPE.getParamID())->load() + 0.5f));
        detectorFilter.setHighPass(p->load(), slope);
    }
    if (auto* p = parameters.getRawParameterValue(zc::id::SC_LPF_HZ.getParamID()))
    {
        const int slope = scSlopeDbFromIndex(static_cast<int>(
            parameters.getRawParameterValue(zc::id::SC_LPF_SLOPE.getParamID())->load() + 0.5f));
        detectorFilter.setLowPass(p->load(), slope);
    }

    inputMomentary.prepareToPlay(sampleRate, samplesPerBlock);
    outputMomentary.prepareToPlay(sampleRate, samplesPerBlock);

    // 波形表示用リングバッファ準備
    const double sliceHz = kWaveformSliceHz;
    waveformSliceSize = juce::jmax(1, static_cast<int>(std::round(sampleRate / sliceHz)));
    waveformSliceHz.store(static_cast<float>(sampleRate / static_cast<double>(waveformSliceSize)),
                           std::memory_order_relaxed);
    if (static_cast<int>(waveformPeakBuffer.size()) != kWaveformFifoSize)
    {
        waveformPeakBuffer.assign(kWaveformFifoSize, 0.0f);
        waveformMinGainBuffer.assign(kWaveformFifoSize, 1.0f);
    }
    else
    {
        std::fill(waveformPeakBuffer.begin(), waveformPeakBuffer.end(), 0.0f);
        std::fill(waveformMinGainBuffer.begin(), waveformMinGainBuffer.end(), 1.0f);
    }
    waveformFifo.reset();
    waveformSliceSampleCount  = 0;
    waveformSlicePeakAccum    = 0.0f;
    waveformSliceMinGainAccum = 1.0f;

    // per-sample gain scratch（Compressor に渡す）
    waveformGainScratch.assign(static_cast<size_t>(samplesPerBlock), 1.0f);
}

void ZeroCompAudioProcessor::releaseResources()
{
    compressor.reset();
    detectorFilter.reset();
    inputMomentary.reset();
    outputMomentary.reset();
}

bool ZeroCompAudioProcessor::isBusesLayoutSupported(const juce::AudioProcessor::BusesLayout& layouts) const
{
    const auto& mainIn  = layouts.getMainInputChannelSet();
    const auto& mainOut = layouts.getMainOutputChannelSet();
    if (mainIn.isDisabled() || mainOut.isDisabled()) return false;
    if (mainIn != mainOut) return false;
    if (mainOut != juce::AudioChannelSet::mono()
        && mainOut != juce::AudioChannelSet::stereo())
        return false;

    // サイドチェイン入力（バス 1）はホスト側で ON/OFF。disabled / mono / stereo を許可。
    //  AAX は伝統的に mono key input、VST3/AU/CLAP は stereo もよく使う。
    if (layouts.inputBuses.size() > 1)
    {
        const auto& sc = layouts.inputBuses.getReference(1);
        if (! sc.isDisabled()
            && sc != juce::AudioChannelSet::mono()
            && sc != juce::AudioChannelSet::stereo())
            return false;
    }

    return true;
}

void ZeroCompAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& /*midi*/)
{
    juce::ScopedNoDenormals noDenormals;

    // メインバス（in/out 共有メモリ）とサイドチェインバスを分離。
    //  getBusBuffer は非所有 AudioBuffer を RVO で返すので alloc は発生しない。
    auto mainBuffer = getBusBuffer(buffer, false, 0);
    auto scBuffer   = getBusBuffer(buffer, true,  1);

    const int numChannels = mainBuffer.getNumChannels();
    const int numSamples  = mainBuffer.getNumSamples();
    if (numSamples <= 0 || numChannels <= 0) return;

    // サイドチェイン検出は明示トグル（SIDECHAIN パラメータ）で ON/OFF する。
    //  OFF: 常にメイン信号を検出ソースにする（内部検出 = 通常のコンプ）。
    //  ON : サイドチェインバスを検出ソースにする。未接続のときは scActive=false となり、
    //       compressor 側で無音検出にフォールバックする（= 一切コンプが掛からない）。
    const bool useSidechain = parameters.getRawParameterValue(zc::id::SIDECHAIN.getParamID())->load() > 0.5f;
    const bool scActive = useSidechain && scBuffer.getNumChannels() > 0;

    sanitizeBufferFinite(mainBuffer, numChannels, numSamples);
    if (scActive)
        sanitizeBufferFinite(scBuffer, scBuffer.getNumChannels(), numSamples);

    const bool bypassed = parameters.getRawParameterValue(zc::id::BYPASS.getParamID())->load() > 0.5f;
    bypassSwitch.captureInput(mainBuffer, getMainBusNumInputChannels(), bypassed);

    // SC 検出フィルタ（HPF/LPF）を更新し、SC が実際に有効なときだけ検出バッファに in-place 適用する。
    //  出力音声には掛けない（GR 検出ソースだけを帯域制限する）。端の値は DetectorFilter 側でバイパス。
    {
        const int hpSlope = scSlopeDbFromIndex(static_cast<int>(
            parameters.getRawParameterValue(zc::id::SC_HPF_SLOPE.getParamID())->load() + 0.5f));
        const int lpSlope = scSlopeDbFromIndex(static_cast<int>(
            parameters.getRawParameterValue(zc::id::SC_LPF_SLOPE.getParamID())->load() + 0.5f));
        detectorFilter.setHighPass(parameters.getRawParameterValue(zc::id::SC_HPF_HZ.getParamID())->load(), hpSlope);
        detectorFilter.setLowPass (parameters.getRawParameterValue(zc::id::SC_LPF_HZ.getParamID())->load(), lpSlope);
        if (scActive)
            detectorFilter.processBlock(scBuffer);
    }

    // --- パラメータ取得 ---
    const float thresholdDb = clampFinite(parameters.getRawParameterValue(zc::id::THRESHOLD.getParamID())->load(),   -80.0f, 0.0f,    0.0f);
    const float ratio       = clampFinite(parameters.getRawParameterValue(zc::id::RATIO.getParamID())->load(),         1.0f, 100.0f,  1.0f);
    const float kneeDb      = clampFinite(parameters.getRawParameterValue(zc::id::KNEE_DB.getParamID())->load(),       0.0f, 24.0f,   6.0f);
    const float attackMs    = clampFinite(parameters.getRawParameterValue(zc::id::ATTACK_MS.getParamID())->load(),     0.1f, 500.0f, 10.0f);
    const float releaseMs   = clampFinite(parameters.getRawParameterValue(zc::id::RELEASE_MS.getParamID())->load(),    0.1f, 2000.0f, 100.0f);
    const float outGainDb   = clampFinite(parameters.getRawParameterValue(zc::id::OUTPUT_GAIN.getParamID())->load(), -24.0f, 24.0f,   0.0f);
    const bool  autoMakeup  = parameters.getRawParameterValue(zc::id::AUTO_MAKEUP.getParamID())->load() > 0.5f;
    const int   modeIdx     = static_cast<int>(parameters.getRawParameterValue(zc::id::MODE.getParamID())->load() + 0.5f);

    compressor.setThresholdDb(thresholdDb);
    compressor.setRatio(ratio);
    compressor.setKneeDb(kneeDb);
    compressor.setAttackMs(attackMs);
    compressor.setReleaseMs(releaseMs);
    compressor.setMode(static_cast<zc::dsp::Compressor::Mode>(
        juce::jlimit(0, 3, modeIdx)));

    // --- 入力メータ（Peak + RMS）---
    //  波形表示用に入力サンプルの max(|L|,|R|) を事前に拾う（compressor が破壊する前）。
    //  waveformPeakSnapshot[i] = max(|L[i]|, |R[i]|)
    if (static_cast<int>(waveformGainScratch.size()) < numSamples)
        waveformGainScratch.resize(static_cast<size_t>(numSamples), 1.0f);
    // スクラッチを使って |L|,|R| の max もキャッシュ（compressor 後に gain と合わせて slice に流す）。
    //  per-sample gain scratch と同じサイズなので、末尾セクションに peak を置く必要はない。
    //  代わりに小さな静的配列はスタックを避けるため、別途 waveformGainScratch と同じ std::vector を使う発想もあるが、
    //  1 ブロックぶんの temp は stack-allocated VLA 風に扱うのが安全。ここでは thread-local buffer を使う。
    thread_local static std::vector<float> inputPeakPerSample;
    if (static_cast<int>(inputPeakPerSample.size()) < numSamples)
        inputPeakPerSample.resize(static_cast<size_t>(numSamples), 0.0f);

    {
        auto* l = mainBuffer.getReadPointer(0);
        auto* r = mainBuffer.getReadPointer(std::min(1, numChannels - 1));
        float peakL = 0.0f, peakR = 0.0f, sqL = 0.0f, sqR = 0.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            const float al = std::abs(l[i]);
            const float ar = std::abs(r[i]);
            peakL = std::max(peakL, al);
            peakR = std::max(peakR, ar);
            sqL += l[i] * l[i];
            sqR += r[i] * r[i];
            inputPeakPerSample[static_cast<size_t>(i)] = std::max(al, ar);
        }
        atomicMaxFloat(inPeakAccumL, peakL);
        atomicMaxFloat(inPeakAccumR, peakR);
        const float invN = 1.0f / static_cast<float>(numSamples);
        atomicMaxFloat(inRmsAccumL, std::sqrt(sqL * invN));
        atomicMaxFloat(inRmsAccumR, std::sqrt(sqR * invN));
    }
    inputMomentary.processBlock(mainBuffer);

    // --- コンプ本体 ---
    //  per-sample gain を scratch に取得して後段の波形 slice 集計に使う。
    //  （block-level の minGain を slice に流すと解像度が DAW のブロックサイズに依存してしまう）
    //  検出バッファは SC が実際に有効なときだけ渡す。useSidechain を末尾に渡すことで、SC ON でも
    //  未接続のときは compressor 側が無音検出にフォールバックする（= コンプ無し）。
    float* gainPerSample = waveformGainScratch.data();
    float minGain = compressor.processBlock(mainBuffer,
                                            scActive ? &scBuffer : nullptr,
                                            gainPerSample,
                                            useSidechain);
    // バイパス中に出る音には、リダクションが掛かっていない
    if (bypassed)
    {
        minGain = 1.0f;
        std::fill_n(gainPerSample, numSamples, 1.0f);
    }
    atomicMinFloat(minGainAccum, minGain);

    // 波形表示: 入力ピーク + per-sample gain を slice に流す。
    //  slice 内では peak の最大と gain の最小（= 最大リダクション）を集計する。
    for (int i = 0; i < numSamples; ++i)
        pushWaveformSample(inputPeakPerSample[static_cast<size_t>(i)], gainPerSample[i]);

    // --- 出力ゲイン / Auto Makeup ---
    //  Auto Makeup ON 時は threshold/ratio から自動算出した makeup を基本値として適用。
    //  formula: makeup_dB = -threshold * (1 - 1/ratio) * 0.5   （ハーフ補償）
    //    - フル補償だと 0 dBFS ピークがそのままピークに戻り出力が張り付くため、半分に抑える。
    //  さらに OUTPUT_GAIN をトリムとして加算する（Auto Makeup の上に ± 微調整ができる）。
    //  OFF 時は従来通り OUTPUT_GAIN のみ。
    const float autoMakeupDb = -thresholdDb * (1.0f - 1.0f / std::max(1.0f, ratio)) * 0.5f;
    const float effectiveGainDb = (autoMakeup ? autoMakeupDb : 0.0f) + outGainDb;
    const float outGainLin = std::pow(10.0f, effectiveGainDb / 20.0f);
    if (std::abs(outGainLin - 1.0f) > 1.0e-6f)
    {
        for (int ch = 0; ch < numChannels; ++ch)
            mainBuffer.applyGain(ch, 0, numSamples, outGainLin);
    }

    bypassSwitch.apply(mainBuffer);

    // --- 出力メータ（Peak + RMS）---
    {
        auto* l = mainBuffer.getReadPointer(0);
        auto* r = mainBuffer.getReadPointer(std::min(1, numChannels - 1));
        float peakL = 0.0f, peakR = 0.0f, sqL = 0.0f, sqR = 0.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            const float al = std::abs(l[i]);
            const float ar = std::abs(r[i]);
            peakL = std::max(peakL, al);
            peakR = std::max(peakR, ar);
            sqL += l[i] * l[i];
            sqR += r[i] * r[i];
        }
        atomicMaxFloat(outPeakAccumL, peakL);
        atomicMaxFloat(outPeakAccumR, peakR);
        const float invN = 1.0f / static_cast<float>(numSamples);
        atomicMaxFloat(outRmsAccumL, std::sqrt(sqL * invN));
        atomicMaxFloat(outRmsAccumR, std::sqrt(sqR * invN));
    }
    outputMomentary.processBlock(mainBuffer);
}

bool ZeroCompAudioProcessor::hasEditor() const { return true; }

juce::AudioProcessorEditor* ZeroCompAudioProcessor::createEditor()
{
    return new ZeroCompAudioProcessorEditor(*this);
}

void ZeroCompAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = parameters.copyState();
#if ZEROCOMP_ENABLE_REMOTE
    // スマホリモートのインスタンス ID と「利用者が OFF にした」を子ノード "Remote" に保存する
    remote->saveTo(state);
#endif
    if (auto xml = state.createXml())
        copyXmlToBinary(*xml, destData);
}

void ZeroCompAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary(data, sizeInBytes))
    {
        if (xml->hasTagName(parameters.state.getType()))
        {
            auto state = juce::ValueTree::fromXml(*xml);
#if ZEROCOMP_ENABLE_REMOTE
            remote->restoreFrom(state);
#endif
            // "Remote" はパラメータではないので APVTS の状態には入れない
            state.removeChild(state.getChildWithName("Remote"), nullptr);
            parameters.replaceState(state);
        }
    }
}

void ZeroCompAudioProcessor::updateTrackProperties(const TrackProperties& properties)
{
#if ZEROCOMP_ENABLE_REMOTE
    // DAW のトラック名と色をスマホの一覧に出す
    remote->setTrackProperties(properties);
#else
    juce::ignoreUnused(properties);
#endif
}

ZeroCompAudioProcessor::RemoteInfo ZeroCompAudioProcessor::getRemoteInfo() const
{
    RemoteInfo info;
#if ZEROCOMP_ENABLE_REMOTE
    const auto session = remote->info();
    info.available = true;
    info.enabled = session.enabled;
    info.running = session.running;
    info.connected = session.connected;
    info.status = juce::String(session.status);
#endif
    return info;
}

void ZeroCompAudioProcessor::setRemoteEnabled(bool enabled)
{
#if ZEROCOMP_ENABLE_REMOTE
    remote->setUserEnabled(enabled);
#else
    juce::ignoreUnused(enabled);
#endif
}

#if ZEROCOMP_ENABLE_REMOTE
juce::VST3ClientExtensions* ZeroCompAudioProcessor::getVST3ClientExtensions()
{
    return remote->vst3ClientExtensions();
}
#endif

bool ZeroCompAudioProcessor::consumeRemoteIdentifyRequest()
{
#if ZEROCOMP_ENABLE_REMOTE
    return remote->consumeIdentifyRequest();
#else
    return false;
#endif
}

bool ZeroCompAudioProcessor::isRemoteHubRunning() const
{
#if ZEROCOMP_ENABLE_REMOTE
    return jmremote::JuceRemoteSession::isHubRunning();
#else
    return false;
#endif
}


juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ZeroCompAudioProcessor();
}
