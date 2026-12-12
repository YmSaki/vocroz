# SPDX-License-Identifier: AGPL-3.0-only
#
# 共有モジュール群。apps からのみ参照され、modules 同士の依存は
# AGENTS.md の「依存の向き」に従う。
add_subdirectory(common)
add_subdirectory(win32-support)
add_subdirectory(audio-core)
add_subdirectory(transport)
add_subdirectory(update)
add_subdirectory(control-protocol)
add_subdirectory(ipc)
add_subdirectory(webui)
add_subdirectory(session)
add_subdirectory(device)
add_subdirectory(capture)
add_subdirectory(persistence)
add_subdirectory(network)
add_subdirectory(plugin-host)
add_subdirectory(media)
add_subdirectory(video)
add_subdirectory(video-io)
