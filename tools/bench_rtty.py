#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 gtty contributors
"""Score gtty's decoders against recordings with known text.

Usage: tools/bench_rtty.py [--limit S] [--start S] [--only NAME]
                           [--file WAV --mark HZ --shift HZ [--baud B]
                            [--ref TEXT [--lines N] | --ref-file TRANSCRIPT]]
                           [--] [extra gtty-cli decode options]

With --file, scores one recording of your own instead of the built-in list. Pass
"--engines all" after -- to include the codec2 engine; "--mode flutter" etc. sets
the matched-filter preset; "--corr-edge"/"--corr-accept" tune the correlator.

--score-file TEXTFILE --ref TEXT scores another program's decode of the same
recording (MMTTY, 2Tone, fldigi: save their RX window to a file) with the same
metric, so gtty's engines can be compared with them line for line.

Each benchmark lists a recording, its tone/baud settings and the reference text that
the station repeats. Two character error rates are reported per decoder slot, plus the
raw framing-error count:

  CER      edit distance (substitutions + deletions + insertions) between everything the
           decoder printed and the whole transmission, over the transmission's length.
           Needs to know how many lines were sent (the W6IWI beacon numbers them; pass
           --lines N for a recording of your own). A line lost in a fade counts in full.
           What the decoder prints before the first line and after the last is not counted.
  printed  the same, line by line, over the lines the decoder printed at all. A decoder
           that prints nothing in a fade loses nothing here, so this flatters squelched
           and cautious decoders; it is kept to compare with older measurements.
"""
import difflib, re, subprocess, sys, os, argparse

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLI = os.path.join(ROOT, "build", "src", "cli", "gtty-cli")
FOX = "THE QUICK BROWN FOX JUMPED OVER THE LAZY DOGS BACK. TEST DE W6IWI"
# A reference with line ends in it is the whole transmission, not a line that repeats.
TAPE = "\n".join(["RTTY TEST"] + ["THE QUICK BROWN FOX JUMPED OVER THE LAZY DOGS BACK 1234567890 TIMES"] * 10
                 + ["RY" * 34] * 10)

BENCHES = [
    # name, file, cli options, reference line (repeated) or None for framing-only, notes,
    # and for the numbered beacon how many lines (00, 01, ...) the recording holds
    ("40m W6IWI fading", "resources/websdr_recording_2022-03-15T05_45_16Z_7086.0kHz.wav",
     ["--mark", "2048", "--shift", "170", "--limit", "840"], FOX, "real HF, weak with QSB; station fades out after 14 min", 54),
    ("20m W6IWI QSB", "resources/websdr_recording_2022-06-14T23_08_37Z_14086.0kHz.wav",
     ["--mark", "2123", "--shift", "172"], FOX, "real HF with fades", 100),
    ("Wikipedia 10 s", "resources/rtty 10 seconds.wav",
     ["--mark", "914", "--shift", "176"], "WELCOME TO WIKIPEDIA, THE FREE ENCYCLOPEDIA THAT", "clean, 6 kHz"),
    ("850 Hz test tape", "resources/RTTY_Test_850.wav",
     ["--mark", "1568", "--shift", "864"], TAPE, "clean, 850 Hz shift, stereo: a heading, ten fox lines, ten RY lines", 1),
    ("Two tones 14200", "resources/websdr_recording_2022-05-17T23_24_19Z_14200.0kHz.wav",
     ["--mark", "2125", "--shift", "170"], None, "not RTTY: both tones on at once, 10 min; nothing should be printed"),
    ("Two tones 14195", "resources/websdr_recording_2022-05-31T22_09_09Z_14195.0kHz.wav",
     ["--mark", "1074", "--shift", "850"], None, "not RTTY: both tones on at once, 10 min; nothing should be printed"),
    ("DWD Hamburg I/Q", "resources/rtty_2023-02-28T10_34_55_482.wav",
     ["--iq", "--center", "1000", "--mark", "776", "--shift", "447", "--baud", "50"], None, "50 baud 450 Hz shift SDR I/Q"),
]

def recording(path):
    """Where a recording is: as given, under the source tree, or in $GTTY_RECORDINGS."""
    if os.path.isabs(path):
        return path
    there = os.environ.get("GTTY_RECORDINGS")
    if there and os.path.exists(os.path.join(there, os.path.basename(path))):
        return os.path.join(there, os.path.basename(path))
    return os.path.join(ROOT, path)

def decode(path, opts):
    out = subprocess.run([CLI, "decode", path] + opts, capture_output=True, text=True, timeout=1800).stdout
    slots = []
    cur = None
    for line in out.splitlines():
        m = re.match(r"== (.*?) \(chars (\d+), framing errors (\d+), AFC ([-\d.]+) Hz\) ==", line)
        if m:
            cur = {"name": m.group(1), "chars": int(m.group(2)), "ferr": int(m.group(3)), "afc": float(m.group(4)), "text": []}
            slots.append(cur)
        elif cur is not None:
            cur["text"].append(line)
    for s in slots: s["text"] = "\n".join(s["text"])
    return slots

def cer(decoded, ref):
    """Align decoded text to the repeated reference and count edits."""
    lines = [l.strip() for l in decoded.splitlines() if l.strip()]
    errs = reflen = 0
    for l in lines:
        # Beacon lines may carry a leading counter; score against the fox sentence only.
        if ref == FOX and "W6IWI" not in l and "FOX" not in l and "LAZY" not in l and len(l) < 20:
            continue
        # ignore leading counter tokens like "64 "
        l = re.sub(r"^\d+\s+", "", l)
        sm = difflib.SequenceMatcher(None, ref, l, autojunk=False)
        e = sum(max(i2 - i1, j2 - j1) for tag, i1, i2, j1, j2 in sm.get_opcodes() if tag != "equal")
        errs += e; reflen += len(ref)
    return (errs / reflen if reflen else 1.0), len(lines)

