#include "volume_access.h"

#include <atomic>
#include <cassert>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace {

fs::path make_temp_dir(const std::string& name) {
    fs::path dir = fs::temp_directory_path() / ("filerelic-" + name);
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    return dir;
}

} // namespace

int main(int argc, char** argv) {
    assert(argc >= 2);
    const fs::path fixture = argv[1];
    assert(fs::exists(fixture));

    const fs::path out_dir = make_temp_dir("ext-hardening");

    // 1. ProgressCallback must receive monotonic (bytes_done, bytes_total) updates during extract_file.
    {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> updates;
        filerelic::ProgressCallback on_progress = [&](std::uint64_t done, std::uint64_t total) {
            updates.emplace_back(done, total);
        };
        auto res = filerelic::extract_file(fixture, 0, "/notes.txt", out_dir, {}, on_progress);
        assert(res.read.status == filerelic::ReadStatus::complete);
        assert(!updates.empty());
        assert(updates.back().first == updates.back().second);
        assert(updates.back().second == res.read.bytes_delivered);
        for (size_t i = 1; i < updates.size(); ++i) {
            assert(updates[i].first >= updates[i - 1].first);
            assert(updates[i].second == updates[0].second);
        }
    }

    // 2. StopFlag cancellation mid-extract (tripped inside ProgressCallback) must abort and leave no finalized non-.partial file.
    {
        const fs::path cancel_dir = out_dir / "cancel";
        fs::create_directories(cancel_dir);
        auto stop = std::make_shared<std::atomic_bool>(false);
        filerelic::ProgressCallback trip_stop = [&](std::uint64_t, std::uint64_t) {
            stop->store(true, std::memory_order_relaxed);
        };
        auto res = filerelic::extract_file(fixture, 0, "/notes.txt", cancel_dir, stop, trip_stop);
        assert(res.read.status != filerelic::ReadStatus::complete);
        assert(!fs::exists(cancel_dir / "notes.txt"));
    }

    // 3. StopFlag cancellation on list_path must abort cleanly.
    {
        auto stop = std::make_shared<std::atomic_bool>(true);
        auto res = filerelic::list_path(fixture, 0, "/", stop);
        assert(!res.ok);
    }

    // 4. Error paths: missing path, truncated image, bad partition number.
    {
        auto missing = filerelic::list_path(fixture, 0, "/does-not-exist");
        assert(!missing.ok);

        auto bad_part = filerelic::list_path(fixture, 99, "/");
        assert(!bad_part.ok);

        const fs::path trunc_img = out_dir / "truncated.raw";
        {
            std::ofstream f(trunc_img, std::ios::binary);
            f.write("short", 5);
        }
        auto trunc_res = filerelic::list_path(trunc_img, 0, "/");
        assert(!trunc_res.ok);
    }

    std::error_code ec;
    fs::remove_all(out_dir, ec);
    std::cout << "ext_hardening_test: all assertions passed\n";
    return 0;
}
