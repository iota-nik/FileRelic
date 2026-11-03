#pragma once

#include <cstdint>
#include <string>

#include "image_inspector.h"
#include "image_source.h"

namespace filerelic {

// Enumerates allocated NTFS names and metadata within a bounded partition
// range. TSK types are kept inside the adapter implementation.
bool inventory_ntfs(ReadOnlySource& source,
                    std::uint64_t partition_start,
                    std::uint64_t partition_length,
                    DirectoryListing& listing,
                    std::string& error);

} // namespace filerelic
