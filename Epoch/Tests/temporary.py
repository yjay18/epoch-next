#!/usr/bin/env python3
# Copyright (c) 2026-present, the Epoch Next developers.
#
# SPDX-License-Identifier: BSD-2-Clause

"""Keep an ordinary private session open while two temporary browser instances come and go."""

from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time


class Fixture(BaseHTTPRequestHandler):
    def do_GET(self):
        actions = {"/seed/owner", "/seed/guest", "/check/owner", "/check/guest", "/hold/owner", "/retained/guest"}
        if self.path not in actions:
            self.send_error(404)
            return
        self.server.requests.append((self.path, self.headers.get("Cookie")))
        if self.path == "/hold/owner":
            self.server.waiting.set()
            if not self.server.release.wait(49):
                self.send_error(504)
                return
        page = b"""<!doctype html><meta charset=utf-8><title>Checking storage</title><link rel=icon href=data:,>
        <script>
        try {
            const [, step, name] = location.pathname.split("/");
            const cookie = "window=" + name;
            if (step === "seed") {
                if (document.cookie || localStorage.getItem("test")) throw Error("not empty");
                document.cookie = cookie + "; path=/; SameSite=Lax";
                localStorage.setItem("test", name);
            }
            if (document.cookie !== cookie || localStorage.getItem("test") !== name) throw Error("wrong session");
            document.title = step === "seed" ? "Session seeded" : step === "hold" ? "Owner state unchanged"
                : step === "retained" ? "Guest state retained" : "Shared within session";
        } catch (e) { document.title = "Failure " + e.message; }
        </script>"""
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(page)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(page)

    def log_message(self, *_):
        pass


def run(binary):
    with tempfile.TemporaryDirectory(prefix="epoch-temp-") as root, ThreadingHTTPServer(("127.0.0.1", 0), Fixture) as server:
        server.requests = []
        server.waiting, server.release = threading.Event(), threading.Event()
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen", EPOCH_TEMPORARY_PORT=str(server.server_port), TMPDIR=root + "/")
        for key in ["XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"]:
            env[key] = root
        def start(phase):
            return subprocess.Popen([binary], cwd=root, env=dict(env, EPOCH_TEMPORARY_PHASE=phase))
        def finish(process, timeout):
            try:
                status = process.wait(timeout=timeout)
            except subprocess.TimeoutExpired:
                process.terminate()
                process.wait(timeout=8)
                raise
            if status != 0:
                raise subprocess.CalledProcessError(status, process.args)
        # StandardPaths::tempfile_directory() is /tmp on Unix. Only observe
        # profile directory names that appear during this test, never contents.
        prior = set(Path("/tmp").glob("ladybird-profile-*"))
        def roots():
            return set(Path("/tmp").glob("ladybird-profile-*")) - prior
        def cleaned(expected):
            deadline = time.monotonic() + 5
            while roots() != expected and time.monotonic() < deadline:
                time.sleep(.05)
            if roots() != expected:
                raise AssertionError("A browser left its disposable profile behind")
        owner = start("owner")
        try:
            while not server.waiting.wait(.2):
                if owner.poll() is not None:
                    finish(owner, 1)
                    raise AssertionError("Owner quit too early")
            original = roots()
            if len(original) != 1:
                raise AssertionError("Could not locate isolated profile directory")
            for phase in ["guest", "again"]:
                finish(start(phase), 30)
                cleaned(original)
        finally:
            server.release.set()
            try:
                finish(owner, 20)
            finally:
                server.shutdown()
                thread.join()
        cleaned(set())
        expected = [("/seed/owner", None), ("/check/owner", "window=owner"), ("/hold/owner", "window=owner")]
        expected += [("/seed/guest", None), ("/check/guest", "window=guest"), ("/retained/guest", "window=guest")] * 2
        if server.requests != expected:
            raise AssertionError(f"Unexpected requests {server.requests}")
        print("Three isolated profiles, nine local requests, no cookies crossed sessions and all temporary roots were removed.", flush=True)


if __name__ == "__main__":
    run(str(Path(sys.argv[1]).resolve()))
