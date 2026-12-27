// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_core/juce_core.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <memory>
#include <vector>

#include "ParameterIDs.h"
#include "dsp/Compressor.h"
#include "dsp/DetectorFilter.h"
#include "dsp/MomentaryProcessor.h"
#include "util/BypassSwitch.h"

#if ZEROCOMP_ENABLE_REMOTE
 #include "remote/ZeroCompRemote.h"
#endif

class ZeroCompAudioProcessor : public juce::AudioProcessor
{
public:
    ZeroCompAudioProcessor();
    ~ZeroCompAudioProcessor() override;

    const juce::String getName() const override;
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const juce::AudioProcessor::BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    bool hasEditor() const override;
    juce::AudioProcessorEditor* createEditor() override;

    double getTailLengthSeconds() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int) override;
    const juce::String getProgramName(int) override;
    void changeProgramName(int, const juce::String&) override;
    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;
    void updateTrackProperties(const TrackProperties& properties) override;
    // DAW のバイパスとスマホのバイパスボタンが、同じ BYPASS パラメータを動かすようにする
    juce::AudioProcessorParameter* getBypassParameter() const override;

    juce::AudioProcessorValueTreeState& getState() { return parameters; }

    // メーター値（区間最大の蓄積用。UI タイマーで読み取る）
    std::atomic<float> inPeakAccumL { 0.0f };
    std::atomic<float> inPeakAccumR { 0.0f };
    std::atomic<float> outPeakAccumL{ 0.0f };
    std::atomic<float> outPeakAccumR{ 0.0f };
    std::atomic<float> minGainAccum { 1.0f };  // 区間最小ゲイン = 最大リダクション

    std::atomic<float> inRmsAccumL { 0.0f };
    std::atomic<float> inRmsAccumR { 0.0f };
    std::atomic<float> outRmsAccumL{ 0.0f };
    std::atomic<float> outRmsAccumR{ 0.0f };

    zc::dsp::MomentaryProcessor inputMomentary;
    zc::dsp::MomentaryProcessor outputMomentary;

    // ================= Waveform display (Pro-L / Pro-C 風オシロ表示) =================
    //  - 入力側の |L|,|R| マージ済みサンプルを slice（約 200 Hz）単位にダウンサンプルし、
    //    per-sample gain（Compressor から取得）の slice 内最小値と一緒にリングバッファへ push。
    //  - audio → UI は AbstractFifo で wait-free に受け渡し。
    //  - 5〜7 秒表示でも余裕を持つため 2048 slot（200Hz × ~10s）。
    static constexpr int kWaveformFifoSize   = 2048;
    static constexpr double kWaveformSliceHz = 200.0;
    juce::AbstractFifo waveformFifo{ kWaveformFifoSize };
    std::vector<float> waveformPeakBuffer;      // size = kWaveformFifoSize
    std::vector<float> waveformMinGainBuffer;   // size = kWaveformFifoSize
    int   waveformSliceSize         = 220;      // prepare 時に sampleRate/200 で設定
    int   waveformSliceSampleCount  = 0;        // audio thread のみ
    float waveformSlicePeakAccum    = 0.0f;     // audio thread のみ
    float waveformSliceMinGainAccum = 1.0f;     // audio thread のみ

    // UI 側が slice rate を描画スケールに使う（ほぼ 200 Hz 固定だが念のため）
    std::atomic<float> waveformSliceHz{ static_cast<float>(kWaveformSliceHz) };

    // audio thread から呼ばれる：1 サンプル相当の入力ピーク / per-sample gain を slice に積む。
    void pushWaveformSample(float absPeakSample, float perSampleGainLin) noexcept;

    // processBlock で使うスクラッチ（compressor の per-sample gain を受ける）。
    //  prepare で maxBlockSize ぶん事前確保、processBlock 中は追加 alloc しない。
    std::vector<float> waveformGainScratch;

    // ---- スマホリモート用の 2 本目の slice 読み口 ----
    //  waveformFifo は Editor が読むと空になるので、リモート（JmRemote）には別の FIFO で同じ slice を渡す。
    //  audio thread はリモートがメーターを受信している間だけ書く。バッファは生成時に確保する。
    //  どちらもメッセージスレッドから呼ぶ。
    void setRemoteWaveformEnabled(bool enabled) noexcept;
    /// 溜まった slice を古い順に最大 maxSlices 個読む（peak はリニア振幅、grDb は 0 以上の dB）。
    ///  溜まりすぎていたら古い分を捨てて、表示が遅れないようにする。読んだ個数を返す
    int readRemoteWaveform(float* peaks, float* grDbs, int maxSlices) noexcept;

    // ================= 共有メータースナップショット =================
    //  inPeakAccum* / inRmsAccum* / minGainAccum は「読むたびに減衰を進める」区間最大なので、
    //  読み手（Editor とスマホリモート）が増えても減衰の速さが変わらないよう、Processor の 60Hz
    //  タイマーだけが読み、結果を全員で共有する。タイマーは読み手がいる間だけ動く
    //  （acquire / release の参照カウント。メッセージスレッドから呼ぶ）。値はリニア。
    struct MeterSnapshot
    {
        float inPeakL = 0.0f, inPeakR = 0.0f, outPeakL = 0.0f, outPeakR = 0.0f;
        float inRmsL = 0.0f, inRmsR = 0.0f, outRmsL = 0.0f, outRmsR = 0.0f;
        float minGainLin = 1.0f;
    };
    void acquireMeterSnapshot();
    void releaseMeterSnapshot();
    MeterSnapshot getMeterSnapshot() const noexcept;

    // スマホリモート（JmRemote）。リモート機能なしのビルドでも Editor が同じ API で扱えるようにする。
    struct RemoteInfo
    {
        bool available = false; // このビルドにリモート機能が入っているか（ZEROCOMP_ENABLE_REMOTE）
        bool enabled = false;   // 利用者が OFF にしていない（JmRemote Hub が動いていれば自動でつながる）
        bool running = false;   // ハブを見つけて接続処理が動いている
        bool connected = false; // ハブに登録済み
        juce::String status { "Off" };
    };
    RemoteInfo getRemoteInfo() const;
    // Editor の Remote ボタン（メッセージスレッド）
    void setRemoteEnabled(bool enabled);
    // スマホで Identify が押されたら一度だけ true（Editor が枠を点滅させる）
    bool consumeRemoteIdentifyRequest();
