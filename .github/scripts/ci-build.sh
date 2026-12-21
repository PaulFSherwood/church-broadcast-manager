#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Run from the source root. Both paths must refer to the current runner's workspace.
set -euo pipefail
build=${1:?build directory}
sdk=${2:?OBS SDK prefix}
python3 -I .github/scripts/ci-verify-tests.py
common=(-DCBM_BUILD_TESTS=ON "-DCBM_CI_SDK_ROOT=$sdk")
case "$(uname -s)-$(uname -m)" in
  Linux-x86_64)
    packages="$sdk/lib/x86_64-linux-gnu/cmake"
    cmake -S . -B "$build" -G Ninja "${common[@]}" \
      -DCMAKE_BUILD_TYPE=Release -DCMAKE_SKIP_BUILD_RPATH=OFF \
      -Dlibobs_DIR="$packages/libobs" -Dobs-frontend-api_DIR="$packages/obs-frontend-api" \
      -DCBM_WITH_SECRET_SERVICE=ON
    ;;
  Darwin-arm64)
    deps=${3:?OBS dependency directory}
    qt="$deps/obs-deps-qt6-2026-10-23-universal"
    prebuilt="$deps/obs-deps-2026-10-23-universal"
    test -d "$qt/lib/cmake/Qt6" && test -d "$prebuilt" || exit 1
    if [[ ${4:-} == probe ]]; then
      common+=(-DCBM_BUILD_KEYCHAIN_PROBE=ON)
    fi
    cmake -S . -B "$build" -G Xcode "${common[@]}" -DCBM_WITH_KEYCHAIN=ON \
      -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
      -DCMAKE_PREFIX_PATH="$sdk;$qt;$prebuilt" -DQt6_DIR="$qt/lib/cmake/Qt6" \
      -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO
    if [[ ${4:-} == probe ]]; then
      cmake --build "$build" --config Release --parallel 3 --target cbm-keychain-probe
      exit 0
    fi
    ;;
  *) echo "Unsupported CI architecture" >&2; exit 1 ;;
esac
cmake --build "$build" --config Release --parallel 3

# Run the entire suite. Do not publish the test logs or pass secrets into CTest.
if [[ $(uname -s) == Darwin ]]; then
  export DYLD_FRAMEWORK_PATH="$sdk/Frameworks:$qt/lib:$prebuilt/Frameworks"
  export DYLD_LIBRARY_PATH="$sdk/lib:$prebuilt/lib:$qt/lib"
  export QT_PLUGIN_PATH="$qt/plugins"
fi
ctest --test-dir "$build" -C Release --no-tests=error --timeout 90 --output-junit "$build/results.xml"
python3 -I .github/scripts/ci-verify.py "$build"
