# ZeroComp — AGENTS

このリポジトリで作業する AI コーディングエージェント向けの要点サマリです。詳細は [CLAUDE.md](./CLAUDE.md) を参照してください。

## プロジェクト

- JUCE + WebView（Vite/React/MUI）のオーディオプラグイン
- ゼロレイテンシー（ルックアヘッド無し）のブロードキャスト用コンプレッサー
- ユーザが触るのは Threshold / Ratio / Knee / Attack / Release / Mode / Output Gain と Metering Mode
- Mode は VCA / Opto / FET / Vari-Mu の 4 択。lookahead / oversampling を一切使わず、エンベロープ挙動と後段サチュレーションだけでキャラクターを切替

## ディレクトリ概観

- `plugin/src/` — JUCE プラグイン本体（C++）
  - `PluginProcessor.*`, `PluginEditor.*`, `ParameterIDs.h`
  - `dsp/Limiter.*` — ゼロレイテンシー・ブリックウォール・リミッター（dual envelope の Auto Release 対応）
  - `dsp/CrossoverLR4.*` — 可変バンド数（3/4/5）LR4 IIR クロスオーバー、allpass 位相アライメント付き
  - `dsp/MultibandLimiter.*` — マルチバンドのラッパー（バンド別時定数）
  - `dsp/MomentaryProcessor.*` — ITU-R BS.1770-4 Momentary LKFS
  - `KeyEventForwarder.*` — WebView → DAW ホストのキーイベント転送
- `webui/src/` — Vite + React 19 + MUI v7 フロントエンド
  - `App.tsx`、`components/ParameterFader.tsx`、`components/VUMeter.tsx`、`components/ReleaseSection.tsx`、`components/LicenseDialog.tsx`
  - `hooks/useJuceParam.ts` — APVTS 購読の React フック（useSyncExternalStore ベース）
  - `hooks/useHostShortcutForwarding.ts` — ショートカット転送

## 作業するうえでの原則

1. オーディオスレッド上では確保 / ロック / I/O を行わない
2. パラメータは APVTS に集約、UI との双方向同期は `WebSliderRelay` / `WebToggleButtonRelay` / `WebComboBoxRelay` + `Web*ParameterAttachment` で行う
3. 高頻度データ（メーター）は `std::atomic<float>` で audio → UI へ渡し、UI タイマーで 30Hz 送出
4. TypeScript は `any` 禁止。購読系は `useSyncExternalStore`、イベント系 hook は `useEffectEvent` を優先（ただし JUCE の `valueChangedEvent` からの呼び出しは **Latest Ref Pattern** が安定）
5. 新規 DSP クラスは `plugin/src/dsp/` に置き、`CMakeLists.txt` の `target_sources` に登録
6. WebUI コンポーネントは疎結合・小さく、フェーダーは `ParameterFader` に一本化

## ビルド

- Windows（本番配布）: `powershell -File build_windows.ps1 -Configuration Release` — WebUI ビルド → VST3 / CLAP / AAX / Standalone コンパイル → AAX 署名（`.env` に PACE 情報あれば）→ ZIP 梱包 → Inno Setup インストーラ生成
- Windows（開発）: `cmake -B build -G "Visual Studio 17 2022" -A x64 && cmake --build build --config Debug --target ZeroComp_VST3`
- macOS: `./build_macos.zsh`
- Linux（WSL2 Ubuntu 24.04 で動作確認）: `bash build_linux.sh` — VST3 / LV2 / CLAP / Standalone をビルドし `releases/<VERSION>/ZeroComp_<VERSION>_Linux_VST3_LV2_CLAP_Standalone.zip` を生成。LV2 は `if(UNIX AND NOT APPLE)` で Linux だけ有効化。CLAP は Windows / macOS / Linux のすべてでビルドする
- WebUI dev: `cd webui && npm install && npm run dev`
- 型チェックのみ: `cd webui && npx tsc --noEmit`

## テスト

- `tests/` のユニットテスト（Catch2）は、VST3 などの各形式をビルドする前に自動で走り、失敗するとビルドが止まる。コードもテストも変わっていなければ飛ばすので、普段の待ち時間は増えない
- テストだけ: `cmake --build build --config Debug --target ZeroComp-tests` → `ctest --test-dir build -C Debug --output-on-failure`
- `tests/support/` は 6 製品で同じ内容（どの製品でも成り立つべきこと: パラメータ、状態の保存、バス構成、ブロック長）。直すときは全製品に写す。製品ごとの違いは `tests/ProductConfig.h` に書く
- `tests/test_compressor.cpp`（静的カーブ、時定数、サイドチェイン）、`test_meters.cpp`（LKFS）、`test_web_demo.cpp`
- パラメータの ID・範囲・既定値は `tests/parameters.txt` と照合する（変わると利用者のセッションが壊れる）。意図した変更なら、環境変数 `UPDATE_PARAMETER_SNAPSHOT=1` を付けてテストを 1 回実行し、差分をコミットする
- DSP を変えたら `wasm/src/` の Web デモ用の移植も同じに直す（テストが両者を比べる）
- 急いで繰り返すときは `-DZEROCOMP_TEST_GATE=OFF`、GitHub に出られない環境では `-DZEROCOMP_UNIT_TESTS=OFF`
- 実際の DAW での確認（画面、保存、キー入力など）は、リポジトリの親フォルダの `docs/daw-smoke-test/README.md` の手順で行う

## よく使う拡張ポイント

- 新規 APVTS パラメータ追加: `ParameterIDs.h` に ID 追加 → `createParameterLayout()` で登録 → `PluginEditor` に Web*Relay / Attachment 追加 → `.withOptionsFrom()` に追加 → WebUI 側 hook で購読
- 新規バンド構成やクロスオーバー変更: `MultibandLimiter.cpp` の匿名名前空間にある `kBands3/4/5` と `kCrossovers3/4/5` を編集
- 新規 DAW 互換対応: `KeyEventForwarder.cpp` の `resolveHostWindowForForwarding` / `handleDefaultPostMessage`
