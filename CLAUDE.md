必ず日本語で回答すること。

## ZeroComp 開発用 ルール（AGENTS）

この文書は JUCE + WebView（Vite/React/MUI）構成で「ゼロレイテンシー・ブロードキャスト用コンプレッサー」を実装するための合意ルールです。開発時の意思決定や PR レビューの基準として用います。

### 目的とスコープ

- **目的**: ルックアヘッド無しでフィードフォワード検出するブロードキャスト用コンプレッサー。放送／配信／ライブの音声処理を最優先（ゼロレイテンシー）、副次的にマスタリング／ミックス用途にも対応。
- **対象フォーマット**: VST3 / AU / AAX / CLAP / Standalone（Windows / macOS）+ VST3 / LV2 / CLAP / Standalone（Linux）
- **機能要件**:
  - Threshold フェーダー（-80..0 dB、放送向けの広レンジ）
  - Ratio フェーダー（1:1..100:1、log skew、100:1 でブリックウォール相当）
  - Output Gain フェーダー（-24..+24 dB）
  - Knee（0..24 dB、ソフトニー二次曲線）
  - Attack（0.1..500 ms、log skew）
  - Release（0.1..2000 ms、log skew）
  - Mode（VCA / Opto / FET / Vari-Mu の 4 択、動作キャラクター切替）
  - Ratio グラフ（Input→Output 静的カーブの可視化、リアルタイムで入力レベルに対応する動作点をドット表示）
  - Input / GR / Output メーター（Peak / RMS / Momentary LKFS 切替）

### アーキテクチャ

- **C++/JUCE**:
  - `PluginProcessor` が APVTS を保持、`processBlock` で DSP チェーンを実行
  - `zc::dsp::Compressor` — ゼロレイテンシー・フィードフォワード・コンプレッサー
    - ピーク検出（ルックアヘッド無し）→ 静的カーブで target GR 計算 → attack/release envelope 平滑化 → L/R 共通ゲイン適用
  - メーター値は `std::atomic<float>` で audio → UI に受け渡し（区間最大を `compare_exchange_weak` で更新）
- **WebUI**:
  - APVTS とは `useJuceParam.ts` 経由で `useSyncExternalStore` 購読（tearing-free）
  - フェーダーは `ParameterFader`（縦）と `HorizontalParameter`（横、Knee/Attack/Release 用）に一本化
  - `RatioGraph` が Input dB → Output dB の静的カーブを canvas 描画。threshold / ratio / knee を即時反映
    - キャンバス 2 枚（graph / dot）を重ね、graph はサイズとパラメータが変わったときだけ、動作点のドットは入力レベルが変わったフレームだけ描き直す
  - メーターは 30Hz で `meterUpdate` イベントを購読して canvas 描画
    - メーターの値とピークホールドは React の state にせず `store/meterStore.ts` に置く（App が state で持つと `meterUpdate` のたびに App 全体が再レンダする）。バー（`VUMeter`）とカーブのドットはストアを購読して rAF で直接描き、ホールドの数値（`MeterHoldText`）は表示する文字列が変わったときだけ再レンダする
  - `WaveformView` はキャンバス 4 枚（base / wave / labels / line）を重ね、slice が届いたフレームは wave だけ描き直す（無音のまま変わらなければ描き直さない）
  - キャンバスのサイズは変わったときだけ設定し直し（同じ値でも代入するとバッキングストアの作り直しになる）、解像度は最大 2 倍（`components/hiDpiCanvas.ts`）
  - THRESHOLD / RATIO / KNEE_DB / AUTO_MAKEUP / SC フィルタのカットオフは `App` で購読しない（`RatioGraph`・`AutoMakeupButton`・`WaveformView`・各フェーダー / スライダーがそれぞれ購読する）。`App` が購読するとフェーダーを動かすたびに `App` 全体が再レンダする
- **コンプ方針**: `target_dB = computeGainReductionDb(input_dB)` → `envelope` は attack 側で素早く、release 側でゆっくり追従 → ゲイン `g = 10^(-envelope/20)` を全チャネル共通で適用

### 静的カーブ（ソフトニー）

Giannoulis/Massberg/Reiss 2012 に準拠:
- `x < T - K/2`：GR = 0（スルー）
- `|x - T| <= K/2`：GR = slope × (x - T + K/2)² / (2K)（二次補間）
- `x > T + K/2`：GR = slope × (x - T)（ハードカーブ）

ここで `slope = 1 - 1/ratio`。K=0 の場合はソフトニー無しのハードニー挙動になる。

### オーディオスレッド原則

