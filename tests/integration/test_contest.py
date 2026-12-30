#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 gtty contributors
"""Integration test: a QSO logged in gtty during a contest.

gtty then does three things this test reads back:

  * sends the UDP packets N1MM Logger+ sends ("External UDP broadcasts"): an
    AppInfo at the start, RadioInfo packets with the frequency, and a
    contactinfo for the QSO. Each is one XML document in one datagram; they are
    parsed here with a real XML parser, as a score board or a logbook would.
  * scores the QSO by the country file it was given, and says so in the
    contactinfo (country, continent, points, new multipliers);
  * stores the QSO with the contest's name and the contest's sent exchange;
  * leaves a logbook from which the Cabrillo log is written.

A private gtty is started with a contest set and the broadcasts pointed at the
test; a QSO is filled in over XML-RPC and logged with a macro.

Run directly, or through ctest (test name: contest, opt-in):

    python3 tests/integration/test_contest.py
    GTTY_INTEGRATION=1 ctest --test-dir build -R contest

Needs the gtty binary and a display (see test_not1mm.py).
"""

import os
import shutil
import socket
import sqlite3
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from test_not1mm import Station, find_gtty, skip_all, wait_for  # noqa: E402

PROFILE_EXTRA = """
[n1mm]
enabled=true
host=127.0.0.1
port={udp_port}
send_contacts=true
send_radio=true

[log]
cty_path={cty_path}

[contest]
id=CQ-WW-RTTY
since=2000-01-01
exchange=05 ca

[station]
call=N0CALL
grid=EN82

[macros]
label_1=LOG
text_1=<LOG>
"""

# A cut of the country file, in its format (cty.dat from country-files.com).
CTY = """\
Fed. Rep. of Germany:     14:  28:  EU:   51.00:   -10.00:    -1.0:  DL:
    DA,DB,DC,DD,DF,DG,DH,DJ,DK,DL,DM,DN,DO,DP,DQ,DR;
United States:            05:  08:  NA:   37.53:    91.67:     5.0:  K:
    AA,AB,AC,AD,AE,AF,AG,AI,AJ,AK,K,N,W;
"""

station = None
cty_dir = None
udp = None
packets = []            # (root tag, {element: text}) of every datagram, in order
raw = []                # the datagrams as sent
row = None              # the QSO as the logbook has it


def collect(seconds=0.0):
    """Read what has arrived; with seconds, keep reading that long."""
    import time
    end = time.monotonic() + seconds
    while True:
        try:
            data = udp.recv(65535)
        except socket.timeout:
            if time.monotonic() >= end:
                return
            continue
        raw.append(data)
        root = ET.fromstring(data)       # raises on anything an XML reader would refuse
        packets.append((root.tag, {child.tag: child.text or "" for child in root}))


def of(tag):
    return [fields for t, fields in packets if t == tag]


