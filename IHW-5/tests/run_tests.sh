#!/usr/bin/env bash
set -eu
# В WSL читаем активные журналы на файловой системе Linux.
export TEST_OUT
TEST_OUT=$(mktemp -d)
save_logs() {
    mkdir -p tests/out
    cp "$TEST_OUT"/*.txt tests/out/
    rm -f "$TEST_OUT"/*.txt
    rmdir "$TEST_OUT"
}
trap save_logs EXIT
python3 tests/check.py