def transcript(ref, lines):
    """The whole transmission: the beacon's numbered lines, or the line repeated."""
    if "\n" in ref:
        return squeeze(ref)
    if ref == FOX:
        return "\n".join(f"{n % 100:02d} {ref}" for n in range(lines))
    return "\n".join([ref] * lines)

def squeeze(text):
    """One newline for each run of line ends and blanks around it, as the transcript has."""
    return re.sub(r"\s*[\r\n]\s*", "\n", text).strip()

def edit_distance(ref, hyp):
    """Edits to turn hyp into ref; what hyp holds before ref starts and after it ends is free."""
    try:
        import numpy as np
    except ImportError:
        np = None
    if np is None:
        prev = [0] * (len(hyp) + 1)
        for i, r in enumerate(ref, 1):
            cur = [i] * (len(hyp) + 1)
            for j, h in enumerate(hyp, 1):
                cur[j] = min(prev[j - 1] + (r != h), prev[j] + 1, cur[j - 1] + 1)
            prev = cur
        return min(prev)
    h = np.frombuffer(hyp.encode("latin-1", "replace"), dtype=np.uint8)
    idx = np.arange(len(h) + 1)
    prev = np.zeros(len(h) + 1, dtype=np.int64)
    for i, r in enumerate(ref.encode("latin-1", "replace"), 1):
        cur = np.empty_like(prev)
        cur[0] = i
        cur[1:] = np.minimum(prev[:-1] + (h != r), prev[1:] + 1)
        prev = np.minimum.accumulate(cur - idx) + idx   # insertions: cur[j] = min(cur[j], cur[j-1] + 1)
    return int(prev.min())

def same_alphabet(text, ref):
    """Another program's text, for scoring against a reference written from gtty's.

    FIGS-J and FIGS-S are apostrophe and BELL, one way round in ITA2 and the other in
    US-TTY. gtty prints nothing for BELL, so W6IWI's "DOG'S" is "DOGS" in the reference
    text; a program with the other table prints the apostrophe and would be charged a
    character a line for it. Apostrophes and bells go, unless the reference has them."""
    for c in "'\a":
        if c not in ref:
            text = text.replace(c, "")
    return text

def cer_whole(decoded, ref, lines):
    want = transcript(ref, lines)
    return edit_distance(want, squeeze(decoded)) / len(want)

def score(text, ref, lines):
    """The two figures for one decoder's text, as they are printed."""
    if not ref:
        return f"CER    n/a   printed    n/a   lines {len(text.splitlines()):4d}"
    if "\n" in ref:                                   # a whole transcript: no line to score by
        n = len([l for l in text.splitlines() if l.strip()])
        return f"CER {cer_whole(text, ref, 1)*100:6.2f}%  printed    n/a   lines {n:4d}"
    rate, n = cer(text, ref)
    whole = f"CER {cer_whole(text, ref, lines)*100:6.2f}%" if lines else "CER    n/a "
    return f"{whole}  printed {rate*100:6.2f}%  lines {n:4d}"

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--limit", type=float, default=0)
    ap.add_argument("--start", type=float, default=0)
    ap.add_argument("--file", help="score this recording instead of the built-in list")
    ap.add_argument("--mark", type=float, default=2125)
    ap.add_argument("--shift", type=float, default=170)
    ap.add_argument("--baud", type=float, default=45.45)
    ap.add_argument("--ref", help="reference text the station repeats (omit for framing-only)")
    ap.add_argument("--ref-file", help="a file with the whole transmission, when it is not one line repeated")
    ap.add_argument("--lines", type=int, default=0, help="how many times the station sent it, for the whole-transmission CER")
    ap.add_argument("--only", help="run only the built-in recordings whose name contains this")
    ap.add_argument("--score-file", help="score this text file (another decoder's output) against --ref and exit")
    ap.add_argument("extra", nargs="*")
    a = ap.parse_args()
    if a.ref_file:
        a.ref = open(a.ref_file, encoding="utf-8").read().strip() + "\n"
    if a.score_file:
        if not a.ref:
            sys.exit("--score-file needs --ref or --ref-file")
        text = same_alphabet(open(a.score_file, encoding="utf-8", errors="replace").read(), a.ref)
        print(f"{os.path.basename(a.score_file):20s} {'external':16s} {score(text, a.ref, a.lines)}")
        return
    benches = [b for b in BENCHES if not a.only or a.only.lower() in b[0].lower()]
    if a.file:
        benches = [(os.path.basename(a.file)[:20], a.file,
                    ["--mark", str(a.mark), "--shift", str(a.shift), "--baud", str(a.baud)], a.ref, "user recording", a.lines)]
    common = []
    if a.limit: common += ["--limit", str(a.limit)]
    if a.start: common += ["--start", str(a.start)]
    common += a.extra
    for name, path, opts, ref, note, *count in benches:
        count = count[0] if count else 0
        full = recording(path)
        if not os.path.exists(full):
            print(f"{name:20s} (missing {path})"); continue
        slots = decode(full, opts + common)
        for s in slots:
            cerstr = score(s["text"], ref, count)
            print(f"{name:20s} {s['name']:16s} {cerstr}  chars {s['chars']:6d}  framing errs {s['ferr']:5d}  AFC {s['afc']:+.0f} Hz")

if __name__ == "__main__":
    main()
