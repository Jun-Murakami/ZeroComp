// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <functional>
#include <memory>

namespace wvdiag
{

// WebView の起動を見張り、UI が出ないときに空の窓のまま放置せず原因と対処を表示する
// （全製品で同一のファイル。製品ごとの違いはコンストラクタ引数で受け取る）。
//
// 見ているのは次の 2 段階で、どちらも時間内に来なければ案内を表示し、遅れて来たら自動で消す:
//   1. ページの要求（pageRequested）… WebView が起動した証拠。
//   2. フロントの ready（frontendReady）… JS が動いた証拠。Web プロセスが途中で落ちると来ない。
//
// getResource() は webView の破棄中にも呼ばれうるので、エディタでは webView より前に宣言すること。
class WebViewStartupMonitor final : private juce::Timer,
                                    private juce::ComponentListener
{
public:
    using LogFunction = std::function<void(const juce::String&)>;

    WebViewStartupMonitor(juce::Component& editor, juce::Component& webView,
                          juce::String productName, juce::String version,
                          juce::File logDirectory, LogFunction log);
    ~WebViewStartupMonitor() override;

    // 最初の 1 回だけ記録する。どのスレッドから呼んでもよい。
    void pageRequested(const juce::String& url);
    void frontendReady();

private:
    class Notice;

    void timerCallback() override;
    void componentMovedOrResized(juce::Component&, bool wasMoved, bool wasResized) override;
    void showNotice();
    void dismissNotice();
    void layOutNotice();

    juce::Component::SafePointer<juce::Component> editor;
    juce::Component::SafePointer<juce::Component> webView;
    const juce::String productName;
    const juce::String version;
    const juce::File   logDirectory;
    const LogFunction  log;

    std::atomic<bool> requested{ false };
    std::atomic<bool> ready{ false };
    bool waitingForReady = false;    // false: ページの要求待ち / true: ready 待ち
    int  ticks = 0;                  // 今の段階で、エディタが見えていた時間
    std::unique_ptr<Notice> notice;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(WebViewStartupMonitor)
};

} // namespace wvdiag
