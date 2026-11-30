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
run_step "cmake configure (-Wall -Wextra)" cmake -S . -B build -DCMAKE_CXX_FLAGS="-Wall -Wextra"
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

echo "=== VERIFY_ALL SUMMARY ==="
printf '%s\n' "${SUMMARY[@]}"
echo "VERIFY_ALL: PASS"
