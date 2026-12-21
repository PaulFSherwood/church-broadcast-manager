# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the macOS verifier with synthetic tool output on either CI host."""
from contextlib import ExitStack, redirect_stdout
import io
from pathlib import Path
import runpy
import sys
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET


class MacDependencyTests(unittest.TestCase):
    verifier = Path(__file__).with_name("ci-verify.py")
    # The heading includes forbidden paths and all required names. Neither counts.
    build = Path("/Users/runner/work/.deps/Qt libobs obs-frontend-api")
    binary = build / "rundir/Release/church-broadcast-manager.plugin/Contents/MacOS/church-broadcast-manager"
    libraries = ("@rpath/libobs.framework/libobs", "@rpath/obs-frontend-api.dylib",
                 "@rpath/QtCore.framework/QtCore")

    def verify(self, listing, arch="arm64"):
        cases = ET.Element("testsuite")
        for name in ("schedule", "runtime-config", "plugin-identity", "credential-store", "authorization", "keychain",
                     "output-dialog", "stream-sync", "destination-policy", "endpoint-policy", "platform-policy", "https-policy"):
            ET.SubElement(cases, "testcase", name=name, status="run")

        def tool(args, **kwargs):
            return {("lipo", "-archs", self.binary): arch, ("otool", "-L", self.binary): listing}[args]

        with ExitStack() as stack:
            stack.enter_context(patch.object(sys, "argv", [str(self.verifier), str(self.build)]))
            stack.enter_context(patch("platform.system", return_value="Darwin"))
            stack.enter_context(patch.object(ET, "parse", return_value=cases))
            stack.enter_context(patch("subprocess.check_output", side_effect=tool))
            stack.enter_context(redirect_stdout(io.StringIO()))
            runpy.run_path(str(self.verifier))

    @staticmethod
    def entries(libraries):
        return "".join(f"\t{path} (compatibility version 1.0.0, current version 1.0.0)\n" for path in libraries)

    def test_heading_is_not_a_dependency(self):
        for suffix in (":", " (architecture arm64):"):
            with self.subTest(suffix=suffix):
                self.verify(f"{self.binary}{suffix}\n" + self.entries(self.libraries))

    def test_rejects_forbidden_paths_in_actual_entries(self):
        for path in ("/Users/runner/lib.dylib", "/opt/homebrew/lib/lib.dylib", "@rpath/.deps/lib.dylib"):
            for libraries in ((path, *self.libraries), (*self.libraries, path)):
                with self.subTest(libraries=libraries), self.assertRaisesRegex(SystemExit, "Runner-specific"):
                    self.verify(f"{self.binary}:\n" + self.entries(libraries))

    def test_heading_cannot_supply_a_missing_library(self):
        for missing in self.libraries:
            with self.subTest(missing=missing), self.assertRaisesRegex(SystemExit, "Required OBS or Qt"):
                self.verify(f"{self.binary}:\n" + self.entries(p for p in self.libraries if p != missing))

    def test_rejects_missing_or_unexpected_headings(self):
        entries = self.entries(self.libraries)
        for listing in ("", entries, f"{self.binary}:\n", "other:\n" + entries,
                        f"{self.binary}:\nother:\n" + entries):
            with self.subTest(listing=listing), self.assertRaisesRegex(SystemExit, "otool"):
                self.verify(listing)

    def test_rejects_wrong_architecture(self):
        with self.assertRaisesRegex(SystemExit, "arm64"):
            self.verify(f"{self.binary}:\n" + self.entries(self.libraries), arch="x86_64")


if __name__ == "__main__":
    unittest.main()
