#!/usr/bin/env python3
"""Interoperability of Std.Net.Http.H2's own HTTP/2 client and server (interop/h2-server.nra, interop/h2-client.nra).

- Our server against the nghttp2 test client (tests/server/http2_test_client.cpp): a fetch, a POST body across the
  stream windows, 20 interleaved streams, more streams than the server allows at once, a reset stream followed by
  another request, and a header list over the 16 KiB limit (431).
- Our client against neura-server-host --h2c, whose HTTP/2 side is nghttp2.
- Our client against our server, over h2c and over TLS with ALPN h2, the TLS server handing each connection to a task
  that runs its handshake.
- curl against our server, h2c with prior knowledge and TLS, when curl is installed with HTTP/2; skipped otherwise.
- A recorded run of our client replays identically with no capability.
- gRPC over TLS with ALPN h2: `Grpc.connect_with` against `Grpc.serve_tls_on` (interop/grpc-tls.nra).
"""

import argparse
import json
import pathlib
import shutil
import subprocess
import tempfile


def run(command, timeout=60, stdin=None):
    result = subprocess.run(command, capture_output=True, timeout=timeout, input=stdin)
    if result.returncode != 0:
        raise AssertionError(f"{command[0]} exited with {result.returncode}: {result.stdout!r} {result.stderr!r}")
    return result.stdout


class Server:
    """A Neura or host server process that prints its address on its first line."""

    def __init__(self, command):
        self.process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.address = self.process.stdout.readline().strip()
        if ":" not in self.address:
            self.process.kill()
            raise AssertionError(f"no address from {command}: {self.address!r} {self.process.stderr.read()}")
        self.port = int(self.address.rsplit(":", 1)[1])

    def __enter__(self):
        return self

    def __exit__(self, *problem):
        self.process.kill()
        self.process.wait(timeout=10)


def nghttp2_against_our_server(args, image):
    with Server([args.neura, "run", str(image), "--", "h2c"]) as server:
        def scenario(name, *options, body=None):
            command = [args.http2_client, "--port", str(server.port), "--scenario", name, *map(str, options)]
            if body is not None:
                command += ["--body-stdin", "1"]
            return json.loads(run(command, stdin=body))

        fetched = scenario("fetch", "--method", "GET", "--path", "/hello")["streams"][0]
        assert fetched["status"] == 200 and fetched["body"] == "hello", fetched
        assert fetched["headers"].get("content-type") == "text/plain", fetched
        print("PASS nghttp2 client: GET")
        posted = scenario("fetch", "--method", "POST", "--path", "/echo", body=b"z" * 150000)["streams"][0]
        assert posted["status"] == 200 and posted["bytes"] == 150000, {k: posted[k] for k in ("status", "bytes")}
        assert posted["headers"].get("x-body-length") == "150000", posted["headers"]
        print("PASS nghttp2 client: POST of 150,000 octets")
        interleaved = scenario("interleave", "--count", 20, "--path", "/big?40000")["streams"]
        assert len(interleaved) == 20 and all(s["status"] == 200 and s["bytes"] == 40000 for s in interleaved), \
            [(s["status"], s["bytes"]) for s in interleaved]
        print("PASS nghttp2 client: 20 interleaved streams")
        many = scenario("streams", "--count", 150, "--path", "/hello")
        served = [s for s in many["streams"] if s["status"] == 200]
        refused = [s for s in many["streams"] if s["status"] == 0 and s["error"] == 7]
        assert len(served) >= 100 and len(served) + len(refused) == 150, (len(served), len(refused))
        print(f"PASS nghttp2 client: 150 streams at once, {len(served)} served, {len(refused)} refused")
        reset = scenario("reset", "--path", "/big?1000000", "--after-ms", 50)["streams"]
        assert reset[-1]["status"] == 200 and reset[-1]["body"] == "hello", reset[-1]
        print("PASS nghttp2 client: a reset stream, then another request")
        big = scenario("headers", "--path", "/hello", "--header-bytes", 20000)["streams"][0]
        assert big["status"] == 431, big
        print("PASS nghttp2 client: a header list over the limit is answered 431")


def our_client_against_server_host(args, root):
    image = root / "test-server.nvr"
    run([args.neura, "build", str(pathlib.Path(args.source) / "tests/server/fixtures/test-server.nra"), "-o",
         str(image)])
    host = subprocess.Popen([args.host, "--listen", "127.0.0.1:0", "--h2c", str(image)], stdout=subprocess.PIPE,
                            stderr=subprocess.DEVNULL, text=True)
    try:
        port = None
        while True:
            line = host.stdout.readline()
            if not line:
                break
            if "listening on " in line:
                port = int(line.strip().split("listening on ")[1].rsplit(":", 1)[1])
            if line.strip().endswith("ready"):
                break
        assert port, "neura-server-host did not report its port"
        output = run([args.neura, "run", str(root / "client.nvr"), "--", "h2c", str(port)]).decode()
        lines = output.splitlines()
        assert lines[0] == "hello 200 16 - h", lines
        assert lines[1] == "echo 201 100000 100000 y", lines
        assert lines[2] == "big 200 300000 - x", lines
        print("PASS our client against neura-server-host --h2c (nghttp2)")
    finally:
        host.kill()
        host.wait(timeout=10)


