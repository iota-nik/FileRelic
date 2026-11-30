#include "ntfs_adapter.h"

#include <algorithm>
#include <array>
#include <memory>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <string>

#if FILERELIC_WITH_TSK
#include <tsk/libtsk.h>
#endif

namespace filerelic {
namespace {

#if FILERELIC_WITH_TSK
constexpr std::size_t maximum_inventory_entries = 100000;
struct SourceImage {
    TSK_IMG_INFO image{};
    ReadOnlySource* source = nullptr;
    std::uint64_t partition_start = 0;
    std::uint64_t partition_length = 0;
    std::string read_error;
};

SourceImage* source_image(TSK_IMG_INFO* image) {
    return reinterpret_cast<SourceImage*>(image);
}

ssize_t read_image(TSK_IMG_INFO* image, TSK_OFF_T offset, char* buffer, size_t length) {
    SourceImage& context = *source_image(image);
    try {
        if (offset < 0
            || !range_fits(context.partition_length, static_cast<std::uint64_t>(offset), length)) {
            context.read_error = "TSK requested bytes outside the selected partition";
            tsk_error_reset();
            tsk_error_set_errstr("%s", context.read_error.c_str());
            return -1;
        }

        const std::uint64_t image_offset = context.partition_start + static_cast<std::uint64_t>(offset);
        const ReadResult result = context.source->read(image_offset, length);
        if (!result.ok()) {
            context.read_error = *result.error;
            tsk_error_reset();
            tsk_error_set_errstr("%s", context.read_error.c_str());
            return -1;
        }
        if (result.bytes.size() != length) {
            context.read_error = "the image source returned a short read to TSK";
            tsk_error_reset();
            tsk_error_set_errstr("%s", context.read_error.c_str());
            return -1;
        }
        std::copy(result.bytes.begin(), result.bytes.end(), reinterpret_cast<std::uint8_t*>(buffer));
        return static_cast<ssize_t>(length);
    } catch (...) {
        tsk_error_reset();
        tsk_error_set_errstr("FileRelic image read failed");
        return -1;
    }
}

void close_image(TSK_IMG_INFO* image) {
    delete source_image(image);
}

void image_status(TSK_IMG_INFO* image, FILE* output) {
    const SourceImage& context = *source_image(image);
    std::fprintf(output, "FileRelic bounded read-only partition (%llu bytes)\n",
                 static_cast<unsigned long long>(context.partition_length));
}

std::string tsk_error_message(const char* fallback) {
    const char* message = tsk_error_get_errstr();
    return message != nullptr && message[0] != '\0' ? message : fallback;
}

InodeKind inode_kind(TSK_FS_META_TYPE_ENUM type) {
    switch (type) {
    case TSK_FS_META_TYPE_REG: return InodeKind::regular_file;
    case TSK_FS_META_TYPE_DIR: return InodeKind::directory;
    case TSK_FS_META_TYPE_LNK: return InodeKind::symbolic_link;
    default: return InodeKind::other;
    }
}

struct InventoryContext {
    DirectoryListing& listing;
    bool truncated = false;
    bool missing_metadata = false;
    bool allocation_failure = false;
};

TSK_WALK_RET_ENUM inventory_callback(TSK_FS_FILE* file, const char* path, void* opaque) {
    auto& context = *static_cast<InventoryContext*>(opaque);
    if (file == nullptr || file->name == nullptr || file->name->name == nullptr) {
        context.missing_metadata = true;
        return TSK_WALK_CONT;
    }

    try {
        const std::string name(file->name->name);
        if (name.empty() || name == "." || name == "..") return TSK_WALK_CONT;
        if (file->meta != nullptr
            && (file->meta->type == TSK_FS_META_TYPE_VIRT
                || file->meta->type == TSK_FS_META_TYPE_VIRT_DIR)) {
            return TSK_WALK_CONT;
        }
        if ((file->name->flags & TSK_FS_NAME_FLAG_ALLOC) == 0) {
            context.missing_metadata = true;
            return TSK_WALK_CONT;
        }
        if (file->meta == nullptr || (file->meta->flags & TSK_FS_META_FLAG_ALLOC) == 0) {
            context.missing_metadata = true;
            return TSK_WALK_CONT;
        }
        if (context.listing.entries.size() >= maximum_inventory_entries) {
            context.truncated = true;
            return TSK_WALK_STOP;
        }

        DirectoryEntryInfo entry;
        entry.inode_number = file->name->meta_addr;
        entry.sequence_number = file->name->meta_seq;
        entry.name = name;
        entry.path = path == nullptr ? std::string() : path;
        // TSK supplies the containing directory path, including its trailing slash.
        if (entry.path.empty() || entry.path.front() != '/') entry.path.insert(entry.path.begin(), '/');
        if (entry.path.back() != '/') entry.path.push_back('/');
        entry.path += name;
        entry.inode.read = true;
        entry.inode.kind = inode_kind(file->meta->type);
        if (file->meta->size >= 0) {
            entry.inode.size_bytes = static_cast<std::uint64_t>(file->meta->size);
        }
        context.listing.entries.push_back(std::move(entry));
    } catch (...) {
        context.allocation_failure = true;
        return TSK_WALK_ERROR;
    }
    return TSK_WALK_CONT;
}
using TskImage = std::unique_ptr<TSK_IMG_INFO, decltype(&tsk_img_close)>;
using TskVolume = std::unique_ptr<TSK_FS_INFO, decltype(&tsk_fs_close)>;

struct OpenNtfs {
    TskImage image{nullptr, tsk_img_close};
    TskVolume fs{nullptr, tsk_fs_close};

