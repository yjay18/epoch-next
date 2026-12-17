#!/usr/bin/env python3
# Copyright (c) 2026-present, the Epoch Next developers.
#
# SPDX-License-Identifier: BSD-2-Clause

"""Exercise two clean relaunches in fresh Qt processes with one throwaway profile."""

from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading


class Fixture(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path not in {f"/{n}" for n in range(47)}:
            self.send_error(404)
            return
        self.server.requests.append(self.path)
        body = f"""<!doctype html><link rel="icon" href="data:,">
            <title>Field notes {self.path[1:]}</title><article>
            <h1>Small seas</h1><p>A tidal pool is a little window on the Atlantic.</p></article>""".encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_):
        pass


def run(binary):
    with tempfile.TemporaryDirectory(prefix="epoch-restart-") as root, ThreadingHTTPServer(("127.0.0.1", 0), Fixture) as server:
        server.requests = []
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            profile = Path(root) / "profile"
            (profile / "config").mkdir(parents=True)
            env = dict(os.environ, QT_QPA_PLATFORM="offscreen", EPOCH_RESTART_PORT=str(server.server_port))
            for key in ["XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"]:
                env[key] = root
            for phase in ("first", "restore", "wake"):
                server.requests.clear()
                env["EPOCH_RESTART_PHASE"] = phase
                result = subprocess.run([binary], check=False, cwd=root, env=env, timeout=40)
                paths = sorted(server.requests)
                print(f"{phase} observed {paths}", flush=True)
                result.check_returncode()
                expected = ["/0", "/4", "/5"] if phase == "wake" else ["/4", "/5"]
                if phase == "restore":
                    expected = sorted([*expected, "/17", "/18"])
                if paths != expected:
                    raise AssertionError(f"Expected {expected} during {phase}, got {paths}")
        finally:
            server.shutdown()
            thread.join()


if __name__ == "__main__":
    run(str(Path(sys.argv[1]).resolve()))
