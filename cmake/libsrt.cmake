# SPDX-License-Identifier: AGPL-3.0-only
#
# libsrt（SRT のプロトコルの実装）を取得し、ターゲット srt::srt を定義する。使用してよい範囲は
# video-io だけで、映像の外部出力の SRT の送信にだけ使う（AGENTS.md 4.2、
# docs/adr/0046-video-architecture.md）。暗号のバックエンドは Mbed TLS（cmake/mbedtls.cmake）。
# Windows のアダプター（modules/video-io/src/win/）だけが使うので、Windows のビルドでだけ取得する。
# タグで浅く取得し、コミットのハッシュを検査する（docs/adr/0010-external-libraries.md）。
include(${CMAKE_CURRENT_LIST_DIR}/mbedtls.cmake)

if(NOT TARGET srt::srt)
  set(ENABLE_APPS OFF CACHE BOOL "" FORCE)
  set(ENABLE_SHARED OFF CACHE BOOL "" FORCE)
  set(ENABLE_STATIC ON CACHE BOOL "" FORCE)
  set(ENABLE_ENCRYPTION ON CACHE BOOL "" FORCE)
  # libsrt のログは passphrase などを出しうるうえ、出力先を vocroz の Logger に揃えられないので、
  # ログの機能ごとビルドしない。
  set(ENABLE_LOGGING OFF CACHE BOOL "" FORCE)
  # Windows でも pthreads を使わず、C++ の標準のスレッドと時刻を使う。
  set(ENABLE_CXX11 ON CACHE BOOL "" FORCE)
  set(ENABLE_STDCXX_SYNC ON CACHE BOOL "" FORCE)
  set(ENABLE_UNITTESTS OFF CACHE BOOL "" FORCE)
  set(USE_ENCLIB mbedtls CACHE STRING "" FORCE)
  # 取得した Mbed TLS のターゲットを使わせる。SSL_LIBRARY_DIRS を空でなくすると、libsrt は
  # find_package(MbedTLS) でインストール済みのものを探さない。
  set(SSL_LIBRARY_DIRS "${mbedtls_BINARY_DIR}")
  set(SSL_INCLUDE_DIRS "${mbedtls_SOURCE_DIR}/include")
  set(SSL_LIBRARIES mbedtls mbedx509 mbedcrypto)

  FetchContent_Declare(srt
    GIT_REPOSITORY https://github.com/Haivision/srt.git
    GIT_TAG v1.5.7
    GIT_SHALLOW TRUE
    SYSTEM)  # 外部ヘッダーの警告を出さない
  FetchContent_MakeAvailable(srt)
  vocroz_verify_git_revision(srt "${srt_SOURCE_DIR}"
    899348d8318eb9a3c5a5b6ec43c4a1114288773a)

  # libsrt の静的ライブラリ（srt_static）は公開ヘッダーの場所を持たないので、インストールと同じ
  # ヘッダーだけをビルドディレクトリに集め、それを include の場所にするターゲットを作る。
  # srt.h は生成される version.h と、Windows では win/ の下のヘッダーを読む。
  set(_vocroz_srt_include "${CMAKE_BINARY_DIR}/_deps/srt-include")
  file(MAKE_DIRECTORY "${_vocroz_srt_include}/win")
  file(COPY
    "${srt_SOURCE_DIR}/srtcore/srt.h"
    "${srt_SOURCE_DIR}/srtcore/platform_sys.h"
    "${srt_SOURCE_DIR}/srtcore/logging_api.h"
    "${srt_BINARY_DIR}/version.h"
    DESTINATION "${_vocroz_srt_include}")
  file(COPY
    "${srt_SOURCE_DIR}/common/win/wintime.h"
    "${srt_SOURCE_DIR}/common/win/syslog_defs.h"
    DESTINATION "${_vocroz_srt_include}/win")
  add_library(vocroz_srt INTERFACE)
  add_library(srt::srt ALIAS vocroz_srt)
  target_include_directories(vocroz_srt SYSTEM INTERFACE "${_vocroz_srt_include}")
  target_link_libraries(vocroz_srt INTERFACE srt_static)
  unset(_vocroz_srt_include)
endif()
