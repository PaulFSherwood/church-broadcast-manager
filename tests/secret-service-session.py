# SPDX-License-Identifier: GPL-2.0-only
"""Run only against an ephemeral, activation-free bus and a synthetic GNOME keyring."""
from pathlib import Path
import os
import secrets
import subprocess
import sys
import tempfile
import time


def stop(child):
    if child.poll() is None:
        child.terminate()
        try:
            child.wait(timeout=4)
        except subprocess.TimeoutExpired:
            child.kill()
            child.wait()


def run(root, executable):
    # No inherited display, keyring socket, session bus, login directory or service activation.
    env = {"PATH": "/usr/bin:/bin", "LANG": "C.UTF-8", "HOME": str(root)}
    for key in ("XDG_RUNTIME_DIR", "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME",
                "XDG_STATE_HOME", "GNOME_KEYRING_CONTROL"):
        path = root / key
        path.mkdir(mode=0o700)
        env[key] = str(path)
    address = "unix:path=" + str(root / "bus")
    env["DBUS_SESSION_BUS_ADDRESS"] = address
    config = root / "bus.conf"
    config.write_text(f"""<busconfig>
        <type>session</type><listen>{address}</listen><auth>EXTERNAL</auth>
        <policy context="default">
          <allow send_destination="*"/><allow receive_sender="*"/><allow own="*"/>
        </policy>
    </busconfig>""")
    bus = subprocess.Popen(["dbus-daemon", "--nofork", "--config-file=" + str(config)],
                           env=env, cwd=root, stdin=subprocess.DEVNULL)
    password = secrets.token_hex(32).encode()
    synthetic = secrets.token_hex(32).encode()
    try:
        for _ in range(80):
            if (root / "bus").is_socket():
                break
            if bus.poll() is not None:
                raise RuntimeError("Private bus failed to start")
            time.sleep(.05)
        else:
            raise RuntimeError("Private bus socket missing")

        def invoke(mode, pid):
            result = subprocess.run([executable, mode, str(pid)], env=env, cwd=root, timeout=15,
                                    input=synthetic, capture_output=True)
            # Never forward backend errors, item values or provider messages.
            if result.returncode:
                raise RuntimeError(f"Isolated check {mode} failed at step {result.returncode}")
            if result.stderr or result.stdout:
                raise RuntimeError(f"Unexpected output from {mode}")
            print("Passed", mode, flush=True)

        invoke("unavailable", 0)
        for phase in (("save", "restore", "lock"), ("restart", "duplicate")):
            daemon = subprocess.Popen(["gnome-keyring-daemon", "--foreground", "--components=secrets",
                                       "--unlock", "--control-directory=" + env["GNOME_KEYRING_CONTROL"]],
                                      cwd=root, env=env, stdin=subprocess.PIPE,
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                daemon.stdin.write(password)
                daemon.stdin.close()
                for _ in range(100):
                    if daemon.poll() is not None:
                        raise RuntimeError("Private keyring daemon exited")
                    owner = subprocess.run(["gdbus", "call", "--session", "--dest", "org.freedesktop.DBus",
                                            "--object-path", "/org/freedesktop/DBus", "--method",
                                            "org.freedesktop.DBus.GetConnectionUnixProcessID", "org.freedesktop.secrets"],
                                           env=env, cwd=root, capture_output=True, timeout=3)
                    if owner.returncode == 0:
                        if owner.stdout.strip() != f"(uint32 {daemon.pid},)".encode():
                            raise RuntimeError("Unexpected provider on isolated bus")
                        break
                    time.sleep(.05)
                else:
                    raise RuntimeError("Private Secret Service did not register")
                if not (root / "XDG_DATA_HOME/keyrings/login.keyring").is_file():
                    raise RuntimeError("Private persistent keyring missing")
                for mode in phase:
                    invoke(mode, daemon.pid)
            finally:
                stop(daemon)
            for path in root.rglob("*"):
                if path.is_file() and not path.is_symlink() and synthetic in path.read_bytes():
                    raise RuntimeError("Synthetic key found outside protected storage")
        invoke("stopped", 0)
    finally:
        stop(bus)


if __name__ == "__main__":
    os.umask(0o077)
    with tempfile.TemporaryDirectory(prefix="cbm-vault-", dir="/tmp") as folder:
        run(Path(folder), str(Path(sys.argv[1]).resolve(strict=True)))