def setUpModule():
    global station, udp, row, cty_dir
    if os.environ.get("GTTY_CTEST") and not os.environ.get("GTTY_INTEGRATION"):
        skip_all("integration tests are opt-in under ctest (set GTTY_INTEGRATION=1)")
    gtty_bin = find_gtty()
    if not gtty_bin:
        skip_all("gtty binary not found (set GTTY_BIN)")
    if sys.platform != "darwin" and not (os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")):
        skip_all("no display for gtty")
    udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    udp.bind(("127.0.0.1", 0))
    udp.settimeout(0.1)
    cty_dir = Path(tempfile.mkdtemp(prefix="gtty-cty-"))
    (cty_dir / "cty.dat").write_text(CTY)
    station = Station(gtty_bin, None, PROFILE_EXTRA.format(udp_port=udp.getsockname()[1], cty_path=cty_dir / "cty.dat"))

    rpc = station.rpc()
    rpc.rig.set_frequency(14083500.0)
    rpc.log.set_call("dl1abc")
    rpc.log.set_name("Hans")
    rpc.log.set_rst_in("579")
    rpc.log.set_rst_out("599")
    rpc.log.set_exchange("14 dx")
    rpc.log.set_serial_number(12)
    collect(0.5)
    rpc.main.run_macro(0)
    wait_for(lambda: collect() or of("contactinfo"), 10)
    collect(0.3)

    books = list(station.tmp.rglob("logbook.sqlite"))
    if books:
        db = sqlite3.connect(books[0])
        db.row_factory = sqlite3.Row
        row = db.execute("SELECT * FROM qsos ORDER BY id DESC LIMIT 1").fetchone()
        db.close()


def tearDownModule():
    if station:
        station.stop()
    if udp:
        udp.close()
    if cty_dir:
        shutil.rmtree(cty_dir, ignore_errors=True)


class Wire(unittest.TestCase):
    def test_every_datagram_is_one_utf8_xml_document(self):
        self.assertTrue(raw, "gtty sent nothing")
        for d in raw:
            self.assertTrue(d.startswith(b'<?xml version="1.0" encoding="utf-8"?>'), d[:60])
            d.decode("utf-8")

    def test_app_info_comes_first(self):
        self.assertTrue(packets, "gtty sent nothing")
        self.assertEqual(packets[0][0], "AppInfo")
        a = packets[0][1]
        self.assertEqual(a["contestname"], "CQWWRTTY")
        self.assertEqual(a["mycall"], "N0CALL")
        self.assertEqual(a["dbname"], "logbook.sqlite")

    def test_radio_info_follows_the_dial(self):
        radios = of("RadioInfo")
        self.assertTrue(radios, "no RadioInfo")
        self.assertEqual(radios[-1]["Freq"], "1408350")          # units of 10 Hz
        self.assertEqual(radios[-1]["TXFreq"], "1408350")
        self.assertEqual(radios[-1]["Mode"], "RTTY")
        self.assertEqual(radios[-1]["RadioNr"], "1")
        self.assertEqual(radios[-1]["mycall"], "N0CALL")
        self.assertEqual(radios[-1]["IsTransmitting"], "False")
        # Sent when something changes and every 10 s: not on every tick of the window.
        self.assertLess(len(radios), 6)


class Contact(unittest.TestCase):
    def test_one_contactinfo_for_the_qso(self):
        contacts = of("contactinfo")
        self.assertEqual(len(contacts), 1)
        c = contacts[0]
        self.assertEqual(c["contestname"], "CQWWRTTY")
        self.assertEqual(c["mycall"], "N0CALL")
        self.assertEqual(c["call"], "DL1ABC")
        self.assertEqual(c["band"], "14")
        self.assertEqual(c["rxfreq"], "1408350")
        self.assertEqual(c["txfreq"], "1408350")
        self.assertEqual(c["mode"], "RTTY")
        self.assertEqual(c["snt"], "599")
        self.assertEqual(c["rcv"], "579")
        self.assertEqual(c["zone"], "14")                        # CQ WW: the zone, then the place
        self.assertEqual(c["exchange1"], "DX")
        self.assertEqual(c["rcvnr"], "0")
        self.assertEqual(c["sntnr"], "0")                        # no serial number in this exchange
        self.assertEqual(c["SentExchange"], "05 CA")
        self.assertEqual(c["wpxprefix"], "DL1")
        # From the country file and the scoring: N0CALL in North America works Germany.
        self.assertEqual(c["countryprefix"], "DL")
        self.assertEqual(c["continent"], "EU")
        self.assertEqual(c["points"], "3")
        self.assertEqual(c["ismultiplier1"], "1")                # a new country
        self.assertEqual(c["ismultiplier2"], "1")                # a new zone
        self.assertEqual(c["ismultiplier3"], "0")                # no state
        self.assertEqual(c["name"], "Hans")
        self.assertEqual(c["IsOriginal"], "True")
        self.assertRegex(c["ID"], r"^[0-9a-f]{32}$")
        self.assertRegex(c["timestamp"], r"^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d$")
        self.assertEqual(c["oldcall"], "DL1ABC")
        self.assertEqual(c["oldtimestamp"], c["timestamp"])


class Logbook(unittest.TestCase):
    def test_the_qso_carries_the_contest_and_its_exchange(self):
        self.assertIsNotNone(row, "no QSO in the logbook")
        self.assertEqual(row["call"], "DL1ABC")
        self.assertEqual(row["contest"], "CQ-WW-RTTY")
        self.assertEqual(row["exch_sent"], "05 CA")
        self.assertEqual(row["exch_rcvd"], "14 dx")
        self.assertEqual(row["band"], "20m")


if __name__ == "__main__":
    unittest.main(verbosity=2, warnings="ignore")