def our_client_against_our_server(args, server_image, mode_args, client_args, label):
    with Server([args.neura, "run", str(server_image), "--", *mode_args]) as server:
        output = run([args.neura, "run", str(client_args[0]), "--", *[a.replace("ADDRESS", server.address)
                                                                      for a in client_args[1:]]]).decode()
        lines = output.splitlines()
        assert lines == ["hello 200 5 - h", "echo 200 100000 100000 y", "big 200 300000 - x"], lines
        print(f"PASS our client against our server over {label}")


def write_out(text):
    """A -w argument no shell or C runtime rewrites: @file holding the format (a Cygwin curl brace-expands
    "%{http_version}" when it rebuilds its arguments on Windows)."""
    path = pathlib.Path(tempfile.mkdtemp(prefix="curl-format-")) / "format"
    path.write_bytes(text.encode())
    return "@" + path.as_posix()


def curl_against_our_server(args, server_image, certificate, key):
    curl = shutil.which("curl")
    features = run([curl, "--version"]).decode() if curl else ""
    if not curl or "HTTP2" not in features:
        print("SKIP curl: not installed with HTTP/2")
        return
    with Server([args.neura, "run", str(server_image), "--", "h2c"]) as server:
        got = run([curl, "-s", "--http2-prior-knowledge", "-w", write_out(" %{http_version}"),
                   f"http://{server.address}/hello"])
        assert got == b"hello 2", got
        echoed = run([curl, "-s", "--http2-prior-knowledge", "--data-binary", "@-", f"http://{server.address}/echo"],
                     stdin=b"q" * 70000)
        assert echoed == b"q" * 70000, len(echoed)
        print("PASS curl h2c against our server")
    with Server([args.neura, "run", str(server_image), "--", "tls", str(certificate), str(key)]) as server:
        got = run([curl, "-s", "--http2", "--cacert", str(certificate), "-w", write_out(" %{http_version}"),
                   "--connect-to", f"localhost:{server.port}:{server.address}", f"https://localhost:{server.port}/hello"])
        if got == b"hello 2":
            print("PASS curl over TLS with ALPN h2 against our server")
        else:
            raise AssertionError(got)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--neura", required=True)
    parser.add_argument("--source", required=True)
    parser.add_argument("--openssl", required=True)
    parser.add_argument("--http2-client", required=True)
    parser.add_argument("--host", required=True)
    args = parser.parse_args()
    here = pathlib.Path(__file__).with_name("interop")
    with tempfile.TemporaryDirectory(prefix="neura-h2-interop-") as name:
        root = pathlib.Path(name)
        server_image = root / "server.nvr"
        run([args.neura, "build", str(here / "h2-server.nra"), "-o", str(server_image)])
        run([args.neura, "build", str(here / "h2-client.nra"), "-o", str(root / "client.nvr")])
        certificate, key = root / "certificate.pem", root / "key.pem"
        run([args.openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2", "-subj", "/CN=localhost",
             "-addext", "subjectAltName=DNS:localhost,IP:127.0.0.1", "-keyout", str(key), "-out", str(certificate)])
        nghttp2_against_our_server(args, server_image)
        our_client_against_server_host(args, root)
        with Server([args.neura, "run", str(server_image), "--", "h2c"]) as server:
            lines = run([args.neura, "run", str(root / "client.nvr"), "--", "h2c", str(server.port)]).decode()
            assert lines.splitlines() == ["hello 200 5 - h", "echo 200 100000 100000 y", "big 200 300000 - x"], lines
            print("PASS our client against our server over h2c")
            # The client's run replays from its trace with no capability and no server.
            trace = root / "client.trace"
            recorded = run([args.neura, "run", "--record", str(trace), str(root / "client.nvr"), "--", "h2c",
                            str(server.port)])
        replayed = run([args.neura, "run", "--deny-all", "--replay", str(trace), str(root / "client.nvr"), "--", "h2c",
                        str(server.port)])
        assert replayed == recorded, (recorded, replayed)
        print("PASS our client's run replays from its trace")
        our_client_against_our_server(args, server_image, ["tls", str(certificate), str(key)],
                                      [root / "client.nvr", "tls", "ADDRESS", str(certificate)], "TLS")
        curl_against_our_server(args, server_image, certificate, key)
        grpc_image = root / "grpc-tls.nvr"
        run([args.neura, "build", str(here / "grpc-tls.nra"), "-o", str(grpc_image)])
        with Server([args.neura, "run", str(grpc_image), "--", "server", str(certificate), str(key)]) as server:
            reply = run([args.neura, "run", str(grpc_image), "--", "client", server.address, str(certificate)]).decode()
            assert reply.strip() == "OVER TLS", reply
            server.process.wait(timeout=20)
            assert server.process.returncode == 0, server.process.returncode
            print("PASS gRPC over TLS: Grpc.connect_with against Grpc.serve_tls_on")


if __name__ == "__main__":
    main()
