# ApplyClapPatch.cmake
# ------------------------------------------------------------------------------
# JUCE 9 が CLAP を正式対応するまでの暫定運用。
# clap-juce-extensions（submodule）への修正パッチ（ファイル名は歴史的に windows-dpi だが、
# 現在は次の4つを束ねる）を configure のたびに冪等適用する。
#   1) Windows DPI 二重スケール修正（setScaleFactor を掛けずピアスケール一本化）
#   2) guiSetSize の Linux ゲート解除（Linux では枠リサイズを無効化＝guiCanResize=false に
#      するが、自前 WebUI ハンドルの request_resize 往復で来る set_size は honor させるため、
#      Linux のみ editor->isResizable() ゲートをスキップする）
#   3) バイパスの打ち消し防止（REAPER は、プラグインが BYPASS を変えた直後のブロックで変更前の値を送り返す。
#      スマホで ON にしたバイパスがときどき OFF に戻り、REAPER だけがバイパス中になっていた）
#   4) 倍率の違うモニターの境目で窓が行き来しても、エディターの大きさを保つ（Windows。REAPER は、倍率が変わったあとに
#      前の倍率で頼まれた大きさを送ってくる。VST3 の juce-vst3-windows-dpi-moves と同じ守り。Bitwig では、自分の窓が
#      前の倍率のピクセル数を新しい倍率で読み直すので、その大きさも採用しない）
#
# 重要 — なぜ submodule の git（checkout/apply）を「適用」に使わないか（ApplyJucePatch.cmake と同方針）:
#   (a) gitfile の解決: コンテナ内でも相対 gitdir は解決できるが、
#   (b) 兄弟リポは reference clone のため .git/modules/*/objects/info/alternates が
#       「ホスト絶対パス」(例: /home/jun/code/MixCompare/.git/modules/...) を指す。
#       コンテナには自リポしかマウントされないので object が読めず、git 2.34 の
#       `checkout -- .` は object 読取失敗時に作業ツリーのファイルを削除したまま
#       rc=255 で失敗する（2026-07-05 に兄弟5リポ全部で発生・再現確認済み）。
#   そこで「外側リポの git」で `git apply --directory=clap-juce-extensions` する。
#   git apply は object DB を読まないため alternates に依存しない。
#
# 冪等性: `git apply --reverse --check`（成功＝適用済み）で判定し、未適用のときのみ apply。
#
# 改行: パッチと対象ファイルの改行は環境で変わる。パッチは .gitattributes（eol=crlf）で CRLF、
#   親 ../JuceMasterPatches から同期すると LF。対象は submodule の取り出し方しだいで、Windows の
#   autocrlf=true なら CRLF、macOS / Linux なら LF。食い違うと git apply は context 不一致で
#   失敗する（素のクローンの macOS / Linux で configure が止まっていた。2026-12-21 に Mac で確認）。
#   そこで LF 版と CRLF 版のパッチをビルドフォルダに作り、対象に合う方を当てる。
#   core.autocrlf=false を渡すので、対象の改行は適用後も変わらない。
#
# 自動リカバリ（forward 失敗時、ApplyJucePatch.cmake と同方針）:
#   パッチが当たらない典型は「旧版パッチが焼き込まれたまま」または「対象ファイルの中で
#   改行が混ざっている」。forward が失敗したら、パッチが触るファイルだけを submodule の
#   HEAD から pristine に戻して再適用する。
#   ただし上記 (b) の通り submodule git checkout は container で破壊的になりうるため、
#   `cat-file -e HEAD:<file>` で object DB が読める時のみ checkout する（読めない＝
#   container/reference-clone では checkout を skip し、手動 clean 手順を添えて FATAL）。
#
# 単一ソース: 親 ../JuceMasterPatches にマスターがあれば、まずローカル patches/ へ上書き同期。
# JUCE 9 用は patches/juce-9/（ApplyJucePatch.cmake が決める JUCE_PATCH_SUBDIR）。JUCE 9 には 2026-07 以降の
#   clap-juce-extensions が必要で、そちらはピアを等倍に固定する（#183 / #209）。上の 1) と両立しないので外す。
# 使い方: ApplyJucePatch.cmake の「後」、add_subdirectory(clap-juce-extensions ...) の「前」で include すること。
# ------------------------------------------------------------------------------

