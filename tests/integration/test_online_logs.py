#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 gtty contributors
"""Integration tests: QSOs logged in gtty as LoTW, QRZ.com, Wavelog and World Radio League receive them.

tests/test_log_upload.cpp covers the uploader in src/core. This covers what the
window adds to it: the settings as they are read from a configuration file, a
QSO passed on when it is logged, and the answer noted in the logbook file.

A private gtty is started with all four logbooks set to "each QSO as it is
logged" and pointed at stand-ins the test brings itself:

    LoTW       a shell script in place of tqsl: it keeps its arguments and the
               ADIF file it was given, and ends with the status the test asks for
    QRZ.com    [qrz_logbook] url= points the upload at an HTTP server here
    Wavelog    the same server, as the site's address (the older API, with a key
               in the body)
    World Radio League
               the same server again: [wrl] url= points the upload at it

Three QSOs are then filled in over XML-RPC and logged with a macro: one that
every logbook accepts, one that every logbook refuses and one that every logbook
says it has already. Nothing is sent to the real services, and nothing should
be: a test QSO in LoTW cannot be taken out again.

Run directly, or through ctest (test name: online_logs, opt-in):

    python3 tests/integration/test_online_logs.py
    GTTY_INTEGRATION=1 ctest --test-dir build -R online_logs

Needs the gtty binary, built with libcurl, and a display (see test_not1mm.py).
"""

import http.server
import json
import os
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import threading
import unittest
import urllib.parse
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from test_not1mm import Station, find_gtty, skip_all, wait_for  # noqa: E402

QRZ_KEY = "ABCD-1234-EFGH-5678"
WAVELOG_KEY = "legacykey123"
WRL_KEY = "wrl_live_0123456789abcdef"
SERVICES = ["lotw", "qrz", "wavelog", "wrl"]     # as the logbook file names them

# What each stand-in answers, by what the test is asking of it.
QRZ_ANSWERS = {
    "accept": "RESULT=OK&LOGID=1&COUNT=1",
    "refuse": "RESULT=FAIL&REASON=Unable to add QSO to database: bad band",
    "duplicate": "RESULT=FAIL&REASON=Unable to add QSO to database: duplicate&EXTENDED=",
}
WAVELOG_ANSWERS = {
    "accept": (200, '{"status":"created","type":"adif","string":"","adif_count":1,"adif_errors":0,"messages":[""]}'),
    "refuse": (500, "<html>Internal Server Error</html>"),
    "duplicate": (200, '{"status":"abort","type":"adif","messages":["","Duplicate for DL3GHI"]}'),
}
WRL_ANSWERS = {
    "accept": (201, '{"data":{"id":"3f2b8c1e-5d4a-4f6b-9a7c-2e1d0b9a8c7f","enrichment":"pending"},'
                    '"meta":{"logbookResolution":"sole"},"error":null}'),
    "refuse": (422, '{"data":null,"meta":null,"error":{"code":"VALIDATION_ERROR",'
                    '"message":"Not a band World Radio League recognises.","field":"band"}}'),
    "duplicate": (409, '{"data":null,"meta":null,"error":{"code":"DUPLICATE_CONTACT",'
                       '"message":"This QSO is already in the operator\'s log.",'
                       '"existingContactId":"3f2b8c1e-5d4a-4f6b-9a7c-2e1d0b9a8c7f"}}'),
}
TQSL_STATUS = {"accept": 0, "refuse": 2, "duplicate": 8}   # 2: rejected by LoTW, 8: nothing new to sign

FAKE_TQSL = """#!/bin/sh
# Stands in for tqsl: keeps what it was called with and ends as the test says.
n=$(ls "{dir}"/call-*.args 2>/dev/null | wc -l | tr -d ' ')
for a; do printf '%s\\n' "$a"; done > "{dir}/call-$n.args.tmp"
for a; do last=$a; done
cp "$last" "{dir}/call-$n.adi"
mv "{dir}/call-$n.args.tmp" "{dir}/call-$n.args"
echo "the stand-in for tqsl was here"
exit "$(cat "{dir}/status")"
"""

