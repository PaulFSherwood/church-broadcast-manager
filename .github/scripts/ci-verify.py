# SPDX-License-Identifier: GPL-2.0-only
"""Fail the job on missing, skipped or failed suites, even when CTest exits zero."""
from pathlib import Path
import os
import platform
import subprocess
import sys
import xml.etree.ElementTree as ET

build = Path(sys.argv[1])
expected = {
    "schedule", "runtime-config", "plugin-identity", "credential-store", "authorization",
    "output-dialog", "stream-sync", "destination-policy", "endpoint-policy", "platform-policy", "https-policy",
}
module = "church-broadcast-manager"
stage = build / "rundir/Release"
system = platform.system()
if system == "Linux":
    expected.add("secret-service")
    expected.add("dock-sync")
elif system == "Darwin":
    expected.add("keychain")
else:
    sys.exit("Unknown CI platform")

cases = ET.parse(build / "results.xml").findall(".//testcase")
if len(cases) != len(expected) or {case.get("name") for case in cases} != expected:
    sys.exit("Unexpected test inventory")
for case in cases:
    if case.get("status") != "run" or any(case.find(tag) is not None for tag in ("skipped", "error", "failure")):
        sys.exit("Required test did not pass")


def output(*args):
    return subprocess.check_output(args, text=True, env={**os.environ, "LC_ALL": "C"})


if system == "Linux":
    binary = stage / (module + ".so")
    if "Advanced Micro Devices X86-64" not in output("readelf", "-h", binary):
        sys.exit("Expected an x86_64 ELF module")
    links = output("readelf", "-d", binary)
    if "RPATH" in links or "RUNPATH" in links or "libsecret-1.so" not in links:
        sys.exit("Unexpected search paths or missing Secret Service dependency")
else:
    binary = stage / (module + ".plugin") / "Contents/MacOS" / module
    if output("lipo", "-archs", binary).strip() != "arm64":
        sys.exit("Expected an arm64 plugin")
    # The first line names the inspected binary, including its runner workspace.
    heading, _, links = output("otool", "-L", binary).partition("\n")
    if heading not in (f"{binary}:", f"{binary} (architecture arm64):"):
        sys.exit("Unexpected otool filename heading")
    if not links.strip() or any(not line.startswith((" ", "\t")) for line in links.splitlines()):
        sys.exit("Missing or malformed otool dependency entries")
    if any(path in links for path in ("/Users/", "/opt/homebrew/", "/.deps/")):
        sys.exit("Runner-specific dependency in plugin")
if not all(name in links for name in ("libobs", "obs-frontend-api", "Qt")):
    sys.exit("Required OBS or Qt dependency missing")
print(f"Verified {len(cases)} tests, module architecture and dependencies")
