#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

SUMMARY=()

run_step() {
    local label="$1"
    shift
    if "$@"; then
        SUMMARY+=("PASS: $label")
    else
        SUMMARY+=("FAIL: $label")
        printf '%s\n' "${SUMMARY[@]}"
        echo "VERIFY_ALL: FAIL"
        exit 1
    fi
}

rm -rf build
run_step "cmake configure (-Wall -Wextra)" cmake -S . -B build \
    -DCMAKE_CXX_FLAGS="-Wall -Wextra" -DFILERELIC_ENABLE_TSK="${FILERELIC_ENABLE_TSK:-ON}"
run_step "cmake build" cmake --build build -j
run_step "ctest" ctest --test-dir build --output-on-failure

if command -v mke2fs >/dev/null 2>&1 && command -v debugfs >/dev/null 2>&1; then
    run_step "create_real_ext4_fixture.py 1024" python3 tools/create_real_ext4_fixture.py 1024
    run_step "verify_real_ext4.py" python3 tools/verify_real_ext4.py build/filerelic testdata/real-ext4-1024.raw
    run_step "create_deleted_fixture.py 1024" python3 tools/create_deleted_fixture.py 1024
    run_step "verify_ext_content.py" python3 tools/verify_ext_content.py build/filerelic
else
    SUMMARY+=("SKIP: real ext4 fixtures (mke2fs/debugfs not found)")
fi

if grep -q '^TSK_FOUND:INTERNAL=1$' build/CMakeCache.txt; then
    for tool in mkntfs ntfscp ntfstruncate fls istat icat cmp sha256sum; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            echo "VERIFY_ALL: FAIL (TSK is enabled, but NTFS verification requires $tool)"
            exit 1
        fi
    done
    ntfs_fixture=build/ntfs-verification
    run_step "create_ntfs_fixture.py" python3 tools/create_ntfs_fixture.py "$ntfs_fixture"
    run_step "verify_ntfs.py" python3 tools/verify_ntfs.py build/filerelic "$ntfs_fixture/ntfs-fixture.json"
else
    SUMMARY+=("SKIP: NTFS fixtures and content verification (TSK unavailable or disabled)")
fi

echo "=== VERIFY_ALL SUMMARY ==="
printf '%s\n' "${SUMMARY[@]}"
echo "VERIFY_ALL: PASS"