PROFILE_EXTRA = """
[station]
call=N0CALL
grid=EN82

[macros]
label_1=LOG
text_1=<LOG>

[lotw]
upload=1
tqsl={tqsl}
station_location=Home

[qrz_logbook]
upload=1
key={qrz_key}
url=http://127.0.0.1:{port}/qrz

[wavelog]
upload=1
url=http://127.0.0.1:{port}/wl
key={wavelog_key}
station_id=7

[wrl]
upload=1
key={wrl_key}
url=http://127.0.0.1:{port}/wrl
"""


class Logbooks(http.server.ThreadingHTTPServer):
    """QRZ.com's logbook API under /qrz, World Radio League's API under /wrl and a Wavelog site under /wl."""

    def __init__(self):
        super().__init__(("127.0.0.1", 0), LogbookHandler)
        self.answer = "accept"
        self.requests = []
        threading.Thread(target=self.serve_forever, daemon=True).start()

    @property
    def port(self):
        return self.server_address[1]


class LogbookHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode("utf-8", "replace")
        self.server.requests.append({"path": self.path, "agent": self.headers.get("User-Agent", ""),
                                     "auth": self.headers.get("Authorization", ""), "body": body})
        if self.path.startswith("/qrz"):
            status, text = 200, QRZ_ANSWERS[self.server.answer]
        elif self.path.startswith("/wrl"):
            status, text = WRL_ANSWERS[self.server.answer]
        else:
            status, text = WAVELOG_ANSWERS[self.server.answer]
        data = text.encode()
        self.send_response(status)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)


class Logged:
    """One QSO and what became of it."""

    def __init__(self):
        self.requests = []      # what the HTTP stand-in received for it
        self.tqsl_args = None   # tqsl's arguments, or None if it was not run
        self.tqsl_adif = ""
        self.qsos = []          # (id, call) of every QSO in the logbook file afterwards
        self.uploads = []       # (qso id, service) of every upload noted there
        self.output = ""        # what gtty printed while it was dealt with

    def of(self, prefix):
        return [r for r in self.requests if r["path"].startswith(prefix)]

    def uploaded(self, qso_id):
        return sorted(s for i, s in self.uploads if i == qso_id)


station = None
server = None
tqsl_dir = None
logged = {}             # "accept", "refuse", "duplicate" -> Logged


def has_libcurl(gtty_bin):
    """False only when ldd can say that gtty was built without libcurl."""
    if not shutil.which("ldd"):
        return True
    out = subprocess.run(["ldd", gtty_bin], capture_output=True, text=True)
    return out.returncode != 0 or "libcurl" in out.stdout


def read_logbook():
    path = station.tmp / "data" / "gtty" / "logbook.sqlite"
    if not path.exists():
        found = list(station.tmp.rglob("logbook.sqlite"))
        if not found:
            return [], []
        path = found[0]
    con = sqlite3.connect(f"file:{path}?mode=ro", uri=True)
    try:
        return (con.execute("select id, call from qsos order by id").fetchall(),
                con.execute("select qso_id, service from uploads order by qso_id, service").fetchall())
    except sqlite3.Error:       # gtty is writing it
        return [], []
    finally:
        con.close()


def gtty_output():
    station.log.flush()
    return (station.tmp / "gtty.log").read_text(errors="replace")


