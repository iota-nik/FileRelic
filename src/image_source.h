#pragma once

// Read-only access to the bytes of a disk image.
//
// Everything that looks inside an image (partition scanner, filesystem readers,
// and later a real parser such as The Sleuth Kit) asks a ReadOnlySource for
// bytes instead of opening the file itself. That gives us ONE place where:
//   * every read is bounds-checked,
//   * there is no way to write (the interface has no write method),
//   * a later source (E01 image, physical drive) can be swapped in.

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <utility>
#include <string>
#include <vector>

namespace filerelic {

using StopFlag = std::shared_ptr<const std::atomic_bool>;

inline bool stop_requested(const StopFlag& stop) {
    return stop && stop->load(std::memory_order_relaxed);
}

struct ReadResult {
    std::vector<std::uint8_t> bytes;
    std::optional<std::string> error;

    [[nodiscard]] bool ok() const { return !error.has_value(); }
};

class ReadOnlySource {
public:
    virtual ~ReadOnlySource() = default;

    [[nodiscard]] virtual std::uint64_t size() const = 0;
    // Reads exactly `length` bytes starting at `offset`, or returns an error.
    // A short or out-of-range read is always an error, never silent zeros.
    [[nodiscard]] virtual ReadResult read(std::uint64_t offset, std::uint64_t length) = 0;
    [[nodiscard]] virtual std::string description() const = 0;
};

// True when [offset, offset + length) lies inside a source of `source_size`
// bytes. Written so it cannot overflow, even for huge malformed values.
[[nodiscard]] inline bool range_fits(std::uint64_t source_size,
                                     std::uint64_t offset,
                                     std::uint64_t length) {
    return offset <= source_size && length <= source_size - offset;
}

// Restricts absolute image offsets to one partition while preserving the
// offsets used in reports. An invalid range produces an empty view.
class PartitionSource final : public ReadOnlySource {
public:
    PartitionSource(ReadOnlySource& source, std::uint64_t start, std::uint64_t length)
        : source_(source), start_(start),
          end_(range_fits(source.size(), start, length) ? start + length : 0) {}
    std::uint64_t size() const override { return end_; }
    std::string description() const override { return source_.description(); }
    ReadResult read(std::uint64_t offset, std::uint64_t length) override {
        if (offset < start_ || !range_fits(end_, offset, length))
            return {{}, "Read exceeds partition boundary"};
        return source_.read(offset, length);
    }
private:
    ReadOnlySource& source_;
    std::uint64_t start_, end_;
};

// A regular image file opened for reading only.
class FileImageSource final : public ReadOnlySource {
public:
    // Largest single read we allow. Stops a corrupt length field from asking for
    // gigabytes of memory.
    static constexpr std::uint64_t max_read_bytes = 16ULL * 1024ULL * 1024ULL;

    // Returns nullptr and fills `error` when the path cannot be used.
    static std::unique_ptr<FileImageSource> open(const std::filesystem::path& path,
                                                 std::string& error, StopFlag stop = {});

    [[nodiscard]] std::uint64_t size() const override { return size_; }
    [[nodiscard]] ReadResult read(std::uint64_t offset, std::uint64_t length) override;
    [[nodiscard]] std::string description() const override { return path_.string(); }

private:
    FileImageSource(std::filesystem::path path, std::ifstream stream, std::uint64_t size)
        : path_(std::move(path)), stream_(std::move(stream)), size_(size) {}

    StopFlag stop_;
    std::filesystem::path path_;
    std::ifstream stream_;
    std::uint64_t size_;
};

} // namespace filerelic
