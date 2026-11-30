#include "volume_access.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <functional>
#include <memory>
#include <string_view>
#include <system_error>

#include "image_source.h"
#include "ntfs_adapter.h"
#include "report_format.h"
#include "sha256.h"

namespace filerelic {
namespace {

struct OpenedVolume {
    std::unique_ptr<FileImageSource> source;
    std::unique_ptr<PartitionSource> partition;
    std::unique_ptr<ExtVolume> volume;
    FileSystemInfo info;
    bool ntfs = false;
    std::uint64_t start = 0;
    std::uint64_t length = 0;
    std::uint64_t partition_number = 0;
    std::string error;
};

// Open a bounded partition. Deleted and orphan operations request ext only.
OpenedVolume open_volume(const std::filesystem::path& image, std::uint64_t partition_number, StopFlag stop = {}, const InspectionReport* inspected = nullptr, bool allocated = false) {
    OpenedVolume opened;
    const InspectionReport own_report = inspected ? InspectionReport{} : inspect_image(image, stop);
    const InspectionReport& report = inspected ? *inspected : own_report;
    if (!report.succeeded()) {
        opened.error = report.diagnostics.empty() ? "could not inspect the image"
                                                  : report.diagnostics.front();
        return opened;
    }

    const PartitionInfo* chosen = nullptr;
    const PartitionInfo* detected_ntfs = nullptr;
    for (const PartitionInfo& partition : report.partitions) {
        if (partition_number == 0) {
            if (partition.range_valid && partition.file_system.kind == FileSystemKind::ntfs && !detected_ntfs)
                detected_ntfs = &partition;
            if (partition.range_valid && (allocated ? can_read_files(partition.file_system)
                                                     : partition.file_system.kind == FileSystemKind::ext_family)) {
                chosen = &partition;
                break;
            }
        } else if (partition.number == partition_number) {
            chosen = &partition;
            break;
        }
    }
    if (!chosen && allocated) chosen = detected_ntfs;
    if (chosen == nullptr) {
        opened.error = partition_number == 0
            ? (allocated ? "no readable ext2/3/4 or NTFS partition found"
                         : "no ext2/3/4 partition found in this image (run 'filerelic inspect' to see what it contains)")
            : "no partition number " + std::to_string(partition_number) + " in this image";
        return opened;
    }
    const auto& info = chosen->file_system;
    if (chosen->range_valid && info.kind == FileSystemKind::ntfs) {
        if (!allocated) {
            opened.error = "Deleted and orphan operations are not supported for NTFS.";
            return opened;
        }
        if (!can_read_files(info)) {
            opened.error = info.root_directory.limitation;
            if (opened.error.empty()) opened.error = "NTFS was detected by signature; its files cannot be read.";
            return opened;
        }
    }
    if (!chosen->range_valid || (info.kind != FileSystemKind::ext_family && !can_read_files(info))) {
        opened.error = "partition " + std::to_string(chosen->number)
            + (allocated ? " does not contain a supported readable file system (found: "
                         : " is not an ext2/3/4 file system that FileRelic can read (found: ")
            + chosen->file_system.label + ")";
        return opened;
    }

    std::string error;
    opened.source = FileImageSource::open(image, error, stop);
    if (!opened.source) {
        opened.error = error;
        return opened;
    }
    opened.partition_number = chosen->number;
    opened.start = chosen->start_byte;
    opened.length = chosen->length_bytes;
    if (info.kind == FileSystemKind::ntfs) {
        opened.ntfs = true;
        return opened;
    }
    opened.partition = std::make_unique<PartitionSource>(*opened.source, chosen->start_byte, chosen->length_bytes);
    opened.volume = ExtVolume::open(*opened.partition, chosen->start_byte, opened.info, error);
    if (!opened.volume) {
        opened.error = error;
        return opened;
    }
    opened.partition_number = chosen->number;
    return opened;
}

std::string normalize(const std::string& path) {
    return path.empty() || path.front() != '/' ? "/" + path : path;
}

// Turns an on-disk name into a safe single file name for any host OS.
std::string safe_output_name(const std::string& raw) {
    std::string name;
    for (const char character : raw) {
        const auto byte = static_cast<unsigned char>(character);
        const bool bad = byte < 32 || byte == 127 || std::string_view("<>:\"/\\|?*").find(character)
            != std::string_view::npos;
        name.push_back(bad ? '_' : character);
    }
    while (!name.empty() && (name.back() == ' ' || name.back() == '.')) name.pop_back();
    if (name.empty() || name == "." || name == "..") name = "file";

    std::string stem = name.substr(0, name.find('.'));
    std::transform(stem.begin(), stem.end(), stem.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    static const char* const reserved[] = {"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4",
                                           "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2",
                                           "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    for (const char* word : reserved) {
        if (stem == word) {
            name = "_" + name;
            break;
        }
    }
    if (name.size() > 200) {
        std::size_t boundary = 200;
        while (boundary > 0 && (static_cast<unsigned char>(name[boundary]) & 0xC0) == 0x80) --boundary;
        if (boundary == 0) return "file";
        name.resize(boundary);
    }
    return name;
}

std::filesystem::path partial_name(std::filesystem::path path) {
    path += ".partial";
    return path;
}

std::filesystem::path unique_path(const std::filesystem::path& directory, const std::string& name) {
    const auto original = std::filesystem::u8path(name);
    const auto taken = [](const std::filesystem::path& path) {
        std::error_code error;
        const auto status = std::filesystem::symlink_status(path, error);
        return status.type() != std::filesystem::file_type::not_found;
    };
    auto candidate = directory / original;
    if (!taken(candidate) && !taken(partial_name(candidate))) return candidate;

    for (int counter = 1; counter < 10000; ++counter) {
        auto sibling = original.stem();
        sibling += " (" + std::to_string(counter) + ")";
        sibling += original.extension();
        candidate = directory / sibling;
        if (!taken(candidate) && !taken(partial_name(candidate))) return candidate;
    }
    return {};
}

struct OutputStaging {
    std::filesystem::path directory;

    explicit OutputStaging(const std::filesystem::path& parent, std::error_code& error) {
        static std::atomic<unsigned long long> sequence{0};
        const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
        for (int attempt = 0; attempt < 100; ++attempt) {
            auto candidate = parent / (".filerelic-output-" + std::to_string(tick)
                                       + "-" + std::to_string(sequence++));
            if (std::filesystem::create_directory(candidate, error)) {
                directory = std::move(candidate);
                return;
            }
            if (error && error != std::errc::file_exists) return;
        }
    }

    ~OutputStaging() {
        if (!directory.empty()) {
            std::error_code ignored;
            std::filesystem::remove(directory / "payload.partial", ignored);
            std::filesystem::remove(directory, ignored);
        }
    }
};

} // namespace

ListingResult list_path(const std::filesystem::path& image,
                        std::uint64_t partition_number,
                        const std::string& path,
                        StopFlag stop) {
    ListingResult result;
    result.path = normalize(path);
    if (stop_requested(stop)) {
        result.error = "operation cancelled";
        return result;
    }
    const InspectionReport report = inspect_image(image, stop);
    for (const auto& partition : report.partitions) {
        if (!partition.range_valid || (partition_number && partition.number != partition_number)) continue;
        const auto& fs = partition.file_system;
        if (fs.kind == FileSystemKind::ext_family) break;
        if (fs.kind != FileSystemKind::ntfs || fs.variant != "NTFS") continue;
        result.partition_number = partition.number;
        while (result.path.size() > 1 && result.path.back() == '/') result.path.pop_back();
        result.kind = result.path == "/" ? InodeKind::directory : InodeKind::unknown;
        const auto& inventory = fs.root_directory;
        for (const auto& entry : inventory.entries) {
            if (entry.path == result.path) {
                result.entry = entry;
                result.kind = entry.inode.kind;
            }
            const auto slash = entry.path.rfind('/');
            if (slash == std::string::npos) continue;
            if ((slash == 0 && result.path == "/") || entry.path.substr(0, slash) == result.path)
                result.listing.entries.push_back(entry);
        }
        result.ok = result.kind != InodeKind::unknown;
        result.listing.attempted = true;
        result.listing.limitation = inventory.limitation;
        if (!result.ok) result.error = "Path absent from the allocated NTFS inventory";
        return result;
    }
    OpenedVolume opened = open_volume(image, partition_number, stop, &report, true);
    if (!opened.volume) {
        result.error = opened.error;
        return result;
    }
    result.partition_number = opened.partition_number;

    const ExtVolume::Resolved target = opened.volume->resolve(result.path);
    if (!target.ok) {
        result.error = target.error;
        return result;
    }
    result.kind = target.inode.kind;
    if (target.inode.kind == InodeKind::directory) {
        opened.volume->list(target.inode, result.listing);
    } else {
        result.entry.inode_number = target.inode_number;
        result.entry.name = printable_name(target.name);
        result.entry.inode = target.inode;
    }
    result.ok = true;
    return result;
}

DeletedListingResult list_deleted_path(const std::filesystem::path& image,
                                       std::uint64_t partition_number,
                                       const std::string& path,
                                       StopFlag stop) {
    DeletedListingResult result;
    result.path = normalize(path);
    OpenedVolume opened = open_volume(image, partition_number, stop);
    if (!opened.volume) {
        result.error = opened.error;
        return result;
    }
    result.partition_number = opened.partition_number;
    const ExtVolume::Resolved target = opened.volume->resolve(result.path);
    if (!target.ok) {
        result.error = target.error;
        return result;
    }
    if (target.inode.kind != InodeKind::directory) {
        result.error = "not a directory: " + result.path;
        return result;
    }
    opened.volume->list_deleted(target.inode, result.listing);
    result.ok = true;
    return result;
}

OrphanListingResult list_orphaned_inodes(const std::filesystem::path& image,
                                         std::uint64_t partition_number,
                                         StopFlag stop) {
    OrphanListingResult result;
    OpenedVolume opened = open_volume(image, partition_number, stop);
    if (!opened.volume) {
        result.error = opened.error;
        return result;
    }
    result.partition_number = opened.partition_number;
    opened.volume->list_orphans(result.listing);
    result.ok = true;
    return result;
}

FileReadSummary read_file(const std::filesystem::path& image,
                          std::uint64_t partition_number,
                          const std::string& path,
                          const ByteSink& sink, StopFlag stop,
                          ProgressCallback progress) {
    FileReadSummary summary;
    OpenedVolume opened = open_volume(image, partition_number, stop, nullptr, true);
    if (opened.ntfs) {
        Sha256 hasher;
        const ContentReadResult content = read_ntfs_content(
            *opened.source, opened.start, opened.length, normalize(path), std::nullopt,
            [&](const std::uint8_t* data, std::size_t size) {
                if (!sink(data, size)) return false;
                hasher.update(data, size);
                return true;
            }, stop, progress);
        summary.partition_number = opened.partition_number;
        summary.status = content.status;
        summary.error = content.error;
        summary.notes = content.notes;
        summary.expected_size = content.expected_size;
        summary.bytes_delivered = content.bytes_delivered;
        if (content.status != ReadStatus::failed) summary.sha256_hex = hasher.finish_hex();
        return summary;
    }
    if (!opened.volume) {
        summary.error = opened.error;
        return summary;
    }
    summary.partition_number = opened.partition_number;

    const ExtVolume::Resolved target = opened.volume->resolve(normalize(path));
    if (!target.ok) {
        summary.error = target.error;
        summary.partition_number = 0;       // nothing was read
        return summary;
    }
    if (target.inode.kind != InodeKind::regular_file && target.inode.kind != InodeKind::symbolic_link) {
        summary.partition_number = 0;       // nothing was read
        summary.error = std::string(target.inode.kind == InodeKind::directory
                                        ? "is a directory (extracting directories is not supported yet)"
                                        : "is not a regular file");
        return summary;
    }

    Sha256 hasher;
    if (target.inode.kind == InodeKind::symbolic_link) {
        const std::string payload = target.inode.link_target;
        std::size_t remaining = payload.size();
        std::size_t offset = 0;
        while (remaining > 0) {
            const std::size_t take = std::min<std::size_t>(remaining, 1024 * 1024);
            if (!sink(reinterpret_cast<const std::uint8_t*>(payload.data() + offset), take)) {
                summary.error = "the output could not be written";
                summary.status = ReadStatus::failed;
                return summary;
            }
            hasher.update(reinterpret_cast<const std::uint8_t*>(payload.data() + offset), take);
            offset += take;
            remaining -= take;
        }
        summary.status = ReadStatus::complete;
        summary.expected_size = payload.size();
        summary.bytes_delivered = payload.size();
        summary.sha256_hex = hasher.finish_hex();
        summary.notes.push_back("fast symlink target read from the inode");
        return summary;
    }

    std::uint64_t bytes_done = 0;
    const std::uint64_t bytes_total = target.inode.size_bytes.value_or(0);
    const ContentReadResult content = opened.volume->read_content(
        target.inode, [&](const std::uint8_t* data, std::size_t length) {
            if (stop_requested(stop)) return false;
            hasher.update(data, length);
            if (!sink(data, length)) return false;
            bytes_done += length;
            if (progress) progress(bytes_done, bytes_total);
            return true;
        });
    if (progress && bytes_total == 0 && content.status == ReadStatus::complete) {
        progress(0, 0);
    }
    summary.status = content.status;
    summary.error = content.error;
    summary.notes = content.notes;
    summary.expected_size = content.expected_size;
    summary.bytes_delivered = content.bytes_delivered;
    summary.sha256_hex = hasher.finish_hex();
    return summary;
}

FileReadSummary read_deleted_file(const std::filesystem::path& image,
                                  std::uint64_t partition_number,
                                  const std::string& path,
                                  std::uint32_t inode_number,
                                  const ByteSink& sink, StopFlag stop,
                                  ProgressCallback progress) {
    FileReadSummary summary;
    const std::string full = normalize(path);
    const std::size_t slash = full.find_last_of('/');
    const std::string directory = slash == 0 ? "/" : full.substr(0, slash);
    const std::string leaf = full.substr(slash + 1);
    if (leaf.empty()) {
        summary.error = "give the folder and the deleted name, e.g. /docs/old.txt";
        return summary;
    }
    OpenedVolume opened = open_volume(image, partition_number, stop);
    if (!opened.volume) {
        summary.error = opened.error;
        return summary;
    }
    const ExtVolume::Resolved folder = opened.volume->resolve(directory);
    if (!folder.ok) {
        summary.error = folder.error;
        return summary;
    }
    if (folder.inode.kind != InodeKind::directory) {
        summary.error = "not a folder: " + directory;
        return summary;
    }
    DeletedListing listing;
    opened.volume->list_deleted(folder.inode, listing);

    std::vector<const DeletedEntryInfo*> matches;
    for (const DeletedEntryInfo& entry : listing.entries) {
        if (entry.name == leaf && (inode_number == 0 || entry.inode_number == inode_number)) {
            matches.push_back(&entry);
        }
    }
    if (matches.empty()) {
        summary.error = "no deleted name '" + leaf + "' found in " + directory
            + (inode_number != 0 ? " with inode " + std::to_string(inode_number) : std::string())
            + " (run 'filerelic ls --deleted' to see what is there)";
        return summary;
    }
    if (matches.size() > 1) {
        summary.error = "several deleted entries are called '" + leaf + "'; choose one with --inode:";
        for (const DeletedEntryInfo* match : matches) {
            summary.error += "\n  inode " + std::to_string(match->inode_number) + "  ("
                + describe_deleted_status(match->status) + ")";
        }
        return summary;
    }
    const DeletedEntryInfo& chosen = *matches.front();
    summary.partition_number = opened.partition_number;
    summary.inode_number = chosen.inode_number;
    if (chosen.inode_number == 0) {
        summary.partition_number = 0;       // nothing was read
        summary.error = "the filesystem erased this entry's inode number, so FileRelic cannot tell "
                        "which file's data to read";
        return summary;
    }

    Sha256 hasher;
    ExtVolume::RecoveryDetails details;
    std::uint64_t bytes_done = 0;
    const std::uint64_t bytes_total = chosen.size_bytes.value_or(0);
    const ContentReadResult content = opened.volume->recover_deleted_content(
        chosen.inode_number, [&](const std::uint8_t* data, std::size_t length) {
            if (stop_requested(stop)) return false;
            hasher.update(data, length);
            if (!sink(data, length)) return false;
            bytes_done += length;
            if (progress) progress(bytes_done, bytes_total);
            return true;
        }, details);
    if (progress && bytes_total == 0 && content.status == ReadStatus::complete) {
        progress(0, 0);
    }
    summary.status = content.status;
    summary.error = content.error;
    summary.notes = content.notes;
    summary.expected_size = content.expected_size;
    summary.bytes_delivered = content.bytes_delivered;
    summary.sha256_hex = hasher.finish_hex();
    summary.recovered_from = details.source;
    summary.from_journal = details.from_journal;
    summary.blocks_total = details.total_blocks;
    summary.blocks_reused = details.reused_blocks + details.unverifiable_blocks;
    if (content.bytes_delivered == 0 && content.status == ReadStatus::failed) {
        summary.partition_number = 0;       // nothing was read: just report the reason
    }
    if (!listing.limitation.empty()) {
        summary.notes.push_back("the deleted-name scan of the folder may be incomplete: " + listing.limitation);
    }
    return summary;
}

namespace {

// Shared by extract_file and extract_deleted_file: picks a safe output name,
// writes "<name>.partial", and finalizes only when the read was complete.
ExtractionResult extract_common(const std::string& path,
                                const std::filesystem::path& output_directory,
                                const std::function<FileReadSummary(const ByteSink&)>& reader, StopFlag stop) {
    ExtractionResult result;

    std::string leaf;
    for (const char character : normalize(path)) {
        if (character == '/') leaf.clear(); else leaf.push_back(character);
    }
    if (leaf.empty()) {
        result.read.error = "give the path of a file, not '/'";
        return result;
    }

    std::error_code error;
    std::filesystem::create_directories(output_directory, error);
    if (error || !std::filesystem::is_directory(output_directory, error)) {
        result.read.error = "cannot use output directory: " + output_directory.string();
        return result;
    }
    // Stage within the destination filesystem. Never open a name supplied by
    // an existing destination entry, including regular files and symlinks.
    OutputStaging staging(output_directory, error);
    if (staging.directory.empty()) {
        result.read.error = "could not create a staging directory for extraction";
        return result;
    }
    const auto staged_file = staging.directory / "payload.partial";
    std::ofstream output(staged_file, std::ios::binary);
    if (!output) {
        result.read.error = "could not create a staging file for extraction";
        return result;
    }
    result.read = reader([&output, &stop](const std::uint8_t* data, std::size_t length) {
        if (stop_requested(stop)) return false;
        output.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(length));
        return static_cast<bool>(output);
    });
    output.close();
    if (stop_requested(stop)) {
        result.read = {};
        result.read.error = "Extraction cancelled";
        return result;
    }
    if (output.fail()) {
        result.read.status = ReadStatus::failed;
        result.read.error = "the output file could not be written completely";
    }
    if (result.read.status == ReadStatus::failed) return result;