    bool open(ReadOnlySource& source, std::uint64_t start, std::uint64_t length,
              std::string& error) {
        if (length == 0 || !range_fits(source.size(), start, length)
            || length > static_cast<std::uint64_t>(std::numeric_limits<TSK_OFF_T>::max())) {
            error = "The NTFS partition range is empty, out of bounds, or too large for TSK.";
            return false;
        }
        auto context = std::make_unique<SourceImage>();
        context->source = &source;
        context->partition_start = start;
        context->partition_length = length;
        image.reset(tsk_img_open_external(context.get(), static_cast<TSK_OFF_T>(length), 512,
                                          read_image, close_image, image_status));
        if (!image) {
            error = tsk_error_message("TSK could not initialize its read-only image adapter.");
            return false;
        }
        const auto* image_context = context.release();
        fs.reset(tsk_fs_open_img(image.get(), 0, TSK_FS_TYPE_NTFS));
        if (!fs) {
            error = image_context->read_error.empty()
                ? tsk_error_message("TSK could not open this volume as NTFS.")
                : image_context->read_error;
            return false;
        }
        return true;
    }
};

#endif

} // namespace

bool inventory_ntfs(ReadOnlySource& source,
                    std::uint64_t partition_start,
                    std::uint64_t partition_length,
                    DirectoryListing& listing,
                    std::string& error) {
    listing = {};
    listing.attempted = true;
    error.clear();

#if FILERELIC_WITH_TSK
    OpenNtfs volume;
    if (!volume.open(source, partition_start, partition_length, error)) {
        listing.limitation = error;
        return false;
    }

    InventoryContext context{listing};
    const uint8_t walk_result = tsk_fs_dir_walk(
        volume.fs.get(), volume.fs->root_inum,
        static_cast<TSK_FS_DIR_WALK_FLAG_ENUM>(
            TSK_FS_DIR_WALK_FLAG_ALLOC | TSK_FS_DIR_WALK_FLAG_RECURSE
            | TSK_FS_DIR_WALK_FLAG_NOORPHAN),
        inventory_callback, &context);

    if (context.allocation_failure) {
        error = "Memory allocation failed while collecting the NTFS inventory.";
    } else if (walk_result != 0) {
        const char* read_error = source_image(volume.image.get())->read_error.c_str();
        error = read_error[0] != '\0'
            ? read_error
            : tsk_error_message("TSK could not complete the NTFS directory walk.");
    }
    if (context.truncated) {
        listing.limitation = "Inventory was capped at "
            + std::to_string(maximum_inventory_entries) + " allocated entries.";
    }
    if (context.missing_metadata) {
        if (!listing.limitation.empty()) listing.limitation += " ";
        listing.limitation += "Some allocated directory names had missing or unallocated metadata and were omitted.";
    }

    if (!error.empty()) {
        listing.limitation = error;
        return false;
    }
    return true;
#else
    (void)source;
    (void)partition_start;
    (void)partition_length;
    error = "This build does not include The Sleuth Kit; install TSK development files and reconfigure to enable NTFS inventory.";
    listing.limitation = error;
    return false;
#endif
}

ContentReadResult read_ntfs_content(ReadOnlySource& source,
                                   std::uint64_t start, std::uint64_t length,
                                   const std::string& path,
                                   std::optional<NtfsFileReference> reference,
                                   const ByteSink& sink, StopFlag stop,
                                   const std::function<void(std::uint64_t, std::uint64_t)>& progress) {
    ContentReadResult result;
#if FILERELIC_WITH_TSK
    if (stop_requested(stop)) {
        result.error = "NTFS read cancelled.";
        return result;
    }
    if (path.find(':') != std::string::npos) {
        result.error = "NTFS alternate data streams are not supported.";
        return result;
    }
    OpenNtfs volume;
    if (!volume.open(source, start, length, result.error)) return result;

    std::unique_ptr<TSK_FS_FILE, decltype(&tsk_fs_file_close)> file(
        reference ? tsk_fs_file_open_meta(volume.fs.get(), nullptr, reference->address)
                  : tsk_fs_file_open(volume.fs.get(), nullptr, path.c_str()),
        tsk_fs_file_close);
    if (!file || !file->meta || !(file->meta->flags & TSK_FS_META_FLAG_ALLOC)) {
        result.error = "No allocated NTFS file was found at the requested path or MFT address.";
        return result;
    }
    const auto* meta = file->meta;
    if ((reference && meta->seq != reference->sequence)
        || (!reference && file->name && file->name->meta_seq != meta->seq)) {
        result.error = "The NTFS MFT sequence does not match the file reference.";
        return result;
    }
    if (meta->flags & TSK_FS_META_FLAG_COMP) {
        result.error = "Compressed NTFS files are not supported.";
        return result;
    }
    const TSK_FS_ATTR* data = nullptr;
    const int count = tsk_fs_file_attr_getsize(file.get());
    for (int index = 0; index < count; ++index) {
        const auto* attribute = tsk_fs_file_attr_get_idx(file.get(), index);
        if (!attribute) continue;
        if (attribute->type == TSK_FS_ATTR_TYPE_NTFS_REPARSE) {
            result.error = "NTFS reparse points, including cloud placeholders, are not supported.";
            return result;
        }
        if (attribute->type == TSK_FS_ATTR_TYPE_NTFS_SI && attribute->size >= 36) {
            // The little-endian file attribute flags start at byte 32 of $STANDARD_INFORMATION.
            std::array<char, 4> flags{};
            if (tsk_fs_attr_read(attribute, 32, flags.data(), flags.size(),
                                 TSK_FS_FILE_READ_FLAG_NONE) != static_cast<ssize_t>(flags.size())) {
                result.error = "Could not read the NTFS file attribute flags.";
                return result;
            }
            if ((flags[1] & 0x04) != 0) {
                result.error = "NTFS reparse points, including cloud placeholders, are not supported.";
                return result;
            }
            if ((flags[1] & 0x08) != 0) {
                result.error = "Compressed NTFS files are not supported.";
                return result;
            }
            if ((flags[1] & 0x40) != 0) {
                result.error = "Encrypted NTFS files (EFS) are not supported.";
                return result;
            }
        }
        if (attribute->type == TSK_FS_ATTR_TYPE_NTFS_DATA &&
            (!attribute->name || attribute->name[0] == '\0')) data = attribute;
    }
    if (meta->type != TSK_FS_META_TYPE_REG) {
        result.error = "The NTFS entry is not a regular file.";
        return result;
    }
    if (!data || data->size < 0 || data->size != meta->size) {
        result.error = "No valid unnamed NTFS data stream was found.";
        return result;
    }
    if (data->flags & TSK_FS_ATTR_ENC) {
        result.error = "Encrypted NTFS files (EFS) are not supported.";
        return result;
    }
    if (data->flags & TSK_FS_ATTR_COMP) {
        result.error = "Compressed NTFS files are not supported.";
        return result;
    }

    result.expected_size = static_cast<std::uint64_t>(data->size);
    std::array<char, 64 * 1024> buffer{};
    while (result.bytes_delivered < result.expected_size && !stop_requested(stop)) {
        const auto size = static_cast<std::size_t>(
            std::min<std::uint64_t>(buffer.size(), result.expected_size - result.bytes_delivered));
        const auto bytes = tsk_fs_attr_read(data, static_cast<TSK_OFF_T>(result.bytes_delivered),
                                           buffer.data(), size, TSK_FS_FILE_READ_FLAG_NONE);
        if (bytes <= 0 || static_cast<std::size_t>(bytes) > size) {
            result.error = tsk_error_message("Could not read the remaining NTFS file data.");
            break;
        }
        if (stop_requested(stop)) break;
        if (!sink(reinterpret_cast<const std::uint8_t*>(buffer.data()), static_cast<std::size_t>(bytes))) {
            result.error = "The NTFS output could not be written.";
            return result;
        }
        result.bytes_delivered += static_cast<std::uint64_t>(bytes);
        if (progress) progress(result.bytes_delivered, result.expected_size);
    }
    if (stop_requested(stop)) {
        result.error = "NTFS read cancelled.";
    } else if (result.bytes_delivered == result.expected_size) {
        result.status = ReadStatus::complete;
        if (progress && result.expected_size == 0) progress(0, 0);
        return result;
    }
    if (result.bytes_delivered != 0) result.status = ReadStatus::partial;
#else
    (void)source;
    (void)start;
    (void)length;
    (void)path;
    (void)reference;
    (void)sink;
    (void)stop;
    (void)progress;
    result.error = "This build does not include The Sleuth Kit; NTFS content is unavailable.";
#endif
    return result;
}

} // namespace filerelic
