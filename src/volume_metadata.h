#pragma once

#include "image_inspector.h"

namespace filerelic {

// Reads the primary superblock within the selected partition. A failed geometry
// or checksum check keeps the original probable-signature result.
void read_volume_metadata(ReadOnlySource& source, std::uint64_t start, std::uint64_t length,
                          FileSystemInfo& info);

} // namespace filerelic
