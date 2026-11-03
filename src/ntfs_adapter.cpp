#include "ntfs_adapter.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <string>
#include <string_view>

#if FILERELIC_WITH_TSK
#include <tsk/libtsk.h>
#endif

namespace filerelic {
namespace {

constexpr std::size_t maximum_inventory_entries = 100000;

#if FILERELIC_WITH_TSK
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
        while (entry.path.size() > 1 && entry.path.back() == '/') entry.path.pop_back();
        if (entry.path.empty()) entry.path = "/";
        const std::size_t separator = entry.path.find_last_of('/');
        const std::string_view last_component = separator == std::string::npos
            ? std::string_view(entry.path)
            : std::string_view(entry.path).substr(separator + 1);
        if (last_component != name) {
            entry.path = entry.path == "/" ? entry.path + name : entry.path + "/" + name;
        }
        if (entry.path.front() != '/') entry.path.insert(entry.path.begin(), '/');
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
    if (partition_length == 0 || !range_fits(source.size(), partition_start, partition_length)
        || partition_length > static_cast<std::uint64_t>(std::numeric_limits<TSK_OFF_T>::max())) {
        error = "The NTFS partition range is empty, out of bounds, or too large for TSK.";
        listing.limitation = error;
        return false;
    }

    auto* image_context = new (std::nothrow) SourceImage;
    if (image_context == nullptr) {
        error = "Could not allocate the TSK image adapter.";
        listing.limitation = error;
        return false;
    }
    image_context->source = &source;
    image_context->partition_start = partition_start;
    image_context->partition_length = partition_length;

    TSK_IMG_INFO* image = tsk_img_open_external(
        image_context, static_cast<TSK_OFF_T>(partition_length), 512,
        read_image, close_image, image_status);
    if (image == nullptr) {
        delete image_context;
        error = tsk_error_message("TSK could not initialize its read-only image adapter.");
        listing.limitation = error;
        return false;
    }

    TSK_FS_INFO* file_system = tsk_fs_open_img(image, 0, TSK_FS_TYPE_NTFS);
    if (file_system == nullptr) {
        error = image_context->read_error.empty()
            ? tsk_error_message("TSK could not open this volume as NTFS.")
            : image_context->read_error;
        tsk_img_close(image);
        listing.limitation = error;
        return false;
    }

    InventoryContext context{listing};
    const uint8_t walk_result = tsk_fs_dir_walk(
        file_system, file_system->root_inum,
        static_cast<TSK_FS_DIR_WALK_FLAG_ENUM>(
            TSK_FS_DIR_WALK_FLAG_ALLOC | TSK_FS_DIR_WALK_FLAG_RECURSE
            | TSK_FS_DIR_WALK_FLAG_NOORPHAN),
        inventory_callback, &context);

    if (context.allocation_failure) {
        error = "Memory allocation failed while collecting the NTFS inventory.";
    } else if (walk_result != 0) {
        const char* read_error = image_context->read_error.c_str();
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

    tsk_fs_close(file_system);
    tsk_img_close(image);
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

} // namespace filerelic
