// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
// macOS 10.15 の WebKit（Safari 13）に足りないものを補う。main.tsx が最初に読み込む。

// matchMedia() の結果は、Safari 14 より前では addEventListener を持たない（addListener だけ）。
// MUI の useMediaQuery がこれを呼ぶと例外になり、画面全体が消える。
if (typeof window.matchMedia === 'function') {
  const proto = Object.getPrototypeOf(window.matchMedia('all')) as Partial<MediaQueryList>
  if (!proto.addEventListener) {
    proto.addEventListener = function (this: MediaQueryList, _type: string, listener: EventListenerOrEventListenerObject) {
      this.addListener(listener as (event: MediaQueryListEvent) => void)
    }
    proto.removeEventListener = function (this: MediaQueryList, _type: string, listener: EventListenerOrEventListenerObject) {
      this.removeListener(listener as (event: MediaQueryListEvent) => void)
    }
  }
}
