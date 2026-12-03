#!/usr/bin/env python3
"""DNS over QUIC on the loopback interface: Std.Net.Dns.DoqTransport on the
general QUIC provider, against doq/responder.nra, compared with
images/old-client.nvr, which is doq/client.nra built before the move and
calls the service neura.net.quic.dns_exchange.

1. For every responder mode, and for a name or a trust store the client
   rejects, the old image and the new client send the same bytes, which the
   responder prints (the RFC 8484 example query with ID 0 behind its length),
   and report the same reply or an error of the same kind, the kind CASES
   lists. Where the server closes the connection, the new message carries the
   QUIC error's code.
2. An explicit CA bundle verifies with the file capability, and without it, or
   without the network capability, both report CapabilityDenied. Both report
   NotFound for a CA bundle that does not exist, PermissionDenied for one that
   is not PEM, TimedOut when nothing listens on the port (the old exchange
   after its 5 s, the new handshake after its 2 s), and ConnectionReset for a
   server that offers only ALPN "h3".
3. The old image's exchange is one dns_exchange request; the new client's is
   QUIC requests (connect, open_stream, stream_write with FIN, stream_read
   version 2, close) and no dns_exchange.
4. A query in a task lets the main task run while it waits: the main task's
   console line is requested before the query's open_stream, that is while
   its connect is pending (doq/tasks.nra). Cancelling the scope ends the
   query with Cancelled: at once, which reaches the connect, and half a
   second later, which reaches the reply's read, answered with error 15 by a
   silent server and with the bytes it read, ending 5 and code 15, by one
   that sent its reply without the FIN. All recorded and replayed.
5. The valid and truncated exchanges and both task programs in tiers 0, 1, 2,
   2 with the JIT and NEURA_TIER3=off with the JIT, each recorded and replayed
   with every capability denied in the same setting, and the valid exchange
   under the shadow oracle (NEURA_TIER_CHECK=2).

Windows: skipped until a Windows job compiles the general QUIC provider with
OpenSSL's QUIC stack, which this test needs on the client side.
"""

import argparse
import os
import pathlib
import re
import socket
import subprocess
import sys
import tempfile

QUERY_HEX = "002100000100000100000000000003777777076578616d706c6503636f6d0000010001"
REPLY = "reply id 4660, response true, questions 1, answers 0, rcode 0"

# Responder mode, server name, trust ("good" or "bad" SSL_CERT_FILE), what the
# client reports (a reply line or an error kind), and whether the responder
# receives the query.
CASES = (
    ("valid", "localhost", "good", REPLY, True),
    ("truncated", "localhost", "good", "UnexpectedEnd", True),
    ("close", "localhost", "good", "ConnectionReset", True),
    ("silent", "localhost", "good", "TimedOut", True),
    ("nofin", "localhost", "good", "TimedOut", True),
    ("extra", "localhost", "good", "InvalidInput", True),
    ("badid", "localhost", "good", "InvalidInput", True),
    ("noqr", "localhost", "good", "InvalidInput", True),
    ("short", "localhost", "good", "InvalidInput", True),
    ("valid", "somewhere.invalid", "good", "PermissionDenied", False),
    ("valid", "localhost", "bad", "PermissionDenied", False),
)

TIERS = (
    ("tier 0", ["--tier=0"], {}),
    ("tier 1", ["--tier=1"], {}),
    ("tier 2", ["--tier=2", "--jit=off"], {}),
    ("tier 2 with the JIT", ["--tier=2", "--jit=on"], {}),
    ("NEURA_TIER3=off, tier 2 with the JIT", ["--tier=2", "--jit=on"], {"NEURA_TIER3": "off"}),
)


def run(command, environment=None, expect=0):
    result = subprocess.run(command, text=True, capture_output=True, timeout=120,
                            env={**os.environ, **(environment or {})})
    assert result.returncode == expect, (command, result.returncode, result.stdout, result.stderr)
    return result


class Responder:
    def __init__(self, neura, image, cert, key, mode, alpn="doq"):
        self.process = subprocess.Popen([str(neura), "run", "--allow-net", "--allow-fs", str(image), "--",
                                         str(cert), str(key), mode, alpn], stdout=subprocess.PIPE,
                                        stderr=subprocess.PIPE, text=True)
        line = self.process.stdout.readline()
        found = re.fullmatch(r"PORT (\d+)\n", line)
        assert found, line
        self.port = found.group(1)

    def finish(self):
        """What the responder received: the hex of the query, or None. The
        responder is ended once the client has: it has printed what it read."""
        try:
            out, _ = self.process.communicate(timeout=1)
        except subprocess.TimeoutExpired:
            self.process.kill()
            out, _ = self.process.communicate()
        found = re.search(r"^server received ([0-9a-f]*)$", out, re.MULTILINE)
        return found.group(1) if found else None


