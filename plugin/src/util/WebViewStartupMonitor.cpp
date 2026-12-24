// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
#include "WebViewStartupMonitor.h"

#include <cstdlib>
#include <utility>

#if JUCE_LINUX
 #include <dlfcn.h>
#endif

namespace wvdiag
{

namespace
{

constexpr int kTicksPerSecond = 2;

// WebKit のコールドスタートは遅い環境で 8 秒ほどかかる（実測）ため、余裕を見て 10 秒。
constexpr int kRequestTimeoutTicks = 10 * kTicksPerSecond;
constexpr int kReadyTimeoutTicks   = 20 * kTicksPerSecond;

// 日本語の案内は、日本語環境でだけ使う（それ以外では日本語フォントが無く □ になりうる）。
bool useJapanese()
{
   #if JUCE_LINUX
    for (const char* name : { "LC_ALL", "LC_MESSAGES", "LANG" })
        if (const char* value = std::getenv(name))
            if (*value != 0)
                return juce::String::fromUTF8(value).startsWithIgnoreCase("ja");

    return false;
   #else
    return juce::SystemStats::getDisplayLanguage().startsWithIgnoreCase("ja");
   #endif
}

juce::String text(const char* english, const char* japanese)
{
    return juce::String::fromUTF8(useJapanese() ? japanese : english);
}

#if JUCE_LINUX
struct PackageCommands
{
    juce::String install;
    juce::String update;
};

PackageCommands getPackageCommands()
{
    const PackageCommands arch   { "sudo pacman -Syu webkit2gtk-4.1",         "sudo pacman -Syu" };
    const PackageCommands fedora { "sudo dnf install webkit2gtk4.1",          "sudo dnf upgrade --refresh" };
    const PackageCommands debian { "sudo apt install libwebkit2gtk-4.1-0",    "sudo apt update && sudo apt upgrade" };
    const PackageCommands suse   { "sudo zypper install libwebkit2gtk-4_1-0", "sudo zypper update" };

    juce::StringArray lines, ids;
    lines.addLines(juce::File("/etc/os-release").loadFileAsString());

    for (const auto& line : lines)
        if (line.startsWith("ID=") || line.startsWith("ID_LIKE="))
            ids.addTokens(line.fromFirstOccurrenceOf("=", false, false).unquoted(), " ", {});

    const auto isAny = [&ids](std::initializer_list<const char*> names)
    {
        for (const auto* name : names)
            if (ids.contains(name, true))
                return true;
        return false;
    };

    if (isAny({ "arch", "manjaro", "biglinux" }))        return arch;
    if (isAny({ "fedora", "rhel", "centos" }))           return fedora;
    if (isAny({ "debian", "ubuntu" }))                   return debian;
    if (isAny({ "suse", "opensuse", "opensuse-leap", "opensuse-tumbleweed" })) return suse;

    return { arch.install + "    (Arch)\n    " + fedora.install + "    (Fedora)\n    "
                 + debian.install + "    (Debian, Ubuntu)",
             text("(use your distribution's package manager)",
                  "（お使いのディストリビューションのパッケージ管理ツールで更新してください）") };
}
#endif

struct Diagnosis
{
    juce::String logLine;    // ログ用（常に英語）
    juce::String message;    // 画面用
};

juce::String mayBeSlow()
{
    return text("If it is only slow to start, this message goes away by itself.",
                "起動が遅いだけの場合、この表示は自動的に消えます。");
}

// WebView がページを要求してこないときに呼ぶ。原因を推定し、利用者が取れる対処を文章にする。
Diagnosis diagnoseNoRequest([[maybe_unused]] const juce::String& productName)
{
   #if JUCE_LINUX
    const auto host = juce::JUCEApplicationBase::isStandaloneApp() ? productName : text("your DAW", "DAW");
    const auto thenRestart = text("then restart ", "そのあと、") + host + text(":", " を起動し直してください。");

    constexpr auto webKit = "libwebkit2gtk-4.1.so.0";
    ::dlerror();

    // 成功してもハンドルは閉じない（GTK/WebKit をアンロードすると後で落ちる。DiagnosticLog.cpp 参照）。
    if (::dlopen(webKit, RTLD_NOW | RTLD_LOCAL) == nullptr)
    {
        const char* rawError = ::dlerror();
        const auto  error    = juce::String::fromUTF8(rawError != nullptr ? rawError : "unknown error");

        if (juce::File("/.flatpak-info").existsAsFile())
            return { "WebKitGTK 4.1 is not available inside this Flatpak (" + error + ")",
                     text("This DAW runs inside Flatpak, where WebKitGTK 4.1 is not available. "
                          "The plugin needs it to draw its window.\n\n"
                          "Please use a version of the DAW that is not installed through Flatpak.",
                          "この DAW は Flatpak の中で動いており、プラグイン画面の表示に必要な "
                          "WebKitGTK 4.1 を使えません。\n\n"
                          "Flatpak 以外の方法でインストールした DAW をお使いください。") };

        const auto commands = getPackageCommands();

        // 「<名前>: cannot open shared object file」の <名前> が WebKit 自身なら未導入。
        // 別のライブラリ名なら、WebKit はあるのに依存先が欠けている（部分的な更新など）。
        if (error.startsWith(webKit) && error.contains("No such file"))
            return { "WebKitGTK 4.1 is not installed (" + error + ")",
                     text("This plugin draws its window with WebKitGTK 4.1, "
                          "which is not installed on this system.\n\n"
                          "Install it, ",
                          "プラグイン画面の表示に必要な WebKitGTK 4.1 がインストールされていません。\n\n"
                          "次のコマンドでインストールしてください。")
                         + thenRestart + "\n\n    " + commands.install };

        return { "WebKitGTK 4.1 is installed but cannot be loaded (" + error + ")",
                 text("WebKitGTK 4.1 is installed but cannot be loaded. This usually means that "
                      "only part of the system was updated.\n\n    ",
                      "WebKitGTK 4.1 はインストールされていますが、読み込めません。"
                      "システムの一部だけが更新されたときによく起こります。\n\n    ")
                     + error
                     + text("\n\nUpdate the whole system, ",
                            "\n\n次のコマンドでシステム全体を更新してください。")
                     + thenRestart + "\n\n    " + commands.update };
    }

    return { "WebKitGTK 4.1 can be loaded, so the webview process itself failed or is slow; see the webview child log",
             text("The web view that draws this plugin's window did not start.\n\n",
                  "プラグイン画面を表示する WebView が起動しませんでした。\n\n") + mayBeSlow() };
   #elif JUCE_WINDOWS
    return { "the WebView2 runtime may be missing",
             text("The web view that draws this plugin's window did not start. "
                  "Please check that the Microsoft Edge WebView2 Runtime is installed.\n\n",
                  "プラグイン画面を表示する WebView が起動しませんでした。"
                  "Microsoft Edge WebView2 ランタイムがインストールされているか確認してください。\n\n") + mayBeSlow() };
   #else
    return { "unknown cause",
             text("The web view that draws this plugin's window did not start.\n\n",
                  "プラグイン画面を表示する WebView が起動しませんでした。\n\n") + mayBeSlow() };
   #endif
}

// ページは要求されたのに、フロントが ready を返さないときに呼ぶ。
Diagnosis diagnoseNotReady()
{
    return { "the page was requested but the frontend never reported 'ready' -- the web process most likely "
             "crashed or its scripts failed; see the webview child log",
             text("The web view that draws this plugin's window started, but its page did not finish loading.\n\n",
                  "プラグイン画面を表示する WebView は起動しましたが、画面の読み込みが終わりませんでした。\n\n")
                 + mayBeSlow() };
}

} // namespace

//==============================================================================
// WebView の代わりに表示する案内。コマンドを選択してコピーでき、小さい窓ではスクロールできる。
class WebViewStartupMonitor::Notice final : public juce::Component
{
public:
    Notice(const juce::String& title, const juce::String& message, const juce::File& logDirectory)
    {
        titleLabel.setText(title, juce::dontSendNotification);
        titleLabel.setFont(juce::FontOptions(15.0f, juce::Font::bold));
        titleLabel.setColour(juce::Label::textColourId, juce::Colours::white);
        titleLabel.setMinimumHorizontalScale(0.7f);
        addAndMakeVisible(titleLabel);

        body.setMultiLine(true, true);
        body.setReadOnly(true);
        body.setCaretVisible(false);
        body.setScrollbarsShown(true);
        body.setFont(juce::FontOptions(14.0f));
        body.setColour(juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
        body.setColour(juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
        body.setColour(juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
        body.setColour(juce::TextEditor::shadowColourId, juce::Colours::transparentBlack);
        body.setColour(juce::TextEditor::textColourId, juce::Colour(0xFFE0E0E0));
        body.setText(message, false);
        addAndMakeVisible(body);

        openLogs.setButtonText(text("Open Log Folder", "ログのフォルダを開く"));
        openLogs.onClick = [logDirectory] { logDirectory.startAsProcess(); };
        addAndMakeVisible(openLogs);

        setOpaque(true);
    }

    void paint(juce::Graphics& g) override { g.fillAll(juce::Colour(0xFF37474F)); }

    void resized() override
    {
        auto area = getLocalBounds().reduced(getWidth() < 400 ? 6 : 16);
        titleLabel.setBounds(area.removeFromTop(24));
        openLogs.setBounds(area.removeFromBottom(26).removeFromLeft(juce::jmin(160, area.getWidth())));
        area.removeFromBottom(6);
        body.setBounds(area);
    }

private:
    juce::Label      titleLabel;
    juce::TextEditor body;
    juce::TextButton openLogs;
};

//==============================================================================
WebViewStartupMonitor::WebViewStartupMonitor(juce::Component& editorToWatch, juce::Component& webViewToWatch,
                                             juce::String name, juce::String versionString,
                                             juce::File logs, LogFunction logFunction)
    : editor(&editorToWatch), webView(&webViewToWatch),
      productName(std::move(name)), version(std::move(versionString)),
      logDirectory(std::move(logs)), log(std::move(logFunction))
{
    editorToWatch.addComponentListener(this);
    startTimerHz(kTicksPerSecond);
}

WebViewStartupMonitor::~WebViewStartupMonitor()
{
    stopTimer();

    if (editor != nullptr)
        editor->removeComponentListener(this);
}

void WebViewStartupMonitor::pageRequested(const juce::String& url)
{
    if (!requested.exchange(true))
        log("webview: first resource request received (" + url + ")");
}

void WebViewStartupMonitor::frontendReady()
{
    if (!ready.exchange(true))
        log("webview: frontend 'ready' received -- UI is alive");
}

void WebViewStartupMonitor::timerCallback()
{
    if (editor == nullptr)
    {
        stopTimer();
        return;
    }

    if (ready.load())
    {
        dismissNotice();
        stopTimer();
        return;
    }

    if (requested.load() && !waitingForReady)
    {
        dismissNotice();
        waitingForReady = true;
        ticks = 0;
    }

    // ホストが窓を見せずにエディタだけ作っている間は、WebView も読み込みを進めないことがあるので数えない。
    if (notice == nullptr && editor->isShowing()
        && ++ticks >= (waitingForReady ? kReadyTimeoutTicks : kRequestTimeoutTicks))
        showNotice();
}

void WebViewStartupMonitor::componentMovedOrResized(juce::Component&, bool, bool wasResized)
{
    // エディタの resized() より後に呼ばれるので、WebView の位置はここで決め直せる。
    if (wasResized && notice != nullptr)
        layOutNotice();
}

void WebViewStartupMonitor::showNotice()
{
    const auto diagnosis = waitingForReady ? diagnoseNotReady() : diagnoseNoRequest(productName);

    log("WATCHDOG: gave up waiting after " + juce::String(ticks / kTicksPerSecond) + "s -- " + diagnosis.logLine);

    const auto message = diagnosis.message
                         + text("\n\nIf the problem continues, please send the files in this folder to support:\n",
                                "\n\n解決しない場合は、次のフォルダのファイルを添えてサポートまでご連絡ください:\n")
                         + logDirectory.getFullPathName();

    notice = std::make_unique<Notice>(productName + " " + version, message, logDirectory);

    // WebView のすぐ上、リサイズ用のつまみよりは下に置く。
    editor->addAndMakeVisible(*notice, webView != nullptr ? editor->getIndexOfChildComponent(webView) + 1 : -1);
    layOutNotice();
}

void WebViewStartupMonitor::layOutNotice()
{
    const auto area = editor->getLocalBounds();
    notice->setBounds(area);

    // WebView のネイティブ窓は JUCE の部品より常に手前に出るため、窓の外へ退避して案内を見せる。
    // 非表示にしてはいけない: JUCE は見えていない WebView へパラメータの値を送らず（遅れて復帰したとき
    // 間違った値が表示される）、Windows / macOS ではページ自体も about:blank に切り替えてしまう。
    // 高さを 1px 変えるのは、Linux の JUCE が大きさの変化でしか中の X11 窓を動かさないため。
    if (webView != nullptr)
        webView->setBounds(area.withX(area.getWidth() * 2).withHeight(area.getHeight() + 1));
}

void WebViewStartupMonitor::dismissNotice()
{
    if (notice == nullptr)
        return;

    log("webview: the startup was just slow; dismissing the notice");
    notice.reset();
    editor->resized();    // 退避していた WebView を元の位置へ戻す
}

} // namespace wvdiag
