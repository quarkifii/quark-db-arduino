#!/usr/bin/env bash
# Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
# SPDX-License-Identifier: MIT
# See LICENSE at the repository root for the full license text.

# Runs inside the container: build and run the live cloud tests.
# Expects the repository at /quarkdb, a build cache at /build and the
# server's settings in QUARKDB_CLOUD_*. Arguments are passed to gtest.
set -euo pipefail

BUILD_DIR="/build/cloud-tests"
cmake -S /quarkdb/test -B "$BUILD_DIR" \
  -DCMAKE_BUILD_TYPE=Debug \
  -DQUARKDB_CLOUD_TESTS=ON \
  -DARDUINOJSON_SRC_DIR=/opt/ArduinoJson/src \
  -DPUBSUBCLIENT_SRC_DIR=/opt/PubSubClient/src \
  -DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=/opt/googletest \
  -DFETCHCONTENT_FULLY_DISCONNECTED=ON >/dev/null
echo "Building live cloud tests..."
if ! cmake --build "$BUILD_DIR" -j"$(nproc)" >/tmp/build.log 2>&1; then
  cat /tmp/build.log
  echo "Build failed"
  exit 1
fi

export ASAN_OPTIONS="detect_leaks=1:detect_stack_use_after_return=1:strict_string_checks=1:check_initialization_order=1"
export LSAN_OPTIONS="suppressions=/etc/quarkdb/lsan.supp:print_suppressions=0"
export UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1"

# One platform after the other: both are the same device to the server
status=0
for platform in esp8266 esp32; do
  echo "================ $platform ================"
  rc=0
  "$BUILD_DIR/quarkdb_cloud_tests_$platform" --gtest_color=yes "$@" || rc=$?
  [ "$rc" = 2 ] && exit 2   # server not usable, no test was run
  [ "$rc" = 0 ] || status=1
done
exit $status
