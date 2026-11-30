#include "ntfs_adapter.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iterator>

int main(int argc, char** argv) {
    using namespace filerelic;
    assert(argc == 2);
    const auto root = std::filesystem::path(argv[1]).parent_path();
    std::string error;
    auto source = FileImageSource::open(root / "ntfs-fixture.raw", error);
    assert(source);
    const auto report = inspect_image(root / "ntfs-fixture.raw");
    assert(report.partitions.size() == 1);
    const auto& partition = report.partitions.front();
    auto read = [&](const std::string& path, std::optional<NtfsFileReference> file,
                    const ByteSink& sink, StopFlag stop = {}, const std::function<void(std::uint64_t, std::uint64_t)>& progress =
                        std::function<void(std::uint64_t, std::uint64_t)>{}) {
        return read_ntfs_content(*source, partition.start_byte, partition.length_bytes,
                                 path, file, sink, stop, progress);
    };
    const ByteSink reject = [](const std::uint8_t*, std::size_t) { return false; };
    const std::string path = "/resident.txt";
    std::optional<NtfsFileReference> reference;
    for (const auto& entry : partition.file_system.root_directory.entries) {
        if (entry.path == path && entry.sequence_number)
            reference = NtfsFileReference{entry.inode_number, *entry.sequence_number};
    }
    assert(reference);
    std::string bytes;
    const auto result = read("", reference, [&](const std::uint8_t* data, std::size_t size) {
        bytes.append(reinterpret_cast<const char*>(data), size);
        return true;
    });
    std::ifstream original(root / "ntfs-fixture-originals/resident.txt", std::ios::binary);
    const std::string expected((std::istreambuf_iterator<char>(original)), {});
    assert(result.status == ReadStatus::complete && bytes == expected);
    ++reference->sequence;
    assert(read("", reference, reject).error.find("sequence") != std::string::npos);
    assert(read("/resident.txt:copy", {}, reject).error.find("alternate data streams") != std::string::npos);
    assert(read("/deleted.txt", {}, reject).status == ReadStatus::failed);
    assert(read("/nested", {}, reject).status == ReadStatus::failed);
    auto stop = std::make_shared<std::atomic_bool>(false);
    const auto cancelled = read("/nested/deeper/large.bin", {}, [](const std::uint8_t*, std::size_t) {
        return true;
    }, stop, [&](std::uint64_t done, std::uint64_t total) {
        assert(done > 0 && done < total);
        stop->store(true);
    });
    assert(cancelled.status == ReadStatus::partial);
    assert(cancelled.bytes_delivered > 0 && cancelled.bytes_delivered < cancelled.expected_size);
    assert(cancelled.error.find("cancelled") != std::string::npos);
}
