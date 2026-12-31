# FSK modem from horusdemodlib

The 2FSK/4FSK demodulator behind gtty's "codec2" comparison engine
(`../codec2_demod.cpp`). It was written for codec2 by David Rowe and
Brady O'Brien. codec2 2.0.0 removed it, so gtty no longer takes it from
libcodec2 and builds this copy instead.

- Source: <https://github.com/projecthorus/horusdemodlib>, `src/`, commit
  `8cc43de5567ce82132d46c5e37897f9bcc09a755` (2026-07-30).
- Licence: LGPL 2.1 (`LICENSE`); `kiss_fft*` and `_kiss_fft_guts.h` are
  Mark Borgerding's, under the BSD licence in their headers.
- Files: `fsk.c`, `fsk.h` and what they include. `modem_probe.h` and
  `modem_stats.h` are headers only; no probe or statistics code is built.

## Changed from upstream

Two changes, both in `fsk.c`:

- `fsk_destroy()` frees `Sf`, which horusdemodlib leaks (4 kB each time the
  engine is configured anew); codec2 1.x frees it.
- Under `GTTY_FSK_TONE_MAGNITUDES` (which the build defines), with two tones
  `fsk_demod_sd()` writes the level of each tone, an M x Nsym array as
  codec2's version of the function does, where horusdemodlib writes one
  value a symbol, their difference. gtty normalises the two levels itself
  and shows them on the scope.

This copy is a stopgap: see "The codec2 engine" in `docs/TODO.md`.