- `processBlock` 内でのメモリ確保・ロック・ファイル I/O は禁止
- メーター蓄積は `compare_exchange_weak` で区間最大を保持し、UI タイマーで `exchange(0)` して取り出し
- パラメータの読み取りは `getRawParameterValue(...)->load()` を使用し、`AudioProcessorValueTreeState::Listener` は使わない（UI スレッドからのコールバック発生を避ける）

### UI/UX 原則

- ダークテーマ前提。MUI v9、`@fontsource/jost` をデフォルトフォントに使用
- メーターは HiDPI 対応 canvas で描画
- 縦フェーダーは `ParameterFader` に一本化（linear / log skew 両対応）
  - @juce-framework/webview は lambda 形式 skew を認識できないので、log 変換は UI 側で `valueToNorm` / `normToValue` を使って行う
- 横スライダーは `HorizontalParameter` を使用。Knee/Attack/Release の配置に最適
- 数値入力欄は `block-host-shortcuts` クラスでキーイベントの DAW 転送を抑制
- 既定値: Threshold 0 / Ratio 4:1 / Knee 6 dB / Attack 10 ms / Release 100 ms / Output 0 dB

### ブリッジ / メッセージ設計

- JS → C++（コマンド系、`callNative` 経由）:
  - `system_action("ready")` — 初期化完了通知
  - `system_action("forward_key_event", payload)` — キー転送
  - `open_url(url)` — 外部 URL の起動
  - `window_action("resizeTo", w, h)` — Standalone 用リサイズ
- C++ → JS（イベント系、30Hz スロットル）:
  - `meterUpdate`: `{ input: {...}, output: {...}, grDb, meteringMode }`
    - mode 0 (Peak): `truePeakLeft / truePeakRight`
    - mode 1 (RMS): `rmsLeft / rmsRight`
    - mode 2 (Momentary): `momentary`（LKFS）

### パラメータ一覧（APVTS）

- `THRESHOLD`:   float, -80..0 dB, 既定 0
- `RATIO`:       float, 1..100,  log skew, 既定 4.0
- `KNEE_DB`:     float, 0..24 dB, 既定 6.0
- `ATTACK_MS`:   float, 0.1..500 ms,  log skew, 既定 10.0
- `RELEASE_MS`:  float, 0.1..2000 ms, log skew, 既定 100.0
- `OUTPUT_GAIN`: float, -24..+24 dB, 既定 0
- `MODE`:        choice [VCA, Opto, FET, Vari-Mu], 既定 VCA
- `METERING_MODE`: choice [Peak, RMS, Momentary], 既定 Peak
- `BYPASS`: bool, 既定 false。DAW のバイパスも同じパラメータ（`getBypassParameter`。LV2 だけは nullptr）。処理は続けたまま、`util/BypassSwitch.h` が 10ms のクロスフェードで入力の音に切り替える。GR の表示は 0

### 動作モード（MODE）

ゼロレイテンシー原則を崩さずに古典的コンプの音色キャラクターを切り替える 4 択。
ユーザの Threshold/Ratio/Knee/Attack/Release 設定はそのまま有効で、モードは
「エンベロープ挙動 + 信号経路後段の色付け（サチュレーション）」を差し替える。
lookahead も oversampling も**使わない**。

- **VCA (Clean)**: 現行の透明なフィードフォワード動作。色付け無し。
- **Opto**: LA-2A 系。`release_ms * 5` の slow envelope を並走させ、`max(fast_gr, slow_gr)` で抑制量を採用する。リリースが 2 段になり、深いリダクションが長く持続する（LDR の熱的記憶の粗い近似）。
- **FET**: 1176 系。ゲイン適用後の信号経路に非対称ソフトクリップ（`tanh(x + asym)`）を薄く噛ませて "grit"（1176 の独特な荒さ）を作る。
- **Vari-Mu**: Fairchild 系。静的カーブのニーを内部で +12 dB 広げ、ratio が GR と共にゆっくり立ち上がる感覚を作る。さらに `sign(x) * x^2` ベースの柔らかい偶数次倍音を信号経路に足す（tube 風の暖かさ）。

実装は `plugin/src/dsp/Compressor.cpp` の `processBlock` 内で分岐。状態は `envelopeDb`（fast）と `envelopeDbSlow`（Opto 用）。

### React 設計方針

- 外部ストア購読は `useSyncExternalStore`（`hooks/useJuceParam.ts`）。tearing-free で StrictMode 安全
- `useEffect` は最小限。JUCE の `valueChangedEvent` から呼び出すコールバックでは Latest Ref Pattern を使う
- Latest Ref Pattern: `const xRef = useRef(x); xRef.current = x;` を render 中に実行

