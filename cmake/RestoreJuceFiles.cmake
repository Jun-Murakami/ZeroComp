# ---------------------------------------------------------------------------
# JUCE（submodule）のうち、フォルダ同期で届かないファイルを submodule の git から取り出す。
#
# Syncthing の除外設定に build と dist があり、Windows と macOS では大文字小文字を区別しないため、
# JUCE の extras/Build と webview-interop/dist は別のマシンへ届かない。すると古い JUCE の CMake
# ファイルが残り、JUCE を上げたあとに別のマシンだけビルドが失敗する
# （例: "Missing JUCE_WEBVIEW_INTEROP_LIBRARY_VERSION definition"）。.git は同期されるので、そこから戻す。
#
# 書き込むのは下の 2 つのフォルダだけで、submodule の index や HEAD は変えない。index も別のマシンの古いものに
# 置き換わることがあるので、比べるときは HEAD から作った一時的な index を使う。
# git clone + submodule update で取り出した JUCE では差分がないので何もしない。
# ---------------------------------------------------------------------------
set(_juce_dir "${CMAKE_CURRENT_SOURCE_DIR}/JUCE")
set(_juce_unsynced extras/Build modules/juce_gui_extra/native/typescript/webview-interop/dist)

find_package(Git QUIET)

if(GIT_FOUND AND EXISTS "${_juce_dir}/.git")
    # 同期やコンテナではフォルダの所有者が違うことがあるので safe.directory をこの実行だけ許可する
    set(_juce_index "${CMAKE_CURRENT_BINARY_DIR}/juce-unsynced-files.index")
    set(_juce_git "${CMAKE_COMMAND}" -E env "GIT_INDEX_FILE=${_juce_index}"
        "${GIT_EXECUTABLE}" -c safe.directory=* -C "${_juce_dir}")

    # JUCE 8 には webview-interop がないので、固定しているコミットにあるフォルダだけを対象にする
    set(_juce_paths "")
    foreach(_path IN LISTS _juce_unsynced)
        execute_process(COMMAND ${_juce_git} cat-file -e "HEAD:${_path}"
            RESULT_VARIABLE _juce_result OUTPUT_QUIET ERROR_QUIET)
        if(_juce_result EQUAL 0)
            list(APPEND _juce_paths "${_path}")
        endif()
    endforeach()

    if(_juce_paths)
        file(REMOVE "${_juce_index}")
        execute_process(COMMAND ${_juce_git} read-tree HEAD OUTPUT_QUIET ERROR_QUIET)

        # 0 = 同じ、1 = 違う、それ以外 = git が使えない
        execute_process(COMMAND ${_juce_git} diff --quiet HEAD -- ${_juce_paths}
            RESULT_VARIABLE _juce_result OUTPUT_QUIET ERROR_QUIET)

        if(_juce_result EQUAL 1)
            set(_juce_tar "${CMAKE_CURRENT_BINARY_DIR}/juce-unsynced-files.tar")
            execute_process(COMMAND ${_juce_git} archive --format=tar -o "${_juce_tar}" HEAD ${_juce_paths}
                RESULT_VARIABLE _juce_result ERROR_VARIABLE _juce_error)

            if(_juce_result EQUAL 0)
                file(ARCHIVE_EXTRACT INPUT "${_juce_tar}" DESTINATION "${_juce_dir}")
                file(REMOVE "${_juce_tar}")
                # 古い JUCE のソースから作った juceaide を使い回さない
                file(REMOVE_RECURSE "${CMAKE_CURRENT_BINARY_DIR}/JUCE/tools")
                message(STATUS "juce files: restored from the submodule's git (${_juce_paths})")
            else()
                message(WARNING "juce files: could not restore ${_juce_paths}\n${_juce_error}")
            endif()
        endif()

        file(REMOVE "${_juce_index}")
    endif()
endif()

# git が使えなかったときも、分かりにくいコンパイルエラーになる前に止める
if(EXISTS "${_juce_dir}/modules/juce_gui_extra/native/typescript/webview-interop/package.json")
    file(STRINGS "${_juce_dir}/extras/Build/CMake/JUCEModuleSupport.cmake" _juce_match
        REGEX "JUCE_WEBVIEW_INTEROP_LIBRARY_VERSION" LIMIT_COUNT 1)
    if(NOT _juce_match)
        message(FATAL_ERROR
            "JUCE/extras/Build is older than the rest of JUCE (a folder sync that ignores 'build' does not deliver it). "
            "Restore it with:\n  git -C JUCE archive HEAD extras/Build | tar -x -C JUCE")
    endif()
endif()
