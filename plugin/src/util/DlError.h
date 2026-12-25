// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
#pragma once

#include <JuceHeader.h>

#if JUCE_LINUX

#include <dlfcn.h>
#include <locale.h>

namespace wvdiag
{

// 直前の dlopen のエラーを、常に英語で返す。
// glibc は dlerror() の文章を OS の言語に訳すので、日本語環境では日本語になり、文面での判定も外れる。
// 訳すのは dlerror() を呼んだ時点なので、その間だけ、このスレッドの言語を "C" にする。
inline juce::String takeDlError()
{
    const auto english  = ::newlocale(LC_ALL_MASK, "C", nullptr);
    const auto previous = ::uselocale(english);

    const char* error  = ::dlerror();
    const auto  result = juce::String::fromUTF8(error != nullptr ? error : "unknown error");

    ::uselocale(previous);
    ::freelocale(english);
    return result;
}

} // namespace wvdiag

#endif