set(CJE_DIR_NAME     "clap-juce-extensions")
set(CJE_DIR          "${CMAKE_CURRENT_SOURCE_DIR}/${CJE_DIR_NAME}")
set(CJE_PATCH_NAME   "clap-juce-extensions-windows-dpi.patch")
set(CJE_PATCH_LOCAL  "${CMAKE_CURRENT_SOURCE_DIR}/patches/${JUCE_PATCH_SUBDIR}${CJE_PATCH_NAME}")
set(CJE_PATCH_MASTER "${CMAKE_CURRENT_SOURCE_DIR}/../JuceMasterPatches/${JUCE_PATCH_SUBDIR}${CJE_PATCH_NAME}")

# 1) 大元(親 ../JuceMasterPatches)があればローカル patches/ へ上書き同期（host のみ。container では
#    ../JuceMasterPatches が無いので skip、ローカル patches/ はリポジトリと一緒にマウントされている）。
if(EXISTS "${CJE_PATCH_MASTER}")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/patches/${JUCE_PATCH_SUBDIR}")
    configure_file("${CJE_PATCH_MASTER}" "${CJE_PATCH_LOCAL}" COPYONLY)
    message(STATUS "clap patch: synced from master (${CJE_PATCH_MASTER})")
endif()

# パッチの LF 版と CRLF 版を ${CJE_PATCH_EOL_DIR}/{LF,CRLF}/ に作る（中身は改行以外同じ）。
set(CJE_PATCH_EOL_DIR "${CMAKE_CURRENT_BINARY_DIR}/clap-patch")
function(_clap_write_eol_variants)
    file(READ "${CJE_PATCH_LOCAL}" _text)
    string(REPLACE "\r\n" "\n" _text "${_text}")
    # file(WRITE) は Windows で改行を変えるので、改行を指定できる file(CONFIGURE) で書く。
    # パッチの中の @...@ が変数として置き換わらないよう、@ を一度変数にして元に戻させる。
    string(REPLACE "@" "@CJE_AT@" _text "${_text}")
    set(CJE_AT "@")
    foreach(_eol IN ITEMS LF CRLF)
        file(CONFIGURE OUTPUT "${CJE_PATCH_EOL_DIR}/${_eol}/${CJE_PATCH_NAME}"
            CONTENT "${_text}" @ONLY NEWLINE_STYLE ${_eol})
    endforeach()
endfunction()