def log_qso(call, answer):
    """Log a QSO with call while the stand-ins give answer. Returns a Logged."""
    server.answer = answer
    (tqsl_dir / "status").write_text(str(TQSL_STATUS[answer]))
    requests_before = len(server.requests)
    calls_before = len(list(tqsl_dir.glob("call-*.args")))
    output_before = len(gtty_output())
    qsos_before = len(read_logbook()[0])

    rpc = station.rpc()
    rpc.rig.set_frequency(14083500.0)
    rpc.log.set_call(call)
    rpc.log.set_rst_in("579")
    rpc.log.set_rst_out("599")
    rpc.log.set_locator("JO62")
    wait_for(lambda: station.rpc().log.get_call() == call.upper(), 5)
    rpc.main.run_macro(0)

    wait_for(lambda: len(server.requests) >= requests_before + 3
             and len(list(tqsl_dir.glob("call-*.args"))) > calls_before, 20)
    # The answers reach the window on its tick: an accepted QSO is then in the logbook
    # file, a refused one is in what gtty prints.
    if answer == "refuse":
        wait_for(lambda: gtty_output()[output_before:].count(" upload: ") >= 4, 10)
    else:
        wait_for(lambda: len([u for u in read_logbook()[1] if u[0] == qsos_before + 1]) >= 4, 10)

    q = Logged()
    q.requests = server.requests[requests_before:]
    args = tqsl_dir / f"call-{calls_before}.args"
    if args.exists():
        q.tqsl_args = args.read_text().splitlines()
        q.tqsl_adif = (tqsl_dir / f"call-{calls_before}.adi").read_text(errors="replace")
    q.qsos, q.uploads = read_logbook()
    q.output = gtty_output()[output_before:]
    return q


