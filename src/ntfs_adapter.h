#pragma once

#include <cstdint>
#include <string>

#include "ext_reader.h"
#include "image_source.h"

namespace filerelic {

// Enumerates allocated NTFS names and metadata within a bounded partition
// range. TSK types are kept inside the adapter implementation.
bool inventory_ntfs(ReadOnlySource& source,
                    std::uint64_t partition_start,
                    std::uint64_t partition_length,
                    DirectoryListing& listing,
                    std::string& error);

struct NtfsFileReference {
    std::uint64_t address;
    std::uint32_t sequence;
};

ContentReadResult read_ntfs_content(ReadOnlySource& source,
                                   std::uint64_t start, std::uint64_t length,
                                   const std::string& path,
                                   std::optional<NtfsFileReference> reference,
                                   const ByteSink& sink, StopFlag stop = {},
                                   const std::function<void(std::uint64_t, std::uint64_t)>& progress = {});

} // namespace filerelic
