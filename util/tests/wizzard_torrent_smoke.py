"""Smoke-test the generic wizard torrent API with private, loopback-only data."""
import hashlib
import http.server
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading
from urllib.parse import urlsplit

PAYLOADS = {
    "selected.zip": hashlib.shake_128(b"selected").digest(64 * 1024),
    "not-selected.zip": hashlib.shake_128(b"not selected").digest(64 * 1024),
}
PIECE = 16 * 1024


def bencode(value):
    if isinstance(value, int):
        return f"i{value}e".encode()
    if isinstance(value, bytes):
        return str(len(value)).encode() + b":" + value
    if isinstance(value, list):
        return b"l" + b"".join(map(bencode, value)) + b"e"
    return b"d" + b"".join(bencode(k) + bencode(value[k]) for k in sorted(value)) + b"e"


class Seed(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        path = urlsplit(self.path).path
        payload = self.server.torrent if path == "/test.torrent" else PAYLOADS.get(path.removeprefix("/fixture/"))
        if payload is None:
            return self.send_error(404)
        start, end = 0, len(payload) - 1
        requested = self.headers.get("Range")
        if requested:
            match = re.fullmatch(r"bytes=(\d+)-(\d*)", requested)
            if not match:
                return self.send_error(416)
            start = int(match[1])
            end = min(end, int(match[2])) if match[2] else end
            if start > end:
                return self.send_error(416)
        self.send_response(206 if requested else 200)
        if requested:
            self.send_header("Content-Range", f"bytes {start}-{end}/{len(payload)}")
        self.send_header("Content-Length", str(end - start + 1))
        self.end_headers()
        try:
            self.wfile.write(payload[start:end + 1])
        except (BrokenPipeError, ConnectionResetError):
            pass

    def log_message(self, *_):
        pass


WIZARD = r'''
local api = fe.wizzard.torrent
local work = { request = api.fetch("METADATA"), job = null, done = false }

function wizzard_tick(ms)
{
    if (work.done) return
    if (work.request != null)
    {
        local response = api.fetch_status(work.request)
        if (response.state == "loading") return
        if (response.state != "ready") throw response.error
        api.fetch_close(work.request)
        work.request = null
        work.job = api.start(response.bytes, ["fixture/selected.zip"], "HASH")
    }
    local status = api.status(work.job)
    if (status.state == "error") throw status.error
    if (status.state != "ready") return
    if (status.files.len() != 1 || status.received_bytes != status.wanted_bytes ||
        status.files[0].received != 65536)
        throw "Unexpected selective download progress"
    api.publish(work.job, "fixture/selected.zip", "torrent-fixture", "[Test]/Selected", ".zip")
    local protected = false
    try { api.publish(work.job, "fixture/selected.zip", "torrent-fixture", "[Test]/Existing", ".zip") }
    catch (err) { protected = true }
    if (!protected || !api.rom_exists("torrent-fixture", "[Test]/Selected"))
        throw "Unexpected ROM publication"
    api.close(work.job)
    work.done = true
    fe.log("WIZZARD_TORRENT_SMOKE_PASS")
}
'''


def main(exe):
    with tempfile.TemporaryDirectory(prefix="am-wizzard-") as tmp, \
            http.server.ThreadingHTTPServer(("127.0.0.1", 0), Seed) as server:
        work = Path(tmp)
        profile = work / "profile"
        config = profile / "user" / "config"
        config.mkdir(parents=True)
        (config / "attract.cfg").write_text("# Generated smoke-test profile\n")
        roms = work / "roms"
        (roms / "[Test]").mkdir(parents=True)
        existing = roms / "[Test]" / "Existing.zip"
        existing.write_bytes(b"do not replace")
        base = f"http://127.0.0.1:{server.server_port}/"
        payload = b"".join(PAYLOADS.values())
        info = {
            b"name": b"fixture",
            b"private": 1,
            b"piece length": PIECE,
            b"pieces": b"".join(hashlib.sha1(payload[i:i + PIECE]).digest() for i in range(0, len(payload), PIECE)),
            b"files": [{b"path": [name.encode()], b"length": len(data)} for name, data in PAYLOADS.items()],
        }
        server.torrent = bencode({b"info": info, b"url-list": base.encode()})
        wizard = work / "Smoke.nut"
        wizard.write_text(WIZARD.replace("METADATA", base + "test.torrent").replace(
            "HASH", hashlib.sha1(bencode(info)).hexdigest()))
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            result = subprocess.run([str(exe.resolve()), str(profile), str(roms), str(wizard)],
                                    capture_output=True, text=True, timeout=30)
        finally:
            server.shutdown()
        print(result.stdout, end="")
        print(result.stderr, end="", file=sys.stderr)
        if result.returncode != 0 or "WIZZARD_TORRENT_SMOKE_PASS" not in result.stdout:
            raise RuntimeError(f"Wizard transfer did not complete (exit {result.returncode})")
        if (roms / "[Test]" / "Selected.zip").read_bytes() != PAYLOADS["selected.zip"]:
            raise RuntimeError("Installed bytes do not match the selected payload")
        if existing.read_bytes() != b"do not replace" or len(list(roms.rglob("*.zip"))) != 2:
            raise RuntimeError("Unexpected files changed")


if __name__ == "__main__":
    main(Path(sys.argv[1]))