def setUpModule():
    global station, server, tqsl_dir
    if os.environ.get("GTTY_CTEST") and not os.environ.get("GTTY_INTEGRATION"):
        skip_all("integration tests are opt-in under ctest (set GTTY_INTEGRATION=1)")
    gtty_bin = find_gtty()
    if not gtty_bin:
        skip_all("gtty binary not found (set GTTY_BIN)")
    if not (os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")):
        skip_all("no display for gtty")
    if not has_libcurl(gtty_bin):
        skip_all("gtty was built without libcurl")

    tqsl_dir = Path(tempfile.mkdtemp(prefix="gtty-tqsl-"))
    tqsl = tqsl_dir / "tqsl"
    tqsl.write_text(FAKE_TQSL.format(dir=tqsl_dir))
    tqsl.chmod(0o755)
    (tqsl_dir / "status").write_text("0")
    server = Logbooks()
    try:
        station = Station(gtty_bin, None, PROFILE_EXTRA.format(
            tqsl=tqsl, port=server.port, qrz_key=QRZ_KEY, wavelog_key=WAVELOG_KEY, wrl_key=WRL_KEY))
        logged["accept"] = log_qso("dl1abc", "accept")
        logged["refuse"] = log_qso("dl2def", "refuse")
        logged["duplicate"] = log_qso("dl3ghi", "duplicate")
    except Exception:
        tearDownModule()
        raise


def tearDownModule():
    if station:
        station.stop()
    if server:
        server.shutdown()
        server.server_close()
    if tqsl_dir:
        shutil.rmtree(tqsl_dir, ignore_errors=True)


class Accepted(unittest.TestCase):
    def setUp(self):
        self.q = logged["accept"]

    def test_qso_is_noted_as_uploaded_to_all_four(self):
        self.assertEqual(self.q.qsos, [(1, "DL1ABC")])
        self.assertEqual(self.q.uploaded(1), SERVICES)

    def test_qrz_request(self):
        reqs = self.q.of("/qrz")
        self.assertEqual(len(reqs), 1, "one QSO, one request")
        form = urllib.parse.parse_qs(reqs[0]["body"])
        self.assertEqual(form.get("KEY"), [QRZ_KEY])
        self.assertEqual(form.get("ACTION"), ["INSERT"])
        adif = form.get("ADIF", [""])[0].upper()
        for field in ("<CALL:6>DL1ABC", "<STATION_CALLSIGN:6>N0CALL", "<BAND:3>20M", "<MODE:4>RTTY",
                      "<GRIDSQUARE:4>JO62", "<MY_GRIDSQUARE:4>EN82", "<RST_SENT:3>599", "<RST_RCVD:3>579", "<EOR>"):
            self.assertIn(field, adif)

    def test_qrz_is_told_the_program_and_the_operator(self):
        agent = self.q.of("/qrz")[0]["agent"]
        self.assertTrue(agent.startswith("gtty/"), agent)
        self.assertIn("N0CALL", agent)

    def test_wavelog_request(self):
        reqs = self.q.of("/wl")
        self.assertEqual([r["path"] for r in reqs], ["/wl/index.php/api/qso"])
        body = json.loads(reqs[0]["body"])
        self.assertEqual(body.get("key"), WAVELOG_KEY)
        self.assertEqual(str(body.get("station_profile_id")), "7")
        self.assertEqual(body.get("type"), "adif")
        self.assertIn("<CALL:6>DL1ABC", body.get("string", "").upper())

    def test_wrl_request(self):
        reqs = self.q.of("/wrl")
        self.assertEqual([r["path"] for r in reqs], ["/wrl/v1/contacts"], "one QSO, one request, no logbook asked for")
        self.assertEqual(reqs[0]["auth"], "Bearer " + WRL_KEY)
        body = json.loads(reqs[0]["body"])
        self.assertNotIn(WRL_KEY, reqs[0]["body"])
        self.assertEqual(body.pop("timestamp")[-1:], "Z")
        self.assertAlmostEqual(body.pop("freq"), 14.0835, places=3)
        # No exchange was received, so there is nothing for the notes: the serial alone is not sent.
        self.assertEqual(body, {"programId": "gtty", "call": "DL1ABC", "band": "20m", "mode": "RTTY",
                                "rstSent": "599", "rstRcvd": "579", "stationCallsign": "N0CALL",
                                "myGridsquare": "EN82", "gridsquare": "JO62"})

    def test_tqsl_is_run_on_an_adif_file_of_the_qso(self):
        self.assertIsNotNone(self.q.tqsl_args, "tqsl was not run")
        # No dialogs, upload, leave out what cannot be signed, exit when done; the Station Location.
        self.assertEqual(self.q.tqsl_args[:-1], ["-d", "-u", "-a", "compliant", "-x", "-l", "Home"])
        adif = self.q.tqsl_adif.upper()
        self.assertIn("<EOH>", adif)
        self.assertIn("<CALL:6>DL1ABC", adif)
        self.assertEqual(adif.count("<EOR>"), 1)


class Refused(unittest.TestCase):
    def setUp(self):
        self.q = logged["refuse"]

    def test_qso_is_logged_all_the_same(self):
        self.assertEqual(self.q.qsos, [(1, "DL1ABC"), (2, "DL2DEF")])

    def test_each_logbook_was_asked_once(self):
        self.assertEqual(len(self.q.of("/qrz")), 1)
        self.assertEqual(len(self.q.of("/wl")), 1)
        self.assertEqual(len(self.q.of("/wrl")), 1)
        self.assertIsNotNone(self.q.tqsl_args, "tqsl was not run")

    def test_nothing_is_noted_as_uploaded(self):
        self.assertEqual(self.q.uploaded(2), [])
        self.assertEqual(self.q.uploaded(1), SERVICES, "the QSO before it lost its marks")

    def test_gtty_says_why(self):
        self.assertIn("QRZ.com upload: Unable to add QSO to database: bad band", self.q.output)
        self.assertIn("Wavelog upload: HTTP 500", self.q.output)
        self.assertIn("World Radio League upload: Not a band World Radio League recognises", self.q.output)
        self.assertIn("LoTW upload: rejected by LoTW", self.q.output)


class Duplicate(unittest.TestCase):
    def setUp(self):
        self.q = logged["duplicate"]

    def test_a_qso_the_logbook_has_already_counts_as_uploaded(self):
        self.assertEqual(self.q.qsos, [(1, "DL1ABC"), (2, "DL2DEF"), (3, "DL3GHI")])
        self.assertEqual(self.q.uploaded(3), SERVICES)

    def test_only_the_new_qso_was_sent(self):
        # The refused QSO waits for Upload QSOs in the menu; it does not go out with the next one.
        self.assertEqual(len(self.q.of("/qrz")), 1)
        self.assertEqual(len(self.q.of("/wl")), 1)
        self.assertEqual(len(self.q.of("/wrl")), 1)
        self.assertNotIn("DL2DEF", self.q.of("/qrz")[0]["body"].upper())
        self.assertNotIn("DL2DEF", self.q.tqsl_adif.upper())
        self.assertEqual(self.q.uploaded(2), [])

    def test_gtty_is_still_running(self):
        self.assertIsNone(station.gtty.poll())


if __name__ == "__main__":
    unittest.main(verbosity=2, warnings="ignore")
