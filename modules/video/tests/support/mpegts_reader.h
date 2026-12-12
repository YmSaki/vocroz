// SPDX-License-Identifier: AGPL-3.0-only
//
// テストで MPEG-TS を読み戻す最小の読み取り。パケットの形（同期バイト、PID、連続性カウンター、
// 適応フィールド）を確かめ、PID ごとに PES を組み立て直して PTS と中身を取り出す。
// 受信側（配信ソフトや放送機器）が読むのと同じ規則で、組み立てたバイト列の誤りを見つけるために使う。
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vocroz::video::test {

/// 組み立て直した PES 1 つ。
struct ReadPes {
    std::uint16_t pid = 0;
    std::uint8_t stream_id = 0;
    std::uint64_t pts = 0;
    /// PES のヘッダーの後ろ。
    std::vector<std::uint8_t> payload;
    /// 先頭のパケットの PCR（あれば、基の値）。
    std::optional<std::uint64_t> pcr;
    bool random_access = false;
};

/// 読み取りの結果。
struct ReadTs {
    std::vector<ReadPes> pes;
    /// PSI のパケット（PID ごとの数）。
    std::map<std::uint16_t, std::size_t> psi_packets;
    /// PSI のセクション（PID ごとの最後のもの、pointer_field の後ろから CRC まで）。
    std::map<std::uint16_t, std::vector<std::uint8_t>> psi_sections;
    /// 形の誤り。空なら正しい。
    std::vector<std::string> errors;
};

/// TS のバイト列を読む。psi_pids の PID は PSI として、それ以外は PES として扱う。
inline ReadTs read_ts(std::span<const std::uint8_t> bytes,
                      std::span<const std::uint16_t> psi_pids) {
    constexpr std::size_t kPacket = 188;
    ReadTs result;
    if (bytes.size() % kPacket != 0) {
        result.errors.emplace_back("長さが 188 の倍数でない");
        return result;
    }
    std::map<std::uint16_t, std::uint8_t> counters;
    std::map<std::uint16_t, ReadPes> open;
    std::map<std::uint16_t, std::vector<std::uint8_t>> raw;
    const auto finish = [&](std::uint16_t pid) {
        auto it = raw.find(pid);
        if (it == raw.end()) {
            return;
        }
        const auto& data = it->second;
        ReadPes pes = open[pid];
        if (data.size() < 14 || data[0] != 0 || data[1] != 0 || data[2] != 1) {
            result.errors.emplace_back("PES の開始コードがない");
        } else {
            pes.stream_id = data[3];
            const std::size_t length = (static_cast<std::size_t>(data[4]) << 8) | data[5];
            if (length != 0 && length != data.size() - 6) {
                result.errors.emplace_back("PES_packet_length が中身と合わない");
            }
            const std::size_t header = data[8];
            if ((data[7] & 0x80) == 0) {
                result.errors.emplace_back("PTS がない");
            }
            pes.pts = (static_cast<std::uint64_t>(data[9] & 0x0E) << 29) |
                      (static_cast<std::uint64_t>(data[10]) << 22) |
                      (static_cast<std::uint64_t>(data[11] & 0xFE) << 14) |
                      (static_cast<std::uint64_t>(data[12]) << 7) | (data[13] >> 1);
            pes.payload.assign(data.begin() + static_cast<std::ptrdiff_t>(9 + header), data.end());
            pes.pid = pid;
            result.pes.push_back(std::move(pes));
        }
        raw.erase(it);
        open.erase(pid);
    };
    for (std::size_t at = 0; at < bytes.size(); at += kPacket) {
        const auto packet = bytes.subspan(at, kPacket);
        if (packet[0] != 0x47) {
            result.errors.emplace_back("同期バイトがない");
            return result;
        }
        const bool start = (packet[1] & 0x40) != 0;
        const auto pid = static_cast<std::uint16_t>(((packet[1] & 0x1F) << 8) | packet[2]);
        const std::uint8_t control = (packet[3] >> 4) & 0x03;
        const std::uint8_t counter = packet[3] & 0x0F;
        if (auto it = counters.find(pid);
            it != counters.end() && ((it->second + 1) & 0x0F) != counter) {
            result.errors.emplace_back("連続性カウンターが飛んだ");
        }
        counters[pid] = counter;
        std::size_t offset = 4;
        std::optional<std::uint64_t> pcr;
        bool random_access = false;
        if (control == 0x03) {
            const std::size_t length = packet[4];
            if (length > 183) {
                result.errors.emplace_back("適応フィールドが長すぎる");
                return result;
            }
            if (length > 0) {
                const std::uint8_t flags = packet[5];
                random_access = (flags & 0x40) != 0;
                if ((flags & 0x10) != 0) {
                    pcr = (static_cast<std::uint64_t>(packet[6]) << 25) |
                          (static_cast<std::uint64_t>(packet[7]) << 17) |
                          (static_cast<std::uint64_t>(packet[8]) << 9) |
                          (static_cast<std::uint64_t>(packet[9]) << 1) | (packet[10] >> 7);
                }
            }
            offset += 1 + length;
        } else if (control != 0x01) {
            result.errors.emplace_back("ペイロードのないパケット");
            continue;
        }
        const auto payload = packet.subspan(offset);
        bool is_psi = false;
        for (const auto psi : psi_pids) {
            is_psi = is_psi || psi == pid;
        }
        if (is_psi) {
            ++result.psi_packets[pid];
            if (!start || payload.empty()) {
                result.errors.emplace_back("PSI の開始がない");
                continue;
            }
            const std::size_t pointer = payload[0];
            const auto section = payload.subspan(1 + pointer);
            const std::size_t section_length =
                (static_cast<std::size_t>(section[1] & 0x0F) << 8) | section[2];
            result.psi_sections[pid].assign(
                section.begin(), section.begin() + static_cast<std::ptrdiff_t>(3 + section_length));
            continue;
        }
        if (start) {
            finish(pid);
            open[pid].pcr = pcr;
            open[pid].random_access = random_access;
            raw[pid];
        } else if (raw.find(pid) == raw.end()) {
            result.errors.emplace_back("PES の途中から始まった");
            continue;
        }
        raw[pid].insert(raw[pid].end(), payload.begin(), payload.end());
    }
    std::vector<std::uint16_t> pids;
    for (const auto& [pid, data] : raw) {
        pids.push_back(pid);
    }
    for (const auto pid : pids) {
        finish(pid);
    }
    return result;
}

}  // namespace vocroz::video::test
