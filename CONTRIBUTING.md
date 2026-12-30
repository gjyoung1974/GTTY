# Contributing to GTTY

Bug reports, recordings, test reports from radios the author does not own, documentation
fixes and code are all welcome. You do not need to be a programmer to help: a good report
from the air is often worth more than a patch.

## Reporting a problem

Open an [issue](https://github.com/gjyoung1974/GTTY/issues). Please include:

- the gtty version (`gtty --version` or the About window) and how you installed it
  (`.deb`, AppImage, `.dmg`, built from source);
- the operating system and its version;
- the radio, the audio interface, and how they are connected (USB audio, a separate
  sound card, FSK or AFSK keying, which serial lines carry PTT and FSK);
- the Hamlib version and rig model number, when rig control is involved;
- the mode and its settings: baud rate, shift, PSK variant, and so on;
- what you did, what you expected, and what happened instead.

For a decoding problem, a short recording helps more than anything else: a WAV file of
the signal that decoded badly, with what it should have said if you know. `gtty-cli decode`
on that file lets the problem be reproduced without your radio.

[Troubleshooting](docs/troubleshooting.md) covers the common causes of a silent or
garbled receiver; it is worth a look first.

Reports from Windows are especially useful. That port is experimental and has had no
field testing.

## Suggesting a feature

Open an issue and describe what you are trying to do on the air, not only the control
you would like added. [TODO](docs/TODO.md) lists what is already planned.

## Contributing code

1. For anything larger than a small fix, open an issue first so the approach can be
   agreed before you spend time on it.
2. Fork the repository, make a branch from `main`, and build as described in the
   [README](README.md#building-from-source). [Development](docs/development.md)
   describes the source layout, the tests and the sanitizer builds.
3. Keep a pull request to one change. Match the style of the code around it.
4. Add or update tests for what you changed, and run `ctest --test-dir build` before
   you push. CI builds on Linux, macOS and Windows and runs the tests under
   AddressSanitizer and ThreadSanitizer; a pull request should be green there.
5. Add your name to `AUTHORS` with your first pull request, as you want it shown in the
   About window (a callsign or GitHub name beside it is welcome). The `authors_current`
   test fails in CI until it is there.
6. Update the pages in `docs/` when behaviour a user can see changes. Edit `docs/`, not
   the wiki: the wiki is generated from it.

### Things particular to this project

- **Decoder changes need numbers.** A change to a demodulator, the decoder bank or the
  voter should come with before-and-after error rates from `tools/bench_rtty.py` or the
  simulated-channel benchmark, both described in [Development](docs/development.md).
  A change that helps one recording often hurts another.
- **Test transmit paths into a dummy load.** Say in the pull request which radio and
  keying method you tested with, or that the change was tested only against a dummy
  `rigctld`.
- **`src/core` has no window.** Keep GTK out of it; anything there should be usable
  from `gtty-cli` and testable without a display.
- **Commit subjects are release notes.** The AppStream release entries are generated
  from commit subjects. Prefix them `feature:` or `fix:` when a user would care, and
  `test:`, `ci:`, `docs:`, `chore:`, `build:` or `style:` when they would not, and write
  the rest as a line a user could read in a software centre.

## Licence of contributions

GTTY is licensed GPL-3.0-or-later. By submitting a contribution you agree that it is
licensed under the same terms, and that you have the right to submit it. Code taken
from another project must carry a GPL-compatible licence and keep its attribution.
