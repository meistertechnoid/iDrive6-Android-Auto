#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Exercise the MapViewer KML client with an HBTD protocol fixture."""
import binascii
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile


PID = 412
DIAGNOSIS = "MapViewer_Debug_performDiagnosis"
CENTER = "MapViewer_request_MapView_setLookAtPosition"
KML = b'<?xml version="1.0"?><kml><Document><name>Synthetic</name></Document></kml>\n'


def frame(kind, sub, body):
    payload = struct.pack("<BBH", kind, sub, len(body)) + body
    return b"\x80" + struct.pack(">H", len(payload)) + payload + struct.pack(">H", binascii.crc_hqx(payload, 0xffff))


def message(stream):
    header = stream.read(3)
    assert len(header) == 3 and header[0] == 0x80
    length = struct.unpack_from(">H", header, 1)[0]
    payload = stream.read(length)
    assert stream.read(2) == struct.pack(">H", binascii.crc_hqx(payload, 0xffff))
    kind, sub, body_length = struct.unpack_from("<BBH", payload)
    assert body_length == length - 4
    return kind, sub, payload[4:]


def description(index, callback, params):
    body = struct.pack("<IHBBH", PID, index, len(params), 0, 0)
    output = frame(26, 0, body + callback.encode().ljust(40, b"\0") + b"\0fixture\0")
    for name, kind in params:
        output += frame(27, kind, struct.pack("<IH", PID, index) + name.encode() + b"\0")
    return output


def take_invocation(stream, index, expected):
    kind, sub, body = message(stream)
    pid, actual, tx, selector, count, slots = struct.unpack("<IHHIHB", body)
    assert (kind, sub, pid, actual, selector, count, slots) == (29, 0, PID, index, 0, len(expected), len(expected))
    for slot, data in enumerate(expected):
        assert message(stream) == (31, slot, struct.pack("<HH", 0, tx) + data)
    return frame(30, 0, struct.pack("<IIHHi", PID, index, tx, 0, 0))


def exercise(binary, mode):
    with tempfile.TemporaryDirectory() as temp, socket.socket() as listener:
        root = Path(temp)
        stale = root / "mapDiag-old" / "existing.kml"
        stale.parent.mkdir()
        stale.write_bytes(KML.replace(b"Synthetic", b"Previous"))
        fresh = root / "mapDiag-new" / "selected.kml"
        output = root / "out.kml"
        listener.bind(("127.0.0.1", 0))
        listener.listen()
        listener.settimeout(4)
        env = dict(os.environ, NBT_6WB_HBTD_PID=str(PID), NBT_6WB_HBTD_PORT=str(listener.getsockname()[1]),
                   NBT_6WB_HBTD_DUMP_DIR=temp, NBT_6WB_HBTD_KML_BASENAME="",
                   NBT_6WB_HBTD_VIEW="TrackView", NBT_6WB_HBTD_UNITS_PER_DEGREE="1000",
                   NBT_6WB_HBTD_SCALE="250", NBT_6WB_HBTD_VIEW_RADIUS_M="200")
        params = [("sViewId", 2), ("iLongitude", 1), ("iLatitude", 1), ("fAltitude", 2),
                  ("fHeading", 2), ("fTilt", 2), ("fScale", 2)]
        args = ["48.1", "11.5", "190", str(output)] if mode == "center" else ["--dump", str(output)]
        if mode == "drive":
            env["NBT_6WB_HBTD_VIEW"] = ""
            args = ["--drive", "48.1", "11.5", "190", str(output)]
        with subprocess.Popen([binary] + args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as child:
            try:
                client, _ = listener.accept()
                with client, client.makefile("rb") as stream:
                    client.settimeout(4)
                    assert message(stream) == (0, 0, b"\x01")
                    kind, sub, cookie = message(stream)
                    assert (kind, sub) == (3, 0)
                    pong = frame(3, 1, cookie)
                    client.sendall(pong[:3])
                    client.sendall(pong[3:])
                    assert message(stream) == (19, 8, b"\0" * 4)
                    client.sendall(description(7, DIAGNOSIS, [("sOverrideFunctionList", 2)]))
                    if mode == "center":
                        client.sendall(description(8, CENTER, params))
                        coordinates = [b"TrackView\0", struct.pack("<i", 11500), struct.pack("<i", 48100)]
                        client.sendall(take_invocation(stream, 8, coordinates + [b"0\0"] * 3 + [b"250\0"]))
                    result = take_invocation(stream, 7, [b"kml\0"])
                    fresh.parent.mkdir()
                    fresh.write_bytes(KML if mode != "partial" else KML[:-7])
                    if mode == "drive":
                        (fresh.parent / "second.kml").write_bytes(KML.replace(b"Synthetic", b"Second view"))
                    client.sendall(result)
                    log, _ = child.communicate(timeout=6)
            finally:
                if child.poll() is None:
                    child.kill()
                    child.wait()
        assert stale.is_file()
        if mode == "partial":
            assert child.returncode != 0 and not output.exists(), log
        elif mode == "drive":
            assert child.returncode == 0, log
            captured = {output.read_bytes(), (root / "out.1.kml").read_bytes()}
            assert captured == {KML, KML.replace(b"Synthetic", b"Second view")}
            assert b"using existing map views" in log
        else:
            assert child.returncode == 0 and output.read_bytes() == KML, log
        print(log.decode().strip())


if __name__ == "__main__":
    for scenario in ("dump", "center", "drive", "partial"):
        exercise(sys.argv[1], scenario)
    print("test_6wb_hbtd OK")
