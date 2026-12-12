// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画ファイル（fragmented MP4、ISO/IEC 14496-12）のボックスの種類と、書き手と読み手が
// 同じ値を使う約束（トラックの番号、時間の単位、サンプルの印）。書き出し（fmp4_writer）と
// 読み取り（fmp4_reader）の両方がここを見て、形式の知識を 1 か所に保つ（AGENTS.md 4.4）。
#pragma once

#include <cstdint>
#include <string_view>

namespace vocroz::video::wire {

/// ボックスの種類（4 文字のコード）を 32 ビットの値にする。
[[nodiscard]] constexpr std::uint32_t fourcc(std::string_view code) noexcept {
    return (static_cast<std::uint32_t>(static_cast<unsigned char>(code[0])) << 24) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(code[1])) << 16) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(code[2])) << 8) |
           static_cast<std::uint32_t>(static_cast<unsigned char>(code[3]));
}

inline constexpr std::uint32_t kBoxFtyp = fourcc("ftyp");
inline constexpr std::uint32_t kBoxMoov = fourcc("moov");
inline constexpr std::uint32_t kBoxMvhd = fourcc("mvhd");
inline constexpr std::uint32_t kBoxTrak = fourcc("trak");
inline constexpr std::uint32_t kBoxTkhd = fourcc("tkhd");
inline constexpr std::uint32_t kBoxEdts = fourcc("edts");
inline constexpr std::uint32_t kBoxElst = fourcc("elst");
inline constexpr std::uint32_t kBoxMdia = fourcc("mdia");
inline constexpr std::uint32_t kBoxMdhd = fourcc("mdhd");
inline constexpr std::uint32_t kBoxHdlr = fourcc("hdlr");
inline constexpr std::uint32_t kBoxMinf = fourcc("minf");
inline constexpr std::uint32_t kBoxVmhd = fourcc("vmhd");
inline constexpr std::uint32_t kBoxSmhd = fourcc("smhd");
inline constexpr std::uint32_t kBoxDinf = fourcc("dinf");
inline constexpr std::uint32_t kBoxDref = fourcc("dref");
inline constexpr std::uint32_t kBoxUrl = fourcc("url ");
inline constexpr std::uint32_t kBoxStbl = fourcc("stbl");
inline constexpr std::uint32_t kBoxStsd = fourcc("stsd");
inline constexpr std::uint32_t kBoxStts = fourcc("stts");
inline constexpr std::uint32_t kBoxStsc = fourcc("stsc");
inline constexpr std::uint32_t kBoxStsz = fourcc("stsz");
inline constexpr std::uint32_t kBoxStco = fourcc("stco");
inline constexpr std::uint32_t kBoxAvc1 = fourcc("avc1");
inline constexpr std::uint32_t kBoxAvcC = fourcc("avcC");
inline constexpr std::uint32_t kBoxMp4a = fourcc("mp4a");
inline constexpr std::uint32_t kBoxEsds = fourcc("esds");
inline constexpr std::uint32_t kBoxMvex = fourcc("mvex");
inline constexpr std::uint32_t kBoxTrex = fourcc("trex");
inline constexpr std::uint32_t kBoxMoof = fourcc("moof");
inline constexpr std::uint32_t kBoxMfhd = fourcc("mfhd");
inline constexpr std::uint32_t kBoxTraf = fourcc("traf");
inline constexpr std::uint32_t kBoxTfhd = fourcc("tfhd");
inline constexpr std::uint32_t kBoxTfdt = fourcc("tfdt");
inline constexpr std::uint32_t kBoxTrun = fourcc("trun");
inline constexpr std::uint32_t kBoxMdat = fourcc("mdat");
inline constexpr std::uint32_t kBoxMfra = fourcc("mfra");
inline constexpr std::uint32_t kBoxTfra = fourcc("tfra");
inline constexpr std::uint32_t kBoxMfro = fourcc("mfro");
inline constexpr std::uint32_t kBoxFree = fourcc("free");

inline constexpr std::uint32_t kHandlerVideo = fourcc("vide");
inline constexpr std::uint32_t kHandlerSound = fourcc("soun");

/// ボックスの頭（32 ビットの大きさと種類）の長さ。
inline constexpr std::uint32_t kBoxHeaderBytes = 8;
/// 大きさの欄が 1 のときに続く、64 ビットの大きさの欄を含めた頭の長さ。
inline constexpr std::uint32_t kLargeBoxHeaderBytes = 16;

/// 映像と音声のトラックの番号。録画のファイルは常にこの 2 本を持つ。
inline constexpr std::uint32_t kVideoTrackId = 1;
inline constexpr std::uint32_t kAudioTrackId = 2;

/// tfhd の印: データの位置を moof の先頭から数える（default-base-is-moof）。
/// フラグメントが自分だけで位置を決められ、前のフラグメントを読まずに切り出せるようにするため。
inline constexpr std::uint32_t kTfhdDefaultBaseIsMoof = 0x020000;
/// trun の印。
inline constexpr std::uint32_t kTrunDataOffset = 0x000001;
inline constexpr std::uint32_t kTrunFirstSampleFlags = 0x000004;
inline constexpr std::uint32_t kTrunSampleDuration = 0x000100;
inline constexpr std::uint32_t kTrunSampleSize = 0x000200;
inline constexpr std::uint32_t kTrunSampleFlags = 0x000400;
inline constexpr std::uint32_t kTrunSampleCompositionOffset = 0x000800;

/// サンプルの印（sample_flags）。単独で復号できるサンプル（IDR、AAC のフレーム）は
/// sample_depends_on = 2、ほかに頼るサンプルは sample_depends_on = 1 と
/// sample_is_non_sync_sample = 1。
inline constexpr std::uint32_t kSampleFlagsSync = 0x02000000;
inline constexpr std::uint32_t kSampleFlagsNonSync = 0x01010000;
/// sample_is_non_sync_sample のビット。
inline constexpr std::uint32_t kSampleFlagNonSyncBit = 0x00010000;

}  // namespace vocroz::video::wire
