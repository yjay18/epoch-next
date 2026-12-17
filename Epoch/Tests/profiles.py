#!/usr/bin/env python3
# Copyright (c) 2026-present, the Epoch Next developers.
#
# SPDX-License-Identifier: BSD-2-Clause

"""Run two named Ladybird profiles side by side, then restart both from a clean process."""

from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading
import time


class Site(BaseHTTPRequestHandler):
    def do_GET(self):
        if not re.fullmatch(r"/(seed|check|reopen)/(work|personal)", self.path):
            self.send_error(404)
            return
        self.server.requests.append((self.path, self.headers.get("Cookie")))
        body = b"""<!doctype html><meta charset=utf-8><title>Checking</title><link rel=icon href=data:,>
        <script>
        try {
            const [, step, id] = location.pathname.split("/");
            const expected = "identity=" + id;
            if (step === "seed") {
                if (document.cookie || localStorage.getItem("desk")) throw Error("not empty");
                document.cookie = expected + "; path=/; SameSite=Lax; Max-Age=7200";
                localStorage.setItem("desk", id);
            }
            if (document.cookie !== expected) throw Error("cookie " + document.cookie);
            if (localStorage.getItem("desk") !== id) throw Error("storage " + localStorage.getItem("desk"));
            document.title = step + " " + id;
        } catch (e) { document.title = "Failure " + e.message; }
        </script>"""
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_):
        pass


def run(binary):
    with tempfile.TemporaryDirectory(prefix="epoch-identities-") as directory, ThreadingHTTPServer(("127.0.0.1", 0), Site) as server:
        root = Path(directory).resolve()
        server.requests = []
        server_thread = threading.Thread(target=server.serve_forever, daemon=True)
        server_thread.start()
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen", EPOCH_PROFILES_PORT=str(server.server_port), TMPDIR=str(root) + "/")
        for key, name in (("XDG_DATA_HOME", "data"), ("XDG_RUNTIME_DIR", "run"), ("XDG_CONFIG_HOME", "config"), ("XDG_CACHE_HOME", "cache")):
            (root / name).mkdir(mode=0o700)
            env[key] = str(root / name)
        def launch(phase):
            return subprocess.Popen([binary], cwd=root, env=dict(env, EPOCH_PROFILES_PHASE=phase))
        def finish(process, timeout=24):
            try:
                status = process.wait(timeout=timeout)
            except subprocess.TimeoutExpired:
                process.terminate()
                process.wait(timeout=10)
                raise
            if status != 0:
                raise subprocess.CalledProcessError(status, process.args)
        personal = launch("personal")
        try:
            until = time.monotonic() + 28
            while not (root / "personal-ready").is_file():
                if personal.poll() is not None or time.monotonic() > until:
                    raise AssertionError("Could not start the first profile")
                time.sleep(.04)
            registry = root / "data" / "EpochNext" / "epoch-profiles.json"
            state = json.loads(registry.read_text())
            work = state["items"][1]["id"]
            assert re.fullmatch("p-[0-9a-f]{32}", work) and state["startup"] == work
            assert state["items"][1]["name"] == "Field Lab"
            assert "identity=" not in registry.read_text() and "127.0.0.1" not in registry.read_text()
            env["EPOCH_PROFILES_WORK"] = work
            finish(launch("work"))
            finish(launch("focus"))
        finally:
            (root / "release").touch()
            finish(personal)
        finish(launch("reopen-work"))
        finish(launch("reopen-personal"))
        # An explicit URL must not be sent to a different profile by the launch preference.
        finish(launch("external-link"))
        server.shutdown()
        server_thread.join()
        expected = [("/seed/personal", None), ("/seed/work", None), ("/check/work", "identity=work"),
                    ("/check/personal", "identity=personal"), ("/reopen/work", "identity=work"),
                    ("/reopen/personal", "identity=personal"), ("/reopen/personal", "identity=personal")]
        if server.requests != expected:
            raise AssertionError(f"Unexpected traffic {server.requests}")
        print("Isolated named profiles, two concurrent Hubs, empty focus handover, separate cookies and localStorage after restart, explicit URL kept its original route.", flush=True)


if __name__ == "__main__":
    run(str(Path(sys.argv[1]).resolve()))
