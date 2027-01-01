# The cwsweep decoding engine

These files are the decoding core of [cwsweep](https://github.com/gjyoung1974/cw-sweep), a
multi-channel CW decoder and spotter by the author of gtty, taken at its commit `7e9bd9f`
(`src/core/` there): the STFT channelizer and noise blanker (`stft`), key-up/key-down
likelihoods and the fixed-lag Viterbi keyer (`keyer`), the timing estimator and the
run-length decoder (`decoder`), the soft-decision beam-search decoder (`softdecoder`), the
Morse tables (`morse`), the character language model (`lm`), callsign extraction
(`callsign`) and the engine that ties them together (`engine`). cwsweep's own README
describes how they work.

gtty uses them through `CwDemod` (`../cw_demod.h`), which prints the one station the
receiver is tuned to. Nothing else in gtty includes these headers. They keep cwsweep's
namespace (`cw`), file names and style, so that a later version can be dropped in.

Differences from cwsweep:

- each file has gtty's licence header (GPL-3.0-or-later; cwsweep is the same author's);
- `ChannelInfo::idleSec` (`engine.hpp`, `engine.cpp`): the time since the keyer last saw
  the key down on a channel, from which `CwDemod` ends a line when a station stops;
- `Engine::detect` (`engine.cpp`): a signal also counts as keyed when its key-down level
  is 10 dB over its own floor, not only when that floor is near the band's. Behind a
  receiver's AGC a strong station's gaps are noisier than the band is while it keys, and
  it was taken for a carrier and not read.

Not taken: `synth` (cwsweep's test signal generator; gtty's tests key their signals with
`CwTone`) and everything under `app/` (the sources, telnet server and PSK Reporter client).
The engine's spots and its line output are unused here.
