// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
// テスト実行ファイルの入口（製品共通・同一内容）。JUCE のメッセージスレッドを用意してから Catch2 を回す。
#include <catch2/catch_session.hpp>
#include <juce_events/juce_events.h>

#include <cstdlib>
#include <filesystem>
#include <string>

namespace
{
void setEnvironment(const char* name, const std::string& value)
{
#if JUCE_WINDOWS
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

// 利用者の設定・ログ・動作中の JmRemote Hub に触れないよう、ユーザーフォルダを一時フォルダへ向ける
//  （診断ログは Windows / macOS では OS の API で場所が決まるため、いつもの場所に 1 セッション残る）。
void useTemporaryUserFolders()
{
    const auto root = std::filesystem::temp_directory_path() / "juce-plugin-tests";
    std::error_code ignored;
    std::filesystem::create_directories(root, ignored);
    const auto path = root.string();
#if JUCE_WINDOWS
    setEnvironment("LOCALAPPDATA", path);
#else
    setEnvironment("HOME", path);
    setEnvironment("XDG_CONFIG_HOME", path);
    setEnvironment("XDG_RUNTIME_DIR", path);
#endif
}
} // namespace

int main(int argc, char* argv[])
{
    useTemporaryUserFolders();
    const juce::ScopedJuceInitialiser_GUI juce;
    return Catch::Session().run(argc, argv);
}
