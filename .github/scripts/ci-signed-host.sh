#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Only on an ephemeral, dedicated hosted runner. No signing or permission grants.
set -euo pipefail
umask 077
[[ ${GITHUB_ACTIONS:-} == true && ${CBM_RUNNER_KIND:-} == github-hosted && $(uname -sm) == 'Darwin arm64' ]]
[[ ${GITHUB_RUN_ATTEMPT:-} == 1 && ${GITHUB_REF:-} == refs/heads/development ]]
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
from datetime import datetime, timezone
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import time

work, config = map(Path, sys.argv[1:])
app = work / "OBS.app"


def matches(rule, identifier):
    return isinstance(rule, str) and (rule == identifier or
            (rule.endswith(".*") and identifier.startswith(rule[:-1])))


def read_plist(command):
    proc = subprocess.run(command, capture_output=True, timeout=20)
    if proc.returncode:
        return {}
    try:
        return plistlib.loads(proc.stdout)
    except (ValueError, plistlib.InvalidFileException):
        return {}


signed = read_plist(["/usr/bin/codesign", "-d", "--entitlements", "-", app])
identifier = signed.get("com.apple.application-identifier", "")
if not re.fullmatch(r"[A-Z0-9]+\.com\.obsproject\.obs-studio", identifier):
    sys.exit("signed-identity-valid=0")
print("signed-identity-valid=1", "explicit-group=" + str(int(identifier in signed.get("keychain-access-groups", []))),
      "app-group=" + str(int(identifier in signed.get("com.apple.security.application-groups", []))))

# Inspect only the embedded profile. Never print identifiers, certificates or profile contents.
profile = app / "Contents/embedded.provisionprofile"
print("profile-present=" + str(int(profile.is_file())))
if profile.is_file():
    payload = read_plist(["/usr/bin/security", "cms", "-D", "-i", profile])
    grants = payload.get("Entitlements", {})
    now = datetime.now(timezone.utc).replace(tzinfo=None)
    in_date = payload.get("CreationDate", datetime.max) <= now < payload.get("ExpirationDate", datetime.min)
    print("profile-decoded=" + str(int(bool(payload))), "in-date=" + str(int(in_date)),
          "app-id-allowed=" + str(int(matches(grants.get("com.apple.application-identifier"), identifier))),
          "team-match=" + str(int(signed.get("com.apple.developer.team-identifier") in payload.get("TeamIdentifier", []))),
          "group-allowed=" + str(int(any(matches(rule, identifier) for rule in grants.get("keychain-access-groups", [])))))

result = work / "result"
env = {k: os.environ[k] for k in ("HOME", "USER", "TMPDIR", "GITHUB_ACTIONS")}
env.update(PATH="/usr/bin:/bin", LANG="en_US.UTF-8", CBM_CI_PROBE="read-only-33.0.3",
           CBM_SIGNED_APP_ID=identifier, CBM_PROBE_RESULT=str(result))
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
    if not re.fullmatch(r"(valid=[01] kill-on-invalid=[01] entitlements-validated=[01]|code-error=-?\d{1,10}|status-missing=1) "
                        r"(task-missing=1|identity-match=0|identity-match=1 explicit-group=[01] "
                        r"(account-missing=1|query-missing=1|lookup-status=-?\d{1,10}))", status):
        sys.exit("Unexpected probe result")
    print("Signed OBS runtime", status, flush=True)
    # Only errSecItemNotFound is expected for this fresh account. Never create it.
    if not status.endswith(" lookup-status=-25300") or not status.startswith("valid=1 "):
        sys.exit("Read-only Keychain check blocked or inconclusive")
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
