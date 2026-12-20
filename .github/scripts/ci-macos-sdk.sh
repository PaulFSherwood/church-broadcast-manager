#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Only stage OBS development headers/frameworks in the ephemeral runner workspace.
set -euo pipefail
sdk=${1:?SDK staging directory}
obs="$PWD/.deps/obs"
[[ "$(uname -sm)" == "Darwin arm64" ]]
[[ $(git -C "$obs" rev-parse HEAD) == 3047d4a4fd5cc32767338a6dd218ada532f51043 ]]
xcodebuild -version

# OBS's pinned CMakePresets.json carries SHA-256 hashes for its Qt and obs-deps archives.
cmake -S "$obs" -B "$obs/build-arm64" -G Xcode \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
  -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO -DCMAKE_TLS_VERIFY=ON \
  -DOBS_VERSION_OVERRIDE=33.0.2 -DENABLE_FRONTEND=OFF -DENABLE_PLUGINS=OFF \
  -DENABLE_BROWSER=OFF -DENABLE_SCRIPTING=OFF
cmake --build "$obs/build-arm64" --target obs-frontend-api --config Release --parallel 3
cmake --install "$obs/build-arm64" --component Development --config Release --prefix "$sdk"
