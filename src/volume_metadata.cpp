#include "volume_metadata.h"

#include <algorithm>
#include <cstring>

#include "byte_utils.h"

namespace filerelic {
namespace {

using Buffer = std::vector<std::uint8_t>;

bool power_in_range(std::uint32_t value, std::uint32_t minimum, std::uint32_t maximum) {
    return value >= minimum && value <= maximum && (value & (value - 1)) == 0;
}

std::uint64_t big_endian(const std::uint8_t* data, std::size_t length) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < length; ++i) value = (value << 8) | data[i];
    return value;
}

std::uint32_t crc32c(const Buffer& data, std::size_t offset) {
    std::uint32_t crc = 0xffffffffU;
    for (std::size_t i = offset; i < data.size(); ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1U) ? 0x82f63b78U : 0U);
        }
    }
    return ~crc;
}

std::uint64_t apfs_checksum(const Buffer& block) {
    constexpr std::uint64_t modulus = 0xffffffffULL;
    std::uint64_t sum = 0, running = 0;
    for (std::size_t i = 8; i < block.size(); i += 4) {
        sum = (sum + bytes::le32(block.data() + i)) % modulus;
        running = (running + sum) % modulus;
    }
    const std::uint64_t low = modulus - (sum + running) % modulus;
    const std::uint64_t high = modulus - (sum + low) % modulus;
    return (high << 32) | low;
}

std::string uuid(const std::uint8_t* data) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (std::size_t i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) result += '-';
        result += digits[data[i] >> 4];
        result += digits[data[i] & 15];
    }
    return result;
}

std::string printable_label(const std::uint8_t* data, std::size_t length) {
    std::string text;
    for (std::size_t i = 0; i < length && data[i]; ++i) {
        text += (data[i] >= 32 && data[i] < 127) ? static_cast<char>(data[i]) : '?';
    }
    return text;
}

struct PrimaryHeader {
    ReadOnlySource& source;
    std::uint64_t start, length;

    ReadResult read(std::uint64_t offset, std::uint64_t count) const {
        if (!range_fits(source.size(), start, length) || !range_fits(length, offset, count)) {
            return {{}, "Primary superblock extends beyond the partition."};
        }
        return source.read(start + offset, count);
    }
};

std::string read_apfs(const PrimaryHeader& volume, FileSystemInfo& info) {
    auto prefix = volume.read(0, 88);
    if (!prefix.ok()) return *prefix.error;
    const auto* p = prefix.bytes.data();
    const auto block = bytes::le32(p + 36);
    const auto blocks = bytes::le64(p + 40);
    if (std::memcmp(p + 32, "NXSB", 4) || bytes::le16(p + 24) != 1 ||
        !power_in_range(block, 4096, 65536) || blocks == 0 || blocks > volume.length / block) {
        return "APFS container geometry or object type could not be validated.";
    }
    auto result = volume.read(0, block);
    if (!result.ok()) return *result.error;
    if (bytes::le64(result.bytes.data()) != apfs_checksum(result.bytes)) {
        return "APFS container superblock checksum mismatch.";
    }
    info.variant = "APFS container";
    info.uuid = uuid(p + 72);
    info.block_size_bytes = block;
    info.features = "Container block count: " + std::to_string(blocks);
    return {};
}

std::string read_xfs(const PrimaryHeader& volume, FileSystemInfo& info) {
    auto prefix = volume.read(0, 512);
    if (!prefix.ok()) return *prefix.error;
    const auto* p = prefix.bytes.data();
    const auto block = static_cast<std::uint32_t>(big_endian(p + 4, 4));
    const auto blocks = big_endian(p + 8, 8);
    const auto version = big_endian(p + 100, 2) & 15;
    const auto sector = static_cast<std::uint32_t>(big_endian(p + 102, 2));
    const auto inode = static_cast<std::uint16_t>(big_endian(p + 104, 2));
    const auto agblocks = big_endian(p + 84, 4);
    if (std::memcmp(p, "XFSB", 4) || (version != 4 && version != 5) ||
        !power_in_range(block, 512, 65536) || !power_in_range(sector, 512, block) ||
        !power_in_range(inode, 256, std::min(block, 2048U)) ||
        big_endian(p + 106, 2) != block / inode || blocks == 0 ||
        blocks > volume.length / block || agblocks == 0 ||
        big_endian(p + 88, 4) != 1 + (blocks - 1) / agblocks) {
        return "XFS version or primary superblock geometry could not be validated.";
    }
    if (version == 5) {
        auto result = volume.read(0, sector);
        if (!result.ok()) return *result.error;
        const auto expected = bytes::le32(result.bytes.data() + 224);
        std::fill_n(result.bytes.begin() + 224, 4, 0);
        if (expected != crc32c(result.bytes, 0)) return "XFS primary superblock checksum mismatch.";
    }
    info.variant = "XFS v" + std::to_string(version);
    info.uuid = uuid(p + 32);
    info.volume_label = printable_label(p + 108, 12);
    info.block_size_bytes = block;
    info.inode_size_bytes = inode;
    info.features = "Allocation groups: " + std::to_string(big_endian(p + 88, 4));
    return {};
}

std::string read_btrfs(const PrimaryHeader& volume, FileSystemInfo& info) {
    constexpr std::uint64_t offset = 65536;
    auto result = volume.read(offset, 4096);
    if (!result.ok()) return *result.error;
    const auto* p = result.bytes.data();
    if (std::memcmp(p + 64, "_BHRfS_M", 8) || bytes::le64(p + 48) != offset) {
        return "Btrfs primary superblock address or magic is invalid.";
    }
    if (bytes::le16(p + 196) != 0) return "This Btrfs checksum algorithm is unsupported.";
    if (bytes::le32(p) != crc32c(result.bytes, 32)) return "Btrfs primary superblock checksum mismatch.";
    const auto sector = bytes::le32(p + 144), node = bytes::le32(p + 148);
    const auto total = bytes::le64(p + 112), devices = bytes::le64(p + 136);
    const auto device_bytes = bytes::le64(p + 209);
    if (!power_in_range(sector, 4096, 65536) || !power_in_range(node, sector, 65536) ||
        devices == 0 || total == 0 || bytes::le64(p + 120) > total ||
        device_bytes < offset + 4096 || device_bytes > volume.length || device_bytes > total ||
        (devices == 1 && total > volume.length)) {
        return "Btrfs device or filesystem geometry could not be validated.";
    }
    info.variant = "Btrfs";
    info.uuid = uuid(p + 32);
    info.volume_label = printable_label(p + 299, 256);
    info.block_size_bytes = sector;
    info.features = "Tree node size: " + std::to_string(node) + " bytes, devices: " + std::to_string(devices);
    return {};
}

} // namespace

void read_volume_metadata(ReadOnlySource& source, std::uint64_t start, std::uint64_t length,
                          FileSystemInfo& info) {
    const PrimaryHeader volume{source, start, length};
    std::string issue;
    switch (info.kind) {
    case FileSystemKind::apfs: issue = read_apfs(volume, info); break;
    case FileSystemKind::xfs: issue = read_xfs(volume, info); break;
    case FileSystemKind::btrfs: issue = read_btrfs(volume, info); break;
    default: return;
    }
    if (!issue.empty()) {
        info.limitations.push_back(std::move(issue));
        return;
    }
    info.label = info.variant + " (primary superblock metadata)";
    info.limitations.emplace_back("Inspection covers the primary superblock only. File inventory and recovery are unavailable.");
}

} // namespace filerelic
