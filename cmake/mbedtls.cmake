# SPDX-License-Identifier: AGPL-3.0-only
#
# Mbed TLS を取得し、ターゲット mbedtls、mbedx509、mbedcrypto を定義する。libsrt の暗号（AES と
# passphrase からの鍵の導出）のバックエンドとしてだけ使い、vocroz のコードからは直接使わない
# （AGENTS.md 4.2、docs/adr/0046-video-architecture.md）。
# libsrt（cmake/libsrt.cmake）と同じく、Windows のビルドでだけ取得する。
# 3.6 系は長期サポートの版。リポジトリのサブモジュール（framework）がビルドに要るので、
# サブモジュールごと取得する。タグで浅く取得し、コミットのハッシュを検査する。
if(NOT TARGET mbedcrypto)
  set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
  set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
  # 既定は警告をエラーにする設定で、コンパイラの版によってはビルドが止まるので外す。
  set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
  set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
  set(USE_STATIC_MBEDTLS_LIBRARY ON CACHE BOOL "" FORCE)
  set(DISABLE_PACKAGE_CONFIG_AND_INSTALL ON CACHE BOOL "" FORCE)

  FetchContent_Declare(mbedtls
    GIT_REPOSITORY https://github.com/Mbed-TLS/mbedtls.git
    GIT_TAG v3.6.8
    GIT_SHALLOW TRUE
    SYSTEM)  # 外部ヘッダーの警告を出さない
  FetchContent_MakeAvailable(mbedtls)
  vocroz_verify_git_revision(mbedtls "${mbedtls_SOURCE_DIR}"
    82e69999f91126589a28b70dd75b69fbcabe2711)
endif()
