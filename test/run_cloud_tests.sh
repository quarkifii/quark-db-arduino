#!/usr/bin/env bash
# Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
# SPDX-License-Identifier: MIT
# See LICENSE at the repository root for the full license text.

# Run the cloud backup tests (query, sync, oplog, snapshot, restore, delete)
# against a real cloud server. The device runs on the usual mocks (SPIFFS,
# Serial, ESP); MQTT is the real PubSubClient over a real connection.
#
#   ./run_cloud_tests.sh <cloudip> <cloud port> <mqtt username> <mqtt password> \
#                        <upstream topic> <downstream topic> [gtest flags...]
#
#   upstream topic     device -> cloud (QuarkSyncConfig::publishTopic)
#   downstream topic   cloud -> device (QuarkSyncConfig::subscribeTopic)
#
# Every test drops its lists from the cloud when it ends. Lists of a run that
# was stopped are dropped when the next run on the same topics starts (their
# names are kept in the build volume); no other list is ever dropped.
#
# Use the topics of a device reserved for testing. Pass "" as username for an
# anonymous broker. Exits 0 if everything passed, 1 if a test failed, 2 if
# the server could not be used at all.
#
# Environment (optional):
#   QUARKDB_CLOUD_CLIENT_ID    MQTT client id, if the broker expects a certain one
#   QUARKDB_CLOUD_TIMEOUT_MS   longest wait for an answer (default 10000)
#   QUARKDB_CLOUD_QUIET_MS     how long "nothing is sent" is watched (default 500)
#   QUARKDB_CLOUD_MAX_INBOUND  device's maxInboundBytes (default: the library's, 1024)
set -euo pipefail

if [ $# -lt 6 ]; then
  echo "Usage: $0 <cloudip> <cloud port> <mqtt username> <mqtt password> <upstream topic> <downstream topic> [gtest flags...]" >&2
  exit 2
fi
if ! [[ "$2" =~ ^[0-9]+$ ]] || [ "$2" -lt 1 ] || [ "$2" -gt 65535 ]; then
  echo "Invalid cloud port: $2" >&2
  exit 2
fi

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$HERE/.." && pwd)"
IMAGE="${QUARKDB_TEST_IMAGE:-quarkdb-tests:latest}"
VOLUME="${QUARKDB_TEST_VOLUME:-quarkdb-test-build}"

export QUARKDB_CLOUD_HOST="$1" QUARKDB_CLOUD_PORT="$2" QUARKDB_CLOUD_USER="$3" QUARKDB_CLOUD_PASS="$4"
export QUARKDB_CLOUD_UPSTREAM="$5" QUARKDB_CLOUD_DOWNSTREAM="$6"
shift 6

docker build -q -t "$IMAGE" "$HERE/docker" >/dev/null

# A server on this machine must be reachable from the container: Linux shares
# the host's network, Docker Desktop has a name for the host.
NETWORK=(--network host)
if [[ "$(docker info --format '{{.OperatingSystem}}')" == *"Docker Desktop"* ]]; then
  NETWORK=()
  case "$QUARKDB_CLOUD_HOST" in
    localhost|127.*|::1) export QUARKDB_CLOUD_HOST=host.docker.internal ;;
  esac
fi

TTY_FLAGS=()
[ -t 1 ] && TTY_FLAGS=(-t)

# "-e NAME" without a value: the password is not on docker's command line
exec docker run --rm "${TTY_FLAGS[@]+"${TTY_FLAGS[@]}"}" "${NETWORK[@]+"${NETWORK[@]}"}" \
  -e QUARKDB_CLOUD_HOST -e QUARKDB_CLOUD_PORT -e QUARKDB_CLOUD_USER -e QUARKDB_CLOUD_PASS \
  -e QUARKDB_CLOUD_UPSTREAM -e QUARKDB_CLOUD_DOWNSTREAM \
  -e QUARKDB_CLOUD_CLIENT_ID -e QUARKDB_CLOUD_TIMEOUT_MS -e QUARKDB_CLOUD_QUIET_MS \
  -e QUARKDB_CLOUD_MAX_INBOUND \
  -v "$REPO:/quarkdb:ro" \
  -v "$VOLUME:/build" \
  --entrypoint quarkdb-cloud-test \
  "$IMAGE" "$@"
