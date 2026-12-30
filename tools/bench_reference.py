#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 gtty contributors
"""Play bench_rtty.py's recordings into a reference modem program and score what it prints.

Usage: tools/bench_reference.py [--only NAME] [--limit S] [--start S] [--out DIR]
                                [--file WAV --mark HZ --shift HZ [--baud B] [--ref TEXT [--lines N]]]
                                [--squelch LEVEL] [--no-afc] [--set KEY=VALUE ...] [--show]

A decoder's error rate means little without another, established one on the same
audio. This script gets that second opinion from fldigi, which is what an RTTY
operator on Linux is most likely to have. It is a yardstick for gtty's own work,
not a contest: fldigi runs here on a handful of recordings, with settings nobody
tuned for them, and is a general-purpose program that does a great deal more.

The program that runs is the real one, not its modem class in a harness: each
recording gets an instance of its own with an empty configuration directory, on a
display of its own (Xvfb), listening to a temporary PulseAudio / PipeWire null sink.
The recording is played into the sink with paplay, in real time, and the receive
pane is read over XML-RPC. The text is saved to --out and scored with bench_rtty.py's
two measures.

Recordings run side by side, so the whole built-in list takes as long as its longest
recording (39 minutes). I/Q recordings are left out: the program takes audio only.

The settings are the program's defaults (receive filter 68 Hz, shape 1.25, AFC
normal) with the squelch off, as someone digging for a weak station has it.
--squelch LEVEL turns it on (0 to 100), --no-afc turns AFC off, and --set RTTYBW=90
writes any entry of fldigi_def.xml. The shift is the nearest in its list, else its
custom shift; the carrier is the middle of the two tones.

Needs: fldigi ($BENCH_PROGRAM, else PATH) built with PulseAudio, pactl and paplay,
sox for --limit and --start, and Xvfb ($XVFB, PATH, or
~/.cache/gtty/xvfb/usr/bin/Xvfb, where
`apt-get download xvfb && dpkg -x xvfb_*.deb ~/.cache/gtty/xvfb` puts it without
root). --show uses the desktop's own display instead: a window for each recording,
for as long as it plays.
"""
import argparse, os, re, shutil, subprocess, sys, tempfile, threading, time
import xmlrpc.client

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench_rtty as br

SHIFTS = [23, 85, 160, 170, 182, 200, 240, 350, 425, 850]          # RTTYSHIFT, by index
BAUDS = [45, 45.45, 50, 56, 75, 100, 110, 150, 200, 300]           # RTTYBAUD, by index
# gtty's default pair has space above mark; fldigi's has mark above space. Checked with
# the Wikipedia clip in fldigi 4.2.13: clean copy with Rv on, nothing readable with it off.
REF_MARK_HIGH = True


def find_xvfb():
    for c in (os.environ.get("XVFB"), shutil.which("Xvfb"),
              os.path.expanduser("~/.cache/gtty/xvfb/usr/bin/Xvfb")):
        if c and os.access(c, os.X_OK):
            return c
    return None


def opt(opts, name, default=None):
    return opts[opts.index(name) + 1] if name in opts else default