def outcome(stdout):
    """The reply line, or the error's kind and message."""
    line = stdout.strip()
    if line.startswith("reply "):
        return line, ""
    found = re.fullmatch(r"error (\w+): (.*)", line)
    assert found, line
    return found.group(1), found.group(2)


def exchange(neura, image, responder_image, cert, key, trust, mode, name, record=None, options=()):
    responder = Responder(neura, responder_image, cert, key, mode)
    command = [str(neura), "run", "--allow-net", *options]
    if record:
        command += ["--record", str(record)]
    result = run(command + [str(image), "--", responder.port, name], {"SSL_CERT_FILE": str(trust)})
    return outcome(result.stdout), responder.finish(), responder.port


def requests(trace):
    return [line.split()[1] + " " + line.split()[2] for line in trace.read_text().splitlines()
            if line.startswith("request ") and not line.startswith("request neura.console.")]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--neura", type=pathlib.Path, required=True)
    parser.add_argument("--openssl", type=pathlib.Path, required=True)
    args = parser.parse_args()
    if os.name == "nt":
        print("SKIP: no Windows job compiles the general QUIC provider with OpenSSL's QUIC stack yet")
        return 77
    assert re.match(r"OpenSSL 4\.1\.0\b", run([str(args.openssl), "version"]).stdout), "requires pinned OpenSSL 4.1.0"
    here = pathlib.Path(__file__).parent
    old = here.parent / "images" / "old-client.nvr"
    with tempfile.TemporaryDirectory(prefix="neura-doq-loopback-") as directory:
        root = pathlib.Path(directory)
        cert, key = root / "server.pem", root / "server.key"
        other_cert, other_key = root / "other.pem", root / "other.key"
        for certificate, private in ((cert, key), (other_cert, other_key)):
            run([str(args.openssl), "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes",
                 "-days", "2", "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost",
                 "-keyout", str(private), "-out", str(certificate)])
        responder, new, tasks = root / "responder.nvr", root / "client.nvr", root / "tasks.nvr"
        for source, image in (("responder.nra", responder), ("client.nra", new), ("tasks.nra", tasks)):
            run([str(args.neura), "build", str(here / source), "-o", str(image)])
        trusts = {"good": cert, "bad": other_cert}

        # 1. Old and new against every responder mode.
        for mode, name, trust, expected, receives in CASES:
            seen = {}
            for label, image in (("old", old), ("new", new)):
                (kind, message), received, _ = exchange(args.neura, image, responder, cert, key, trusts[trust],
                                                        mode, name)
                assert kind == expected, (mode, name, trust, label, kind, message)
                assert received == (QUERY_HEX if receives else None), (mode, label, received)
                seen[label] = message
            if mode == "close":
                assert "application error 5" in seen["new"], seen
            print(f"  {mode}, {name}, {trust} trust: old and new both {expected}; new says: {seen['new']}",
                  flush=True)
        print("PASS old and new send the same bytes and report the same outcome in every case", flush=True)

        # 2. An explicit CA bundle, and the capabilities.
        for label, image in (("old", old), ("new", new)):
            responder_process = Responder(args.neura, responder, cert, key, "valid")
            result = run([str(args.neura), "run", "--allow-net", "--allow-fs", str(image), "--",
                          responder_process.port, "localhost", str(cert)], {"SSL_CERT_FILE": str(other_cert)})
            assert outcome(result.stdout) == (REPLY, ""), (label, result.stdout)
            assert responder_process.finish() == QUERY_HEX, label
            # neura run grants files and the network unless --deny-all takes them away.
            for options in (["--deny-all", "--allow-net"], ["--deny-all", "--allow-fs"]):
                denied = run([str(args.neura), "run", *options, str(image), "--", "853", "localhost", str(cert)])
                assert outcome(denied.stdout)[0] == "CapabilityDenied", (label, options, denied.stdout)
        print("PASS an explicit CA bundle verifies with the file capability; without it or the network, "
              "CapabilityDenied", flush=True)

        # Failures at or before the handshake.
        closed = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        closed.bind(("127.0.0.1", 0))
        closed_port = str(closed.getsockname()[1])
        closed.close()
        not_pem = root / "not-pem.pem"
        not_pem.write_text("not a certificate\n")
        for label, image in (("old", old), ("new", new)):
            kinds = []
            for extra in ([], [str(root / "missing.pem")], [str(not_pem)]):
                result = run([str(args.neura), "run", "--allow-net", "--allow-fs", str(image), "--", closed_port,
                              "localhost", *extra], {"SSL_CERT_FILE": str(cert)})
                kinds.append(outcome(result.stdout)[0])
            assert kinds == ["TimedOut", "NotFound", "PermissionDenied"], (label, kinds)
            other = Responder(args.neura, responder, cert, key, "valid", "h3")
            result = run([str(args.neura), "run", "--allow-net", str(image), "--", other.port, "localhost"],
                         {"SSL_CERT_FILE": str(cert)})
            assert outcome(result.stdout)[0] == "ConnectionReset", (label, result.stdout)
            assert other.finish() is None, label
        print("PASS a closed port, a missing or unreadable CA bundle and a server without doq keep their kinds",
              flush=True)

        # 3. The requests each image makes.
        old_trace, new_trace = root / "old.trace", root / "new.trace"
        exchange(args.neura, old, responder, cert, key, cert, "valid", "localhost", old_trace)
        exchange(args.neura, new, responder, cert, key, cert, "valid", "localhost", new_trace)
        assert requests(old_trace) == ["neura.net.quic.dns_exchange 2"], requests(old_trace)
        assert requests(new_trace) == ["neura.net.quic.connect 1", "neura.net.quic.open_stream 1",
                                       "neura.net.quic.stream_write 1", "neura.net.quic.stream_read 2",
                                       "neura.net.quic.close 1"], requests(new_trace)
        print("PASS the old image makes one dns_exchange request, the new client QUIC requests", flush=True)

        # 4 and 5. Tasks and every tier setting, recorded and replayed.
        for label, options, environment in TIERS:
            for mode, expected in (("valid", REPLY), ("truncated", "UnexpectedEnd")):
                trace = root / f"tier-{mode}.trace"
                responder_process = Responder(args.neura, responder, cert, key, mode)
                live = run([str(args.neura), "run", "--allow-net", *options, "--record", str(trace), str(new), "--",
                            responder_process.port, "localhost"], {**environment, "SSL_CERT_FILE": str(cert)})
                assert responder_process.finish() == QUERY_HEX, (label, mode)
                assert outcome(live.stdout)[0] == expected, (label, mode, live.stdout)
                replayed = run([str(args.neura), "run", "--deny-all", *options, "--replay", str(trace), str(new),
                                "--", responder_process.port, "localhost"], environment)
                assert replayed.stdout == live.stdout, (label, mode, live.stdout, replayed.stdout)
            for variant, mode in (("plain", "valid"), ("cancel", "silent"), ("late", "silent"), ("late", "nofin")):
                trace = root / f"tier-tasks-{variant}-{mode}.trace"
                responder_process = Responder(args.neura, responder, cert, key, mode)
                live = run([str(args.neura), "run", "--allow-net", *options, "--record", str(trace), str(tasks),
                            "--", responder_process.port, "localhost", variant],
                           {**environment, "SSL_CERT_FILE": str(cert)})
                responder_process.finish()
                lines = live.stdout.splitlines()
                assert lines[0] == "main runs while the asker is asking", (label, variant, lines)
                recorded = trace.read_text().splitlines()
                if variant == "plain":
                    assert lines[-1] == "asker: reply id 4660, response true", (label, variant, lines)
                    main_line = next(i for i, line in enumerate(recorded) if "main runs while" in line)
                    opened = next(i for i, line in enumerate(recorded)
                                  if line.startswith("request neura.net.quic.open_stream "))
                    assert main_line < opened, (label, "the main task ran only after the connect")
                else:
                    assert lines[-1].startswith("asker: error Cancelled: "), (label, variant, lines)
                    assert any(line.endswith(" cancelled") for line in recorded if line.startswith("deliver ")), label
                if variant == "late":
                    read = next(i for i, line in enumerate(recorded)
                                if line.startswith("request neura.net.quic.stream_read 2 "))
                    answer = recorded[read + 1]
                    if mode == "silent":
                        assert answer == "error 15", (label, mode, answer)
                    else:
                        assert answer.startswith("ok [") and answer.endswith(", 5, 15]"), (label, mode, answer)
                replayed = run([str(args.neura), "run", "--deny-all", *options, "--replay", str(trace), str(tasks),
                                "--", responder_process.port, "localhost", variant], environment)
                assert replayed.stdout == live.stdout, (label, variant, live.stdout, replayed.stdout)
            print(f"  {label}: valid, truncated, a query in a task, and cancels at the connect and at the reply, "
                  f"each replayed", flush=True)
        responder_process = Responder(args.neura, responder, cert, key, "valid")
        shadow = run([str(args.neura), "run", "--allow-net", str(new), "--", responder_process.port, "localhost"],
                     {"NEURA_TIER_CHECK": "2", "SSL_CERT_FILE": str(cert)})
        responder_process.finish()
        assert outcome(shadow.stdout) == (REPLY, ""), shadow.stdout
        print("PASS every tier setting with replay, tasks and cancellation, and the shadow oracle", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