### コーディング規約（C++）

- 明示的な型、早期 return、2 段以上の深いネスト回避
- 例外は原則不使用。戻り値でエラー伝搬
- コメントは「なぜ」を中心に要点のみ
- 新規 DSP クラスは `plugin/src/dsp/` 配下、`namespace zc::dsp` で統一

### コーディング規約（Web）

- TypeScript 必須。any 型は禁止
- ESLint + Prettier。コンポーネントは疎結合・小さく
- MUI テーマはダーク優先

### ビルド

- テスト: 各形式のビルド前にユニットテスト（`tests/`）が自動で走る。書き方と DAW での確認手順は [AGENTS.md](./AGENTS.md) の「テスト」を参照
- Dev: WebView は `http://127.0.0.1:5173`（Vite dev server）
- Prod: `webui build` を zip 化 → `juce_add_binary_data` で埋め込み
- AAX SDK は `aax-sdk/` 配下に配置された場合のみ自動的に有効化
- Windows 配布ビルド: `powershell -File build_windows.ps1 -Configuration Release`
  - 成果物: `releases/<VERSION>/ZeroComp_<VERSION>_Windows_VST3_AAX_CLAP_Standalone.zip` と `ZeroComp_<VERSION>_Windows_Setup.exe`（Inno Setup 6 必須）
  - AAX 署名は `.env` に PACE 情報がある場合のみ自動実行
- Linux 配布ビルド: `bash build_linux.sh`（WSL2 Ubuntu 24.04 で動作確認）
  - 成果物: `releases/<VERSION>/ZeroComp_<VERSION>_Linux_VST3_LV2_CLAP_Standalone.zip`。VST3 / LV2 / CLAP / Standalone を同梱
  - 自動インストール先: `~/.vst3/ZeroComp.vst3`, `~/.lv2/ZeroComp.lv2`, `~/.clap/ZeroComp.clap`（VST3 / LV2 は JUCE の `COPY_PLUGIN_AFTER_BUILD`、CLAP は `build_linux.sh` 側で明示コピー）
  - LV2 は **Linux ビルドでのみ** 有効化（`if(UNIX AND NOT APPLE)` で条件分岐）。CLAP は Windows / macOS / Linux のすべてでビルドして配布する
  - LV2URI: `https://junmurakami.com/apps/zerocomp`（`plugin/CMakeLists.txt` の `juce_add_plugin` 内）。LV2 規約上 stable な URI 必須なのでバージョンを跨いで変更しない
  - CLAP: `clap-juce-extensions` を submodule として取り込み、`clap_juce_extensions_plugin(... CLAP_ID "com.junmurakami.zerocomp" CLAP_FEATURES audio-effect compressor)` を呼ぶ
  - 必要 apt パッケージ: `build-essential pkg-config cmake ninja-build git libasound2-dev libjack-jackd2-dev libcurl4-openssl-dev libfreetype-dev libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev libxrandr-dev libxrender-dev libxi-dev libwebkit2gtk-4.1-dev libglu1-mesa-dev mesa-common-dev libgtk-3-dev`

#### WASM ビルド（Web デモ用 DSP）

`wasm/src/wasm_exports.cpp` を Emscripten でビルドし、`webui/public-web/wasm/zerocomp_dsp.wasm` に配置して Vite から配信する。

- 前提: emsdk が `D:/Synching/code/JUCE/emsdk` に checkout 済み。未 activate なら一度だけ以下を実行:
  ```powershell
  cd D:\Synching\code\JUCE\emsdk
  python emsdk.py install latest   # 未インストールの場合のみ
  python emsdk.py activate 5.0.4   # or latest
  ```
- `wasm/build.sh` は Unix bash 用（`emmake make` 前提）。**Windows では使わない**。
  Git Bash の `which` が `emcc.bat` を解決できない + 既存 CMake キャッシュは Ninja 前提、
  というハマりどころがあるので、Windows は PowerShell から直接 emcc を叩く:
  ```powershell
  & 'D:\Synching\code\JUCE\emsdk\emsdk_env.ps1'
  cd D:\Synching\code\JUCE\ZeroComp\wasm
  # 旧 emsdk パスで configure された古い build/ が残っているとサニティチェック失敗するので毎回消す
  Remove-Item -Recurse -Force build -ErrorAction SilentlyContinue
  New-Item -ItemType Directory build | Out-Null
  cd build
  emcmake cmake .. -G Ninja -DCMAKE_BUILD_TYPE=Release
  cmake --build .
  # WebUI 配信先にコピー（build.sh と同じ挙動）
  Copy-Item -Force dist\zerocomp_dsp.wasm ..\dist\
  Copy-Item -Force dist\zerocomp_dsp.wasm ..\..\webui\public-web\wasm\
  ```
