// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
#include "WebViewStartupMonitor.h"
#include "DlError.h"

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
             {} };
}

// コマンドは「例」として添える。パッケージ名や提供の有無は、ディストリビューションの都合で変わるため。
juce::String forExample(const juce::String& command)
{
    return command.isEmpty() ? juce::String() : " For example:\n\n    " + command;
}
#endif

// 画面の文章も、OS の言語に関係なく英語にする（プラグインの表示は英語で統一）。
struct Diagnosis
{
    juce::String logLine;    // ログ用
    juce::String message;    // 画面用
};

juce::String mayBeSlow()
{
    return "If it is only slow to start, this message goes away by itself.";
}

[[maybe_unused]] juce::String didNotStart()
{
    return "The web view that draws this plugin's window did not start.\n\n" + mayBeSlow();
}

// WebView がページを要求してこないときに呼ぶ。原因を推定し、利用者が取れる対処を文章にする。
Diagnosis diagnoseNoRequest([[maybe_unused]] const juce::String& productName)
{
   #if JUCE_LINUX
    const auto host = juce::JUCEApplicationBase::isStandaloneApp() ? productName : juce::String("your DAW");
    const auto thenRestart = "then restart " + host + ".";

    // JUCE が使えるのは 4.1 と、無ければ 4.0 だけ（どちらも GTK 3 用）。後継の 6.0（GTK 4 用）は代わりにならない。
    constexpr auto webKit         = "libwebkit2gtk-4.1.so.0";
    constexpr auto fallbackWebKit = "libwebkit2gtk-4.0.so.37";
    ::dlerror();

    // 成功してもハンドルは閉じない（GTK/WebKit をアンロードすると後で落ちる。DiagnosticLog.cpp 参照）。
    if (::dlopen(webKit, RTLD_NOW | RTLD_LOCAL) == nullptr)
    {
        const auto error = takeDlError();

        if (::dlopen(fallbackWebKit, RTLD_NOW | RTLD_LOCAL) != nullptr)
            return { "WebKitGTK 4.0 can be loaded (4.1 cannot: " + error + "), so the webview process itself failed "
                     "or is slow; see the webview child log",
                     didNotStart() };

        if (juce::File("/.flatpak-info").existsAsFile())
            return { "WebKitGTK 4.1 is not available inside this Flatpak (" + error + ")",
                     "This DAW runs inside Flatpak, where WebKitGTK 4.1 is not available. "
                     "The plugin needs it to draw its window.\n\n"
                     "Please use a version of the DAW that is not installed through Flatpak." };

        const auto commands = getPackageCommands();

        // 「<名前>: cannot open shared object file」の <名前> が WebKit 自身なら未導入。
        // 別のライブラリ名なら、WebKit はあるのに依存先が欠けている（部分的な更新など）。
        if (error.startsWith(webKit) && error.contains("No such file"))
            return { "WebKitGTK 4.1 is not installed (" + error + ")",
                     "This plugin draws its window with WebKitGTK 4.1, which was not found on this system. "
                     "Newer versions, such as 6.0, cannot be used in its place.\n\n"
                     "Install it with your distribution's package manager, "
                         + thenRestart + forExample(commands.install)
                         + "\n\nIf your distribution no longer offers it, please check for a newer version of this plugin." };

        return { "WebKitGTK 4.1 is installed but cannot be loaded (" + error + ")",
                 "WebKitGTK 4.1 is installed but cannot be loaded. This usually means that "
                 "only part of the system was updated.\n\n    "
                     + error
                     + "\n\nUpdate the whole system, "
                     + thenRestart + forExample(commands.update) };
    }

    return { "WebKitGTK 4.1 can be loaded, so the webview process itself failed or is slow; see the webview child log",
             didNotStart() };
   #elif JUCE_WINDOWS
    return { "the WebView2 runtime may be missing",
             "The web view that draws this plugin's window did not start. "
             "Please check that the Microsoft Edge WebView2 Runtime is installed.\n\n" + mayBeSlow() };
   #else
    return { "unknown cause",
             didNotStart() };
   #endif
}

// ページは要求されたのに、フロントが ready を返さないときに呼ぶ。
Diagnosis diagnoseNotReady()
{
    return { "the page was requested but the frontend never reported 'ready' -- the web process most likely "
             "crashed or its scripts failed; see the webview child log",
             "The web view that draws this plugin's window started, but its page did not finish loading.\n\n"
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

        openLogs.setButtonText("Open Log Folder");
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
                         + "\n\nIf the problem continues, please send the files in this folder to support:\n"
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
