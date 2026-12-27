# ZeroComp プラグイン専用の CMake 設定
# - ここではプラグイン固有のターゲット定義・依存・定義のみを扱います
# - 共有のオプションや WebUI の補助ターゲットはルート側に置きます

if(NOT DEFINED ZEROCOMP_SRC_DIR)
    set(ZEROCOMP_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")
endif()

# WebView Files のソースディレクトリ
set(WEBVIEW_FILES_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ui/public")

# JUCE のフロントエンドライブラリをコピー（JUCE 9 で TypeScript 化され、場所が変わった。dist が変換済みの JS）
set(JUCE_FRONTEND_DIR "${JUCE_MODULES_DIR}/juce_gui_extra/native/typescript/webview-interop/dist")
if(NOT IS_DIRECTORY "${JUCE_FRONTEND_DIR}")
    set(JUCE_FRONTEND_DIR "${JUCE_MODULES_DIR}/juce_gui_extra/native/javascript")
endif()
# 使うのは手動確認用の test.html だけ（本番の画面は npm の @juce-framework/webview を取り込む）。
# "dist" という名前を除外するフォルダ同期で届いた JUCE には無いので、そのときは飛ばす。
if(IS_DIRECTORY "${JUCE_FRONTEND_DIR}")
    file(COPY "${JUCE_FRONTEND_DIR}/" DESTINATION "${WEBVIEW_FILES_SOURCE_DIR}/js/juce/")
else()
    message(STATUS "JUCE frontend files not found (only test.html needs them): ${JUCE_FRONTEND_DIR}")
endif()

# プラットフォーム別アイコン引数
set(ICON_ARGS)
set(ZEROCOMP_ICON_PNG "${CMAKE_SOURCE_DIR}/cmake/icon.png")
if(APPLE)
    list(APPEND ICON_ARGS
        ICON_BIG   "${ZEROCOMP_ICON_PNG}"
    )
endif()
if(WIN32)
    list(APPEND ICON_ARGS
        ICON_BIG   "${ZEROCOMP_ICON_PNG}"
        ICON_SMALL "${ZEROCOMP_ICON_PNG}"
    )
endif()

# AAX の自動コピー先をユーザー書き込み可能な場所に変更（開発時の権限エラー回避）
if(APPLE)
    set_property(GLOBAL PROPERTY JUCE_AAX_COPY_DIR "${CMAKE_BINARY_DIR}/AAX_Plugins")
endif()

# Linux ビルド時のみ LV2 を FORMATS に追加（既存の Windows/macOS リリース経路には影響させない）
set(ZEROCOMP_FORMATS AU VST3 Standalone AAX)
if(UNIX AND NOT APPLE)
    list(APPEND ZEROCOMP_FORMATS LV2)
endif()

# ビルドした VST3 / AU / CLAP などを、このユーザーのプラグインフォルダへコピーする（DAW ですぐ試すため）。
# macOS の配布ビルド（build_macos.zsh）は OFF にする。~/Library に残った署名なしの CLAP があると、
# REAPER では /Library のインストール版の CLAP まで使えなくなる。
option(ZEROCOMP_COPY_PLUGIN_AFTER_BUILD "Copy the built plugins to the user's plug-in folders" ON)

# プラグイン定義（JUCE v8）
juce_add_plugin(ZeroComp
    VERSION ${PROJECT_VERSION}
    PRODUCT_NAME "ZeroComp"
    COMPANY_NAME "Jun Murakami"
    BUNDLE_ID "com.junmurakami.zerocomp"
    PLUGIN_MANUFACTURER_CODE Jmbc
    PLUGIN_CODE ZrCp
    FORMATS ${ZEROCOMP_FORMATS}
    LV2URI "https://junmurakami.com/apps/zerocomp"
    PLUGIN_AU_MAIN_TYPE "aufx"
    VST3_CATEGORIES "Fx" "Dynamics"
    AAX_CATEGORY "AAX_ePlugInCategory_Dynamics"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD ${ZEROCOMP_COPY_PLUGIN_AFTER_BUILD}
    ${ICON_ARGS}

    # WebView 利用
    NEEDS_WEB_BROWSER TRUE
    NEEDS_WEBVIEW2 TRUE
)

juce_generate_juce_header(ZeroComp)

# CLAP ターゲット生成（clap-juce-extensions 経由・Windows / macOS / Linux 全て）
clap_juce_extensions_plugin(TARGET ZeroComp
    CLAP_ID "com.junmurakami.zerocomp"
    CLAP_FEATURES audio-effect compressor)

# ソースファイル
target_sources(ZeroComp PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/PluginEditor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/PluginEditor.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/PluginProcessor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/util/BypassSwitch.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/util/DiagnosticLog.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/util/DiagnosticLog.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/util/DlError.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/util/WebViewStartupMonitor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/util/WebViewStartupMonitor.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/PluginProcessor.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ParameterIDs.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/KeyEventForwarder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/KeyEventForwarder.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/dsp/Compressor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/dsp/Compressor.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/dsp/DetectorFilter.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/dsp/DetectorFilter.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/dsp/MomentaryProcessor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/dsp/MomentaryProcessor.h
)

if(APPLE)
    target_sources(ZeroComp PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/KeyEventForwarder_mac.mm
    )
endif()

# バージョン情報ヘッダの生成
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Version.h.in
    ${CMAKE_CURRENT_BINARY_DIR}/Version.h
    @ONLY
)

target_include_directories(ZeroComp PRIVATE
    ${ZEROCOMP_SRC_DIR}
    ${ZEROCOMP_SRC_DIR}/dsp
    ${CMAKE_CURRENT_BINARY_DIR}
)

target_include_directories(ZeroComp SYSTEM PUBLIC ${JUCE_MODULES_DIR})

target_link_libraries(ZeroComp
    PRIVATE
        juce::juce_audio_basics
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_core
        juce::juce_data_structures
        juce::juce_dsp
        juce::juce_events
        juce::juce_graphics
        juce::juce_gui_basics
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

# Linux: KeyEventForwarder の X11 キーイベント合成送出（XSendEvent 等）に libX11 を明示リンク。
#  JUCE はプラグインターゲットへ X11 を直接リンクしないため、自前で追加する。
if(UNIX AND NOT APPLE)
    find_package(X11 REQUIRED)
    target_link_libraries(ZeroComp PRIVATE ${X11_LIBRARIES})
    target_include_directories(ZeroComp PRIVATE ${X11_INCLUDE_DIR})
endif()

# macOS: ヘッダパッド確保（署名/wraptool 対策）
if(APPLE)
    if (TARGET ZeroComp)
        target_link_options(ZeroComp PRIVATE -Wl,-headerpad,578)
        target_link_libraries(ZeroComp PUBLIC "-framework ApplicationServices")
    endif()

    foreach(wrapperTarget IN ITEMS ZeroComp_VST3 ZeroComp_AU ZeroComp_Standalone ZeroComp_AAX)
        if (TARGET ${wrapperTarget})
            target_link_options(${wrapperTarget} PRIVATE -Wl,-headerpad,578)
            target_link_libraries(${wrapperTarget} PRIVATE "-framework ApplicationServices")
        endif()
    endforeach()
endif()

# 共通コンパイル定義（WebView 有効化）
target_compile_definitions(ZeroComp PUBLIC
    JUCE_WEB_BROWSER=1
    JUCE_USE_CURL=0
    JUCE_USE_OPUS=0   # JUCE 9 で増えた Opus と WebP は使わない（入れると約 1 MB 増える）
    JUCE_USE_WEBP=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_WIN_PER_MONITOR_DPI_AWARE=1
    $<$<OR:$<CONFIG:Debug>,$<CONFIG:RelWithDebInfo>>:JUCE_DEBUG=1>
    $<$<PLATFORM_ID:Windows>:JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1>

    JucePlugin_ManufacturerCode=0x4a6d6263
    JucePlugin_PluginCode=0x5a724370
    JucePlugin_IsSynth=0
    JucePlugin_WantsMidiInput=0
    JucePlugin_ProducesMidiOutput=0
    JucePlugin_IsMidiEffect=0
    JucePlugin_EditorRequiresKeyboardFocus=1
)

# Dev/Prod の読み分け
target_compile_definitions(ZeroComp PRIVATE
    $<$<CONFIG:Debug>:ZEROCOMP_DEV_MODE=1>
    $<$<CONFIG:Debug>:LOCAL_DEV_SERVER_ADDRESS="http://127.0.0.1:5173">
    $<$<NOT:$<CONFIG:Debug>>:ZEROCOMP_DEV_MODE=0>
)

# WebView 埋め込み用 ZIP の作成
set(WEBVIEW_FILES_ZIP_NAME "webview_files.zip")
set(TARGET_WEBVIEW_FILES_ZIP_PATH "${CMAKE_BINARY_DIR}/${WEBVIEW_FILES_ZIP_NAME}")
cmake_path(ABSOLUTE_PATH WEBVIEW_FILES_SOURCE_DIR NORMALIZE OUTPUT_VARIABLE PUBLIC_PATH )
cmake_path(GET PUBLIC_PATH PARENT_PATH WORKING_DIRECTORY)

if (NOT DEFINED ZEROCOMP_WEBVIEW_INITIAL_CLEAN_DONE OR NOT ZEROCOMP_WEBVIEW_INITIAL_CLEAN_DONE)
    if (EXISTS "${TARGET_WEBVIEW_FILES_ZIP_PATH}")
        file(REMOVE "${TARGET_WEBVIEW_FILES_ZIP_PATH}")
    endif()
    set(ZEROCOMP_WEBVIEW_INITIAL_CLEAN_DONE ON CACHE BOOL "Initial WebView zip clean executed" FORCE)
endif()

file(GLOB_RECURSE WEBVIEW_ASSETS CONFIGURE_DEPENDS
    "${WEBVIEW_FILES_SOURCE_DIR}/**/*")

add_custom_command(
    OUTPUT "${TARGET_WEBVIEW_FILES_ZIP_PATH}"
    COMMAND ${CMAKE_COMMAND} -E tar cvf
            "${TARGET_WEBVIEW_FILES_ZIP_PATH}"
            --format=zip
            "${PUBLIC_PATH}"
    DEPENDS ${WEBVIEW_ASSETS}
    WORKING_DIRECTORY "${WORKING_DIRECTORY}"
    COMMENT "Zipping WebView files (up-to-date aware)..."
    VERBATIM
)

add_custom_target(ZipWebViewFiles
    DEPENDS "${TARGET_WEBVIEW_FILES_ZIP_PATH}"
)

cmake_path(GET PUBLIC_PATH FILENAME ZIPPED_FILES_PREFIX)
target_compile_definitions(ZeroComp PRIVATE
    $<$<NOT:$<CONFIG:Debug>>:ZIPPED_FILES_PREFIX="${ZIPPED_FILES_PREFIX}/">
)

juce_add_binary_data(WebViewFiles
    HEADER_NAME WebViewFiles.h
    NAMESPACE webview_files
    SOURCES ${TARGET_WEBVIEW_FILES_ZIP_PATH}
)
add_dependencies(WebViewFiles ZipWebViewFiles)

target_link_libraries(ZeroComp PRIVATE
    $<$<NOT:$<OR:$<CONFIG:Debug>,$<CONFIG:RelWithDebInfo>>>:WebViewFiles>
)

# スマホリモート（JmRemote）の製品結線層
if(ZEROCOMP_ENABLE_REMOTE)
    target_sources(ZeroComp PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/remote/ZeroCompRemote.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/remote/ZeroCompRemote.h)
    target_link_libraries(ZeroComp PRIVATE jmremote::juce_adapter)
    target_compile_definitions(ZeroComp PRIVATE ZEROCOMP_ENABLE_REMOTE=1)
endif()

# Windows 固有設定
if(WIN32)
    target_compile_definitions(ZeroComp PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
    )
    target_compile_options(ZeroComp PRIVATE
        /utf-8
    )
    target_link_libraries(ZeroComp PRIVATE Dbghelp)

    # CLAP ラッパー(clap-juce-wrapper.cpp)は clap-juce-extensions 側で ZeroComp_CLAP
    # ターゲットとしてコンパイルされ、上の ZeroComp への /utf-8 が届かない。DPI パッチが
    # UTF-8 の日本語コメントを追加しているため、MSVC が既定コードページ(CP932)で解釈すると
    # コメントが後続コードを飲み込み C2059/C3861 等で壊れる。CLAP にも /utf-8 を明示する。
    if(TARGET ZeroComp_CLAP)
        target_compile_options(ZeroComp_CLAP PRIVATE /utf-8)
    endif()
endif()

if(MSVC)
    foreach(wrapperTarget IN ITEMS ZeroComp ZeroComp_VST3 ZeroComp_Standalone ZeroComp_AAX)
        if (TARGET ${wrapperTarget})
            target_compile_options(${wrapperTarget} PRIVATE
                $<$<CONFIG:Debug>:/Zi>
                $<$<CONFIG:Release>:/Zi>
                $<$<CONFIG:RelWithDebInfo>:/Zi>
                $<$<CONFIG:MinSizeRel>:/Zi>
            )
            target_link_options(${wrapperTarget} PRIVATE
                $<$<CONFIG:Debug>:/DEBUG:FULL>
                $<$<CONFIG:Release>:/DEBUG:FULL>
                $<$<CONFIG:RelWithDebInfo>:/DEBUG:FULL>
                $<$<CONFIG:MinSizeRel>:/DEBUG:FULL>
            )
        endif()
    endforeach()
endif()