- macOS / Linux は `wasm/build.sh` をそのまま使える（`source /path/to/emsdk_env.sh` 後に `./wasm/build.sh`）。
- 出力サイズは Release -O3 で ~30KB。`STANDALONE_WASM=1` + `ALLOW_MEMORY_GROWTH=1`。エクスポート関数一覧は `wasm/CMakeLists.txt` の `EXPORTED_FUNCTIONS` を参照。
- **DSP に変更を入れたら必ず WASM も再ビルドして `webui/public-web/wasm/` 配下を更新する**。WASM を更新せず `webui build` すると Web デモだけ旧ロジックのままになる。

### JUCE パッチ機構（Linux WebView 修正）

- `patches/juce-webview-linux-{utf8,ldpath,soname,childlog,focus}.patch` を `cmake/ApplyJucePatch.cmake` が configure 時に冪等適用する（`git apply --reverse --check` で適用済みを判定し、未適用のみ apply）。**適用失敗・パッチ欠落は FATAL**（かつて WARNING で握りつぶし、パッチ無しバイナリを黙って出荷する事故があった）。失敗時は **touched files を `git checkout HEAD --` で pristine 化して全パッチを再適用する自動リカバリ**を持つ（旧版が焼き込まれた stale ツリーを回復）。
  - utf8: 非ASCII文字化け修正（＋LV2 HiDPI） / ldpath: WebView 子プロセスの `LD_LIBRARY_PATH` サニタイズ＋`GDK_BACKEND=x11` 固定 / soname: `dlopen` をバージョン付き SONAME（`.so.0` 等）へフォールバック / childlog: 子プロセスの stdout/stderr をログへ dup2 / focus: 開いた直後から WebView にキーボードフォーカスを渡す（無いと最初のクリックまでキーが捨てられる）。**この順序でのみ適用可**（childlog は soname が追加した行を文脈に含む）。
  - **JUCE 9 用のパッチは `patches/juce-9/`**（マスターも `../JuceMasterPatches/juce-9/`）。`patches/` 直下は JUCE 8 用で、どちらを使うかは `JUCE/CMakeLists.txt` の版番号で自動で決まる。JUCE 9 では soname が不要になり、LV2 の 2 つ（`juce-lv2-linux-scale`: ホストの表示倍率、`juce-lv2-linux-embedded-size`: Ardour で窓を広げられない問題）が加わる
- **JUCE の C/C++ ソースは CRLF**（`git show HEAD:*.cpp` の生バイトが `\r\n`。autocrlf 副作用ではなくリポジトリの blob 自体）。よってパッチも **CRLF 必須**。`.gitattributes` の `patches/**/*.patch text eol=crlf` で、コミットしたマシンの改行設定に依存せず**チェックアウト時に必ず CRLF を実体化**する（`-text` はバイト保全なので、どこかのマシンで LF 保存されると劣化し configure が FATAL する）。
- **マスター同期**: パッチの唯一の置き場は、このリポジトリの隣にクローンした `../JuceMasterPatches`（GitHub の `Jun-Murakami/JuceMasterPatches`）。あれば、configure 時にローカル `patches/` へ**生ファイルコピーで上書き同期**される（`configure_file COPYONLY`＝gitattributes を貫通）。**パッチの追加・編集は `../JuceMasterPatches` で行い、そこでコミットする**。同期されたローカル `patches/` も一緒にコミットする（隣にクローンが無いマシンと Docker の container は、こちらを使う）。**ローカルだけを直すと、次の configure で黙って旧版へ戻る**。`JuceMasterPatches` は `.gitattributes` の `*.patch -text` で改行を固定している（JUCE 用は CRLF）ので、外さないこと。
- 姉妹6リポ（MixCompare / TinyVU / ZeroComp / ZeroEQ / ZeroLimit / TestTone）で同一機構。JUCE submodule commit が揃っていればパッチは共有可。

### バージョン管理

- `VERSION` ファイルで一元管理。CMake と `build_windows.ps1` がここから読む
- `webui/package.json` の `version` も手動で同期する
- コミットは**ユーザが明示的に指示しない限り行わない**

### デフォルト挙動メモ

- 新規インスタンス時は Threshold 0 dB（実質バイパス）、Ratio 4:1、Knee 6 dB、Attack 10 ms、Release 100 ms で立ち上がる
- Threshold 0 dB = フルスケールでは GR 発生しない。ユーザが下げたときだけコンプが掛かる
- プラグインウィンドウ最小 485 × 320、初期 720 × 460
