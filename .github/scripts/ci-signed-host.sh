#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Only on an ephemeral, dedicated hosted runner. No signing or permission grants.
set -euo pipefail
umask 077
[[ ${GITHUB_ACTIONS:-} == true && ${CBM_RUNNER_KIND:-} == github-hosted && $(uname -sm) == 'Darwin arm64' ]]
config="$HOME/Library/Application Support/obs-studio"
[[ ! -e "$config" && ! -L "$config" ]] || { echo 'Expected a fresh runner with no OBS settings'; exit 1; }
work=$(mktemp -d "$RUNNER_TEMP/cbm-host.XXXXXXXX")
dmg=OBS-Studio-33.0.3-macOS-Apple.dmg
curl --proto '=https' -fsSL --retry 3 --max-time 240 -o "$work/$dmg" \
  "https://github.com/obsproject/obs-studio/releases/download/33.0.3/$dmg"
echo "92212873b6f84c54285203cac3f846590ac00dfad76b312cf266100ff5edf0c8  $work/$dmg" | shasum -a 256 -c -
mkdir "$work/mount"
hdiutil attach -readonly -nobrowse -noautoopen -mountpoint "$work/mount" "$work/$dmg" >/dev/null
trap 'hdiutil detach "$work/mount" >/dev/null' EXIT
app="$work/OBS.app"
ditto "$work/mount/OBS.app" "$app"
codesign --verify --strict --deep "$app"
plist="$app/Contents/Info.plist"
[[ $(plutil -extract CFBundleIdentifier raw "$plist") == com.obsproject.obs-studio ]]
[[ $(plutil -extract CFBundleShortVersionString raw "$plist") == 33.0.3 ]]
echo 'Verified official OBS 33.0.3 app signature and pinned Apple Silicon disk image'

# Skip the first-run explanation only. Do not grant TCC permissions.
mkdir -p "$config/plugins"
printf '[General]\nMacOSPermissionsDialogLastShown=1\n' > "$config/global.ini"
bundle=cbm-keychain-probe.plugin
ditto "$RUNNER_TEMP/build/Release/$bundle" "$config/plugins/$bundle"
python3 -I - "$work" "$config" <<'PY'
import os
from pathlib import Path
import re
import subprocess
import sys
import time

work, config = map(Path, sys.argv[1:])
result = work / "result"
env = {k: os.environ[k] for k in ("HOME", "USER", "TMPDIR", "GITHUB_ACTIONS")}
env.update(PATH="/usr/bin:/bin", LANG="en_US.UTF-8", CBM_CI_PROBE="signed-obs-33.0.3", CBM_PROBE_RESULT=str(result))
# No host output, environment dumps, profiles or logs leave the runner.
host = subprocess.Popen([work / "OBS.app/Contents/MacOS/OBS", "--disable-updater", "--disable-shutdown-check"],
                        cwd=work, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
try:
    for _ in range(180):
        if result.exists() or host.poll() is not None:
            break
        time.sleep(0.5)
    if not result.is_file():
        logs = list((config / "logs").glob("*.txt"))
        seen = any(b"cbm-keychain-probe" in log.read_bytes() for log in logs)
        sys.exit(f"Probe did not report. Host exited={host.poll() is not None}, probe seen in log={seen}")
    status = result.read_text()
    if status != "passed":
        if not re.fullmatch(r"(initial-lookup-failed|add-failed-[0-9]+|read-failed|update-failed|passed)(-cleanup-failed)?", status):
            sys.exit("Unexpected probe result")
        sys.exit("Synthetic Keychain probe: " + status)
    print("Signed OBS: synthetic add, reopen, read, replace, delete and absence checks passed")
finally:
    if host.poll() is None:
        host.terminate()
        try:
            host.wait(timeout=10)
        except subprocess.TimeoutExpired:
            host.kill()
            host.wait()
PY
codesign --verify --strict --deep "$app"