class Run:
    """One reference program, one display, one null sink, one recording."""

    def __init__(self, n, bench, a, xvfb):
        self.n, self.a, self.xvfb = n, a, xvfb
        self.name, self.path, self.opts, self.ref, _note, *count = bench
        self.count = count[0] if count else 0
        self.sink = f"gtty_bench_{os.getpid()}_{n}"
        self.module = self.x = self.fl = None
        self.dir = tempfile.mkdtemp(prefix="gtty-reference-")
        self.port = 20000 + os.getpid() % 2000 * 10 + 2 * n   # XML-RPC, and ARQ on the next
        self.text, self.error, self.version, self.drift = "", None, "", 0.0

    # --- set-up -------------------------------------------------------------
    def config(self):
        mark = float(opt(self.opts, "--mark", 2125))
        shift = float(opt(self.opts, "--shift", 170))
        baud = float(opt(self.opts, "--baud", 45.45))
        space_low = "--reverse" in self.opts
        self.carrier = mark - shift / 2 if space_low else mark + shift / 2
        self.rev = REF_MARK_HIGH != space_low          # mark below space: Rv on
        if self.a.reverse != "auto":
            self.rev = self.a.reverse == "on"
        near = min(SHIFTS, key=lambda s: abs(s - shift))
        keys = {"MYCALL": "N0CALL", "CONFIRMEXIT": 0, "AUDIOIO": 2,
                "RTTYBAUD": BAUDS.index(min(BAUDS, key=lambda b: abs(b - baud))),
                # the list's entry when it is within 3 % (850 for a tape that measures 864),
                # else "Custom", the entry after the list's last
                "RTTYSHIFT": SHIFTS.index(near) if abs(near - shift) <= max(8, 0.03 * shift) else len(SHIFTS),
                "RTTYCUSTOMSHIFT": int(round(shift)),
                "XMLRPC_ADDRESS": "127.0.0.1", "XMLRPC_PORT": self.port}
        for kv in self.a.set:
            k, _, v = kv.partition("=")
            keys[k.upper()] = v
        self.settings = keys
        with open(os.path.join(self.dir, "fldigi_def.xml"), "w") as f:
            f.write('<?xml version="1.0" encoding="UTF-8" standalone="yes" ?>\n<FLDIGI_DEFS>\n')
            for k, v in keys.items():
                f.write(f"<{k}>{v}</{k}>\n")
            f.write("</FLDIGI_DEFS>\n")

    def start(self):
        self.config()
        out = subprocess.run(["pactl", "load-module", "module-null-sink", f"sink_name={self.sink}"],
                             capture_output=True, text=True)
        if out.returncode:
            raise RuntimeError("pactl load-module: " + out.stderr.strip())
        self.module = out.stdout.strip()
        env = dict(os.environ, PULSE_SOURCE=self.sink + ".monitor", PULSE_SINK=self.sink)
        if self.xvfb:
            r, w = os.pipe()
            self.x = subprocess.Popen([self.xvfb, "-displayfd", str(w), "-screen", "0", "1280x900x24",
                                       "-nolisten", "tcp"], pass_fds=[w],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            os.close(w)
            with os.fdopen(r) as f:
                env["DISPLAY"] = ":" + f.readline().strip()
            env.pop("WAYLAND_DISPLAY", None)
        self.log = open(os.path.join(self.dir, "reference.log"), "w")
        self.fl = subprocess.Popen([self.a.program, "--config-dir", self.dir + "/",
                                    "--xmlrpc-server-address", "127.0.0.1",
                                    "--xmlrpc-server-port", str(self.port),
                                    "--arq-server-port", str(self.port + 1)],
                                   env=env, stdout=self.log, stderr=subprocess.STDOUT, cwd=self.dir)
        self.rpc = xmlrpc.client.ServerProxy(f"http://127.0.0.1:{self.port}")
        for _ in range(120):
            if self.fl.poll() is not None:
                raise RuntimeError("fldigi ended at once; see " + self.log.name)
            try:
                self.version = self.rpc.fldigi.version()
                break
            except OSError:
                time.sleep(0.25)
        else:
            raise RuntimeError("fldigi's XML-RPC did not answer")
        p = self.rpc
        p.modem.set_by_name("RTTY")
        time.sleep(1.0)                                   # the modem starts on fldigi's own thread
        p.modem.set_carrier(int(round(self.carrier)))
        p.main.set_afc(not self.a.no_afc)
        p.main.set_squelch(self.a.squelch is not None)
        if self.a.squelch is not None:
            p.main.set_squelch_level(float(self.a.squelch))
        if bool(p.main.get_reverse()) != self.rev:
            p.main.set_reverse(self.rev)
        got = (p.modem.get_name(), p.modem.get_carrier(), bool(p.main.get_reverse()))
        if got != ("RTTY", int(round(self.carrier)), self.rev):
            raise RuntimeError(f"fldigi did not take the settings: {got}")
        if not self.listening():
            raise RuntimeError("fldigi is not recording from the null sink (built without PulseAudio?)")
        p.text.clear_rx()

    def listening(self):
        for _ in range(20):
            out = subprocess.run(["pactl", "list", "source-outputs"], capture_output=True, text=True).stdout
            for block in out.split("Source Output #")[1:]:
                if re.search(rf'application\.process\.id = "{self.fl.pid}"', block):
                    return True
            time.sleep(0.25)
        return False

    # --- the recording ------------------------------------------------------
    def wav(self):
        if not (self.a.limit or self.a.start):
            return self.full
        cut = os.path.join(self.dir, "cut.wav")
        trim = ["trim", str(self.a.start)] + ([str(self.a.limit)] if self.a.limit else [])
        subprocess.run(["sox", self.full, cut] + trim, check=True)
        return cut

    def play(self):
        try:
            self.start()
            self.carrier_before = self.rpc.modem.get_carrier()
            subprocess.run(["paplay", f"--device={self.sink}", self.wav()], check=True)
            time.sleep(3.0)                               # what is still in the sink and in fldigi
            n = self.rpc.text.get_rx_length()
            raw = self.rpc.text.get_rx(0, n)
            self.text = (raw.data if hasattr(raw, "data") else raw).decode("utf-8", "replace")
            self.drift = self.rpc.modem.get_carrier() - self.carrier_before
        except Exception as e:                            # noqa: BLE001 - reported per recording
            self.error = f"{type(e).__name__}: {e}"
        finally:
            self.stop()

    def stop(self):
        if self.fl and self.fl.poll() is None:
            self.fl.terminate()
            try:
                self.fl.wait(5)
            except subprocess.TimeoutExpired:
                self.fl.kill()
        if self.x:
            self.x.terminate()
        if self.module:
            subprocess.run(["pactl", "unload-module", self.module], capture_output=True)
            self.module = None
        if not self.error:
            shutil.rmtree(self.dir, ignore_errors=True)

    # --- the result ---------------------------------------------------------
    def report(self, outdir):
        if self.error:
            print(f"{self.name:20s} reference: {self.error}")
            return
        slug = re.sub(r"[^A-Za-z0-9]+", "-", self.name).strip("-")
        path = os.path.join(outdir, f"reference-{slug}.txt")
        with open(path, "w", encoding="utf-8") as f:
            f.write(self.text)
        label = "reference"
        text = br.same_alphabet(self.text, self.ref) if self.ref else self.text   # the file keeps what was printed
        score = br.score(text, self.ref, self.count)
        print(f"{self.name:20s} {label:16s} {score}  chars {len(self.text):6d}  "
              f"carrier {self.carrier:.0f} Hz{' Rv' if self.rev else ''}  AFC {self.drift:+.0f} Hz  -> {path}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--limit", type=float, default=0)
    ap.add_argument("--start", type=float, default=0)
    ap.add_argument("--only", help="only the built-in recordings whose name contains this")
    ap.add_argument("--file", help="this recording instead of the built-in list")
    ap.add_argument("--mark", type=float, default=2125)
    ap.add_argument("--shift", type=float, default=170)
    ap.add_argument("--baud", type=float, default=45.45)
    ap.add_argument("--space-low", action="store_true", help="with --file: space is below mark")
    ap.add_argument("--ref")
    ap.add_argument("--ref-file", help="a file with the whole transmission")
    ap.add_argument("--lines", type=int, default=0)
    ap.add_argument("--out", default=".", help="where the text is saved (default: here)")
    ap.add_argument("--squelch", type=float, help="squelch on, at this level (default: off)")
    ap.add_argument("--no-afc", action="store_true")
    ap.add_argument("--reverse", choices=["auto", "on", "off"], default="auto", help="fldigi's Rv button")
    ap.add_argument("--set", action="append", default=[], metavar="KEY=VALUE", help="an entry of fldigi_def.xml")
    ap.add_argument("--program", default=os.environ.get("BENCH_PROGRAM") or shutil.which("fldigi"),
                    help="the fldigi to run (default: $BENCH_PROGRAM, else PATH)")
    ap.add_argument("--show", action="store_true", help="the windows on this desktop, without Xvfb")
    ap.add_argument("--jobs", type=int, default=0, help="recordings at a time (default: all)")
    a = ap.parse_args()
    if a.ref_file:
        a.ref = open(a.ref_file, encoding="utf-8").read().strip() + "\n"

    for tool in ("pactl", "paplay") + (("sox",) if a.limit or a.start else ()):
        if not shutil.which(tool):
            sys.exit(f"{tool} not found")
    if not a.program:
        sys.exit("fldigi not found (set $BENCH_PROGRAM or --program)")
    xvfb = None if a.show else find_xvfb()
    if not xvfb and not a.show:
        sys.exit("Xvfb not found (see the top of this file), or pass --show to use this desktop")
    if a.show and not os.environ.get("DISPLAY"):
        sys.exit("--show needs a display")

    benches = [b for b in br.BENCHES if not a.only or a.only.lower() in b[0].lower()]
    if a.file:
        opts = ["--mark", str(a.mark), "--shift", str(a.shift), "--baud", str(a.baud)]
        benches = [(os.path.basename(a.file)[:20], a.file, opts + (["--reverse"] if a.space_low else []),
                    a.ref, "user recording", a.lines)]
    runs = []
    for b in benches:
        if "--iq" in b[2]:
            print(f"{b[0]:20s} (I/Q recording: left out)")
            continue
        full = br.recording(b[1])
        if not os.path.exists(full):
            print(f"{b[0]:20s} (missing {b[1]})")
            continue
        r = Run(len(runs), b, a, xvfb)
        r.full = full
        if opt(b[2], "--limit") and not a.limit:           # the bench's own cut, as gtty-cli has it
            r.a = argparse.Namespace(**dict(vars(a), limit=float(opt(b[2], "--limit"))))
        runs.append(r)
    os.makedirs(a.out, exist_ok=True)

    jobs = a.jobs or len(runs) or 1
    try:
        for i in range(0, len(runs), jobs):
            threads = [threading.Thread(target=r.play) for r in runs[i:i + jobs]]
            for t in threads: t.start()
            for t in threads: t.join()
    except KeyboardInterrupt:
        for r in runs:
            r.error = r.error or "interrupted"
            r.stop()
    for r in runs:
        r.report(a.out)
    sys.exit(1 if any(r.error for r in runs) else 0)


if __name__ == "__main__":
    main()