    for (int attempt = 0; attempt < 100; ++attempt) {
        const auto final_path = unique_path(output_directory, safe_output_name(leaf));
        if (final_path.empty()) {
            result.read.error = "could not find a free output file name";
            break;
        }
        const auto destination = result.read.status == ReadStatus::partial
            ? partial_name(final_path) : final_path;
        // Publishing a link is atomic and fails if the name already exists.
        std::filesystem::create_hard_link(staged_file, destination, error);
        if (!error) {
            result.output_path = destination;
            return result;
        }
        if (error != std::errc::file_exists) break;
    }
    result.read.status = ReadStatus::failed;
    if (result.read.error.empty() || error) {
        result.read.error = "could not publish output without overwriting: " + error.message();
    }
    return result;
}

} // namespace

ExtractionResult extract_file(const std::filesystem::path& image,
                              std::uint64_t partition_number,
                              const std::string& path,
                              const std::filesystem::path& output_directory, StopFlag stop,
                              ProgressCallback progress) {
    return extract_common(path, output_directory, [&](const ByteSink& sink) {
        return read_file(image, partition_number, path, sink, stop, progress);
    }, stop);
}

ExtractionResult extract_directory(const std::filesystem::path& image,
                                  std::uint64_t partition_number,
                                  const std::string& path,
                                  const std::filesystem::path& output_directory, StopFlag stop,
                                  ProgressCallback progress) {
    ExtractionResult result;
    result.read.partition_number = partition_number;
    result.read.status = ReadStatus::complete;

    const auto target = list_path(image, partition_number, path, stop);
    if (!target.ok || target.kind != InodeKind::directory) {
        result.read.error = target.ok ? "not a directory: " + target.path : target.error;
        result.read.status = ReadStatus::failed;
        return result;
    }
    if (!target.listing.limitation.empty()) {
        result.read.error = target.listing.limitation;
        result.read.status = ReadStatus::failed;
        return result;
    }
    const std::string& normalized = target.path;
    partition_number = target.partition_number;
    result.read.partition_number = partition_number;

    std::error_code ec;
    std::filesystem::create_directories(output_directory, ec);
    if (ec || !std::filesystem::is_directory(output_directory, ec)) {
        result.read.error = "cannot use output directory: " + output_directory.string();
        result.read.status = ReadStatus::failed;
        return result;
    }

    std::uint64_t cumulative_done = 0;
    for (const auto& entry : target.listing.entries) {
        if (stop_requested(stop)) {
            result.output_path = output_directory;
            result.read.status = ReadStatus::partial;
            result.read.error = "Directory extraction cancelled";
            return result;
        }
        if (entry.name == "." || entry.name == "..") continue;
        const std::string child_path = !entry.path.empty() ? entry.path
            : (normalized.back() == '/' ? normalized : normalized + "/") + entry.name;
        std::uint64_t child_prev = 0;
        ProgressCallback child_progress;
        if (progress) {
            child_progress = [&](std::uint64_t done, std::uint64_t) {
                if (done > child_prev) {
                    cumulative_done += (done - child_prev);
                    child_prev = done;
                }
                progress(cumulative_done, 0);
            };
        }
        if (entry.inode.kind == InodeKind::directory) {
            const auto child_out = unique_path(output_directory, safe_output_name(entry.name));
            if (child_out.empty() || !std::filesystem::create_directory(child_out, ec)) {
                result.read.error = "could not create an unused output directory for " + child_path;
                result.read.status = ReadStatus::failed;
                return result;
            }
            const ExtractionResult child = extract_directory(image, partition_number, child_path, child_out, stop, child_progress);
            if (child.read.status == ReadStatus::failed) {
                result.read.status = ReadStatus::failed;
                result.read.error = child.read.error;
                return result;
            }
            if (child.read.status == ReadStatus::partial) {
                result.read.status = ReadStatus::partial;
                if (result.read.error.empty()) result.read.error = child.read.error;
            }
        } else if (entry.inode.kind == InodeKind::regular_file) {
            const ExtractionResult child = extract_file(image, partition_number, child_path, output_directory, stop, child_progress);
            if (child.read.status == ReadStatus::failed) {
                result.read.status = ReadStatus::failed;
                result.read.error = child.read.error;
                return result;
            }
            if (child.read.status == ReadStatus::partial) {
                result.read.status = ReadStatus::partial;
                if (result.read.error.empty()) result.read.error = child.read.error;
            }
        }
    }

    result.output_path = output_directory;
    return result;
}

ExtractionResult extract_deleted_file(const std::filesystem::path& image,
                                      std::uint64_t partition_number,
                                      const std::string& path,
                                      std::uint32_t inode_number,
                                      const std::filesystem::path& output_directory, StopFlag stop,
                                      ProgressCallback progress) {
    return extract_common(path, output_directory, [&](const ByteSink& sink) {
        return read_deleted_file(image, partition_number, path, inode_number, sink, stop, progress);
    }, stop);
}

} // namespace filerelic
