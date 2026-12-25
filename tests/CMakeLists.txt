# ユニットテスト（Catch2 v3）。プラグイン本体のコードをそのままリンクし、ホストと同じ入口
# （createPluginFilter）からプロセッサを作って確かめる。support/ は製品共通で同じ内容。
#
#   cmake --build <build> --config Debug --target ZeroComp-tests
#   ctest --test-dir <build> -C Debug --output-on-failure
set(TESTED_PLUGIN ZeroComp)

include(FetchContent)
FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.5.4
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(Catch2)

add_executable(${TESTED_PLUGIN}-tests
    support/CommonProcessorTests.cpp
    support/TestKit.cpp
    support/TestMain.cpp
    test_compressor.cpp
    test_meters.cpp
    test_web_demo.cpp)

# JUCE のモジュールは本体（${TESTED_PLUGIN}）の中でコンパイル済み。ヘッダの見え方だけ本体に合わせる
target_link_libraries(${TESTED_PLUGIN}-tests PRIVATE ${TESTED_PLUGIN} Catch2::Catch2)
target_compile_definitions(${TESTED_PLUGIN}-tests PRIVATE
    $<TARGET_PROPERTY:${TESTED_PLUGIN},COMPILE_DEFINITIONS>
    TESTS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(${TESTED_PLUGIN}-tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/support
    ${CMAKE_SOURCE_DIR}/wasm/src
    $<TARGET_PROPERTY:${TESTED_PLUGIN},INCLUDE_DIRECTORIES>)
if(MSVC)
    target_compile_options(${TESTED_PLUGIN}-tests PRIVATE /utf-8)
endif()

add_test(NAME ${TESTED_PLUGIN}-tests COMMAND ${TESTED_PLUGIN}-tests)

# --------------------------------------------------------------------------
# ビルド前段ゲート: 各プラグイン形式をビルドする前にテストを通し、失敗したらビルドを止める。
#
# テストが通ったら構成ごとのスタンプ（<build>/test-gate/<CONFIG>.stamp）を書き、テストの
# 実行ファイルとテストが読むデータ（tests/*.txt）が変わらない限り、次のビルドでは飛ばす。
# 形式ごとに cmake --build を呼ぶ配布ビルドでも 1 回しか走らない。失敗時はスタンプを
# 書かないので、次のビルドでもう一度走る。（Synth-80 の S80_TEST_GATE と同じ方式）
# --------------------------------------------------------------------------
if(ZEROCOMP_TEST_GATE)
    file(GLOB gate_data CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.txt)
    list(REMOVE_ITEM gate_data ${CMAKE_CURRENT_LIST_FILE})
    set(gate_dir ${CMAKE_BINARY_DIR}/test-gate)
    set(gate_stamp ${gate_dir}/$<CONFIG>.stamp)
    add_custom_command(
        OUTPUT ${gate_stamp}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${gate_dir}
        COMMAND ${CMAKE_CTEST_COMMAND} --test-dir ${CMAKE_CURRENT_BINARY_DIR}
                --build-config $<CONFIG> --output-on-failure
        COMMAND ${CMAKE_COMMAND} -E touch ${gate_stamp}
        # ターゲット名だけで実行ファイルへの依存も張られる。$<TARGET_FILE:> を書くと Linux で生成に失敗する
        DEPENDS ${TESTED_PLUGIN}-tests ${gate_data}
        COMMENT "Build gate: running the ${TESTED_PLUGIN} unit tests (code or test data changed)"
        VERBATIM)
    add_custom_target(${TESTED_PLUGIN}-test-gate DEPENDS ${gate_stamp})
    foreach(format IN ITEMS VST3 AU AAX LV2 CLAP Standalone)
        if(TARGET ${TESTED_PLUGIN}_${format})
            add_dependencies(${TESTED_PLUGIN}_${format} ${TESTED_PLUGIN}-test-gate)
        endif()
    endforeach()
endif()