# reverse-check で適用済みなら skip、未適用なら forward。どちらも LF 版と CRLF 版を順に試す
# （対象の改行と合う方だけが通る）。forward 失敗で _ok_var=FALSE。
function(_clap_apply _ok_var)
    set(_git_apply "${GIT_EXECUTABLE}" -c core.autocrlf=false apply --directory=${CJE_DIR_NAME} -p1)
    foreach(_eol IN ITEMS LF CRLF)
        execute_process(
            COMMAND ${_git_apply} --reverse --check "${CJE_PATCH_EOL_DIR}/${_eol}/${CJE_PATCH_NAME}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            RESULT_VARIABLE _rev ERROR_QUIET OUTPUT_QUIET)
        if(_rev EQUAL 0)
            message(STATUS "clap patch: already applied ${CJE_PATCH_NAME} (${_eol})")
            set(${_ok_var} TRUE PARENT_SCOPE)
            return()
        endif()
    endforeach()
    set(_errors "")
    foreach(_eol IN ITEMS LF CRLF)
        execute_process(
            COMMAND ${_git_apply} "${CJE_PATCH_EOL_DIR}/${_eol}/${CJE_PATCH_NAME}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            RESULT_VARIABLE _app ERROR_VARIABLE _err)
        if(_app EQUAL 0)
            message(STATUS "clap patch: applied ${CJE_PATCH_NAME} (${_eol})")
            set(${_ok_var} TRUE PARENT_SCOPE)
            return()
        endif()
        string(APPEND _errors "[${_eol}]\n${_err}")
    endforeach()
    message(STATUS "clap patch: could not apply ${CJE_PATCH_NAME}\n${_errors}")
    set(${_ok_var} FALSE PARENT_SCOPE)
endfunction()

# 2) 外側リポジトリの git で submodule 配下へ apply（冪等 + forward 失敗時は自動リカバリ）
if(EXISTS "${CJE_PATCH_LOCAL}" AND IS_DIRECTORY "${CJE_DIR}")
    find_package(Git QUIET)
    if(NOT Git_FOUND)
        message(FATAL_ERROR "clap patch: Git not found — patch cannot be applied")
    endif()

    # パッチが触るファイル集合を収集（`+++ b/<path>` 行。末尾 CR / タブ以降を除去）。リカバリ用。
    set(_touched_files "")
    file(STRINGS "${CJE_PATCH_LOCAL}" _plus_lines REGEX "^\\+\\+\\+ b/")
    foreach(_pl IN LISTS _plus_lines)
        string(REGEX REPLACE "^\\+\\+\\+ b/" "" _pf "${_pl}")
        string(REGEX REPLACE "[ \t\r].*$" "" _pf "${_pf}")
        if(_pf)
            list(APPEND _touched_files "${_pf}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _touched_files)

    # 第1パス（高速路）: そのまま適用を試みる
    _clap_write_eol_variants()
    _clap_apply(_pass_ok)

    # 第2パス（リカバリ）: 触るファイルを pristine に戻して再適用（object DB が読める時のみ）
    if(NOT _pass_ok AND _touched_files)
        # 破壊的回避: submodule の HEAD blob が読める時だけ checkout する（上記 (b) 参照）。
        set(_objects_ok TRUE)
        foreach(_pf IN LISTS _touched_files)
            execute_process(
                COMMAND "${GIT_EXECUTABLE}" cat-file -e "HEAD:${_pf}"
                WORKING_DIRECTORY "${CJE_DIR}"
                RESULT_VARIABLE _cf ERROR_QUIET OUTPUT_QUIET)
            if(NOT _cf EQUAL 0)
                set(_objects_ok FALSE)
            endif()
        endforeach()

        if(_objects_ok)
            message(STATUS "clap patch: apply failed — restoring touched files to pristine and retrying: ${_touched_files}")
            execute_process(
                COMMAND "${GIT_EXECUTABLE}" checkout HEAD -- ${_touched_files}
                WORKING_DIRECTORY "${CJE_DIR}"
                RESULT_VARIABLE _co ERROR_VARIABLE _coerr)
            if(NOT _co EQUAL 0)
                message(STATUS "clap patch: could not reset via submodule git\n${_coerr}")
            endif()
            _clap_apply(_pass_ok)
        else()
            message(STATUS "clap patch: submodule object DB not readable "
                           "(expected under Docker/reference-clone) — skipping destructive checkout")
        endif()
    endif()

    if(NOT _pass_ok)
        message(FATAL_ERROR
            "clap patch: FAILED to apply ${CJE_PATCH_NAME} even after recovery — refusing to "
            "build without it.\n"
            "  1) 上の [LF] / [CRLF] の git のエラーを確認（対象の改行が混ざっていないか、旧版のパッチが当たっていないか）\n"
            "  2) submodule 作業ツリーを手動 clean して再 configure: `git -C clap-juce-extensions checkout -- .`")
    endif()
endif()
