# SPDX-License-Identifier: GPL-2.0-only
"""Create a public test archive from a closed list of runtime files."""
import hashlib
import io
from pathlib import Path
import platform
import re
import sys
import tarfile
import zipfile

build, destination = map(Path, sys.argv[1:3])
commit = sys.argv[3]
if not re.fullmatch("[0-9a-f]{40}", commit):
    sys.exit("Expected the full source revision")

module = "church-broadcast-manager"
stage = build / "rundir/Release"
locales = ("bn-BD", "en-US", "es-ES", "pt-BR", "pt-PT", "ru-RU", "zh-CN")
resources = ["LICENSE", "manifest.json", *(f"locale/{lang}.ini" for lang in locales)]
target = (platform.system(), platform.machine())
if target == ("Linux", "x86_64"):
    label, suffix = "linux-x86_64", ".tar.gz"
    executable = module + ".so"
    data = module
    files = {executable: f"{module}/bin/64bit/{executable}"}
    files.update({f"{data}/{name}": f"{module}/data/{name}" for name in resources})
elif target == ("Darwin", "arm64"):
    label, suffix = "macos-arm64", ".zip"
    bundle = module + ".plugin/Contents"
    executable = f"{bundle}/MacOS/{module}"
    data = f"{bundle}/Resources"
    files = {executable: executable, f"{bundle}/Info.plist": f"{bundle}/Info.plist"}
    files.update({f"{data}/{name}": f"{data}/{name}" for name in resources})
else:
    sys.exit("Unsupported artifact platform")

actual = set()
for path in stage.rglob("*"):
    if path.is_symlink() or not (path.is_file() or path.is_dir()):
        sys.exit("Unexpected link or special file in staging area")
    if path.is_file():
        actual.add(path.relative_to(stage).as_posix())
if stage.is_symlink() or actual != files.keys():
    sys.exit("Unexpected or missing staged files")
for name in resources:
    source = Path("LICENSE") if name == "LICENSE" else Path("data") / name
    if (stage / data / name).read_bytes() != source.read_bytes():
        sys.exit("Staged resources differ from the checkout")

# Do not inherit local filenames, owner IDs, timestamps or extra archive attributes.
destination.mkdir(mode=0o700, exist_ok=False)
archive = destination / f"cbm-test-obs33.0.2-{label}-{commit}{suffix}"
if suffix == ".tar.gz":
    with tarfile.open(archive, "x:gz") as out:
        for path, name in files.items():
            content = (stage / path).read_bytes()
            info = tarfile.TarInfo(name)
            info.size = len(content)
            info.mode = 0o755 if path == executable else 0o644
            out.addfile(info, io.BytesIO(content))
    with tarfile.open(archive) as check:
        for path, name in files.items():
            if check.extractfile(name).read() != (stage / path).read_bytes():
                sys.exit("Tar verification failed")
else:
    with zipfile.ZipFile(archive, "x") as out:
        for path, name in files.items():
            info = zipfile.ZipInfo(name)
            info.external_attr = (0o100755 if path == executable else 0o100644) << 16
            out.writestr(info, (stage / path).read_bytes(), zipfile.ZIP_DEFLATED)
    with zipfile.ZipFile(archive) as check:
        for path, name in files.items():
            if check.read(name) != (stage / path).read_bytes():
                sys.exit("ZIP verification failed")

digest = hashlib.sha256(archive.read_bytes()).hexdigest()
(destination / "SHA256SUMS").write_text(f"{digest}  {archive.name}\n", encoding="ascii")
print(f"Verified {len(files)} runtime files. SHA-256 {digest}")