#if ZEROCOMP_ENABLE_REMOTE
    // スマホの Identify でエディタが閉じていたら、DAW に開くよう頼む（VST3。CLAP は接続部品が直接頼む）
    juce::VST3ClientExtensions* getVST3ClientExtensions() override;
#endif
    // JmRemote Hub が動いているか（ユーザー専用の hub.json を読むだけ）。Remote ボタンを押したときに使う
    bool isRemoteHubRunning() const;

private:
    // スマホリモート用 slice FIFO（setRemoteWaveformEnabled / readRemoteWaveform）
    juce::AbstractFifo remoteWaveformFifo{ kWaveformFifoSize };
    std::vector<float> remoteWaveformPeakBuffer    = std::vector<float>(kWaveformFifoSize, 0.0f);
    std::vector<float> remoteWaveformMinGainBuffer = std::vector<float>(kWaveformFifoSize, 1.0f);
    std::atomic<bool> remoteWaveformEnabled{ false };

    // 共有メータースナップショット（acquireMeterSnapshot 参照）
    void updateMeterSnapshot();
    int meterSnapshotUsers = 0; // メッセージスレッド専用
    std::atomic<float> snapInPeakL{ 0.0f }, snapInPeakR{ 0.0f }, snapOutPeakL{ 0.0f }, snapOutPeakR{ 0.0f };
    std::atomic<float> snapInRmsL{ 0.0f }, snapInRmsR{ 0.0f }, snapOutRmsL{ 0.0f }, snapOutRmsR{ 0.0f };
    std::atomic<float> snapMinGain{ 1.0f };
    juce::TimedCallback meterSnapshotTimer{ [this] { updateMeterSnapshot(); } };

#if ZEROCOMP_ENABLE_REMOTE
    // 最後に宣言し、デストラクタの最初に破棄する（通信スレッドを止めてから他のメンバーが消えるように）
    std::unique_ptr<jmremote::JuceRemoteSession> remote;
#endif

    juce::AudioProcessorValueTreeState parameters;
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    audioutil::BypassSwitch bypassSwitch; // audio thread のみ（prepare を除く）

    zc::dsp::Compressor compressor;
    // 検出（外部サイドチェイン）信号に掛ける HPF/LPF。SIDECHAIN ON かつ SC バス接続時のみ適用。
    zc::dsp::DetectorFilter detectorFilter;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ZeroCompAudioProcessor)
};
