// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// gtty-cli: command-line RTTY tools built on the gtty core.
//   gtty-cli encode "TEXT" out.wav [opts]     generate a WAV file: AFSK RTTY, or PSK, Olivia, Contestia or a CW test signal
//   gtty-cli decode in.wav [opts]             decode a recording
//   gtty-cli listen [opts]                    decode live audio to stdout
//   gtty-cli record out.wav [--seconds N]     capture live audio to a WAV file
//   gtty-cli channel in.wav out.wav [opts]    pass a recording through a simulated HF channel
//   gtty-cli devices                          list audio devices
//   gtty-cli rigs [filter]                    list Hamlib rig models
//   gtty-cli rig --model N --device DEV       show rig frequency / mode
//   gtty-cli --version                        show the version (git tag or commit)
// Options: --baud 45.45 --shift 170 --mark 2125 --reverse --rate 48000
//          --no-afc --no-atc --squelch Q (0..1, as the GUI slider) --in DEV --out DEV --usos/--no-usos --ustty
//          --start S --limit S (decode window) --quiet (stats only)
//          decoder knobs: --filter-bits F --window 0|1 --atc-tau S --bit-window F --afc-gain G
//                         --mode normal|selective|flutter --engines all --corr-edge F --corr-accept F
//          --iq [--center HZ]  treat a stereo file as I/Q baseband (SDR recording)
//          channel: --profile KEY (list: gtty-cli channel) --snr DB (in 3 kHz; omit for no noise) --seed N
//          --psk31 | --psk63 | --qpsk31 | --qpsk63 | --olivia T/BW | --contestia T/BW [--carrier HZ] [--lsb]
//                         encode / decode / listen: PSK, Olivia or Contestia (tones/bandwidth, as 8/250)
//                         instead of RTTY, at this audio frequency (1500): the PSK carrier, the middle of
//                         Olivia's tones. --lsb: as on the lower sideband (QPSK, Olivia and Contestia differ)
//          --cw [--tone HZ] [--wpm N]
//                         decode / listen: CW, the station at this pitch (700). encode: a test signal
//                         keyed at N words per minute (20); gtty itself does not transmit CW
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "core/audio/audio_engine.h"
#include "core/audio/wav_file.h"
#include "core/dsp/hf_channel.h"
#include "core/dsp/resampler.h"
#include "core/version.h"
#include "core/events.h"
#include "core/modem/cw.h"
#include "core/modem/olivia_modulator.h"
#include "core/modem/psk_modulator.h"
#include "core/modem/rtty_modulator.h"
#include "core/receiver.h"
#include "core/rig/rig_control.h"

#include <hamlib/rig.h>

using namespace gtty;

namespace {

struct Opts {
  RttyParams params;
  double rate = 48000;
  bool afc = true, atc = true;
  double squelch = 0;
  double filterBits = -1, atcTau = -1, bitWindow = -1, afcGain = -1;
  int window = -1;
  int mode = -1;              // preset for the matched-filter engines (0 normal, 1 selective, 2 flutter)
  bool allEngines = false;    // enable every engine, including the codec2 comparison decoder
  double corrEdge = -1, corrAccept = -1;
  std::string profile = "mid-moderate";   // channel
  double snr = 0;
  bool haveSnr = false;
  unsigned seed = 1;
  int inDev = -1, outDev = -1;
  std::string inName;         // --in given as a name (as `devices` prints it)
  int model = 1;
  std::string device;
  int baudRate = 0;
  double seconds = 10;
  double start = 0, limit = 0;   // decode window (seconds)
  bool debug = false;
  bool quiet = false;
  bool iq = false;        // treat a stereo file as I/Q baseband
  ModemMode modem = ModemMode::Rtty;   // decode / listen: PSK or Olivia instead of RTTY
  double carrier = 1500;  // PSK audio carrier, or the middle of Olivia's tones
  double cwTone = 700;    // CW: the pitch of the station to read
  double cwWpm = 20;      // CW encode: the speed of the test signal
  bool lsb = false;       // PSK, Olivia: the signal is, or is to be, as on the lower sideband
  double iqCenter = 0;    // audio frequency the baseband center is shifted to (0 = rate/4)
  std::vector<std::string> positional;
  std::string badOption;  // the first unrecognised --option, if any
};

Opts parse(int argc, char** argv) {
  Opts o;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--baud") o.params.baud = atof(next().c_str());
    else if (a == "--shift") o.params.shift = atof(next().c_str());
    else if (a == "--mark") o.params.markFreq = atof(next().c_str());
    else if (a == "--reverse") o.params.reverse = true;
    else if (a == "--stop") o.params.stopBits = atof(next().c_str());
    else if (a == "--rate") o.rate = atof(next().c_str());
    else if (a == "--no-afc") o.afc = false;
    else if (a == "--no-atc") o.atc = false;
    else if (a == "--squelch") o.squelch = atof(next().c_str());
    else if (a == "--filter-bits") o.filterBits = atof(next().c_str());
    else if (a == "--window") o.window = atoi(next().c_str());
    else if (a == "--atc-tau") o.atcTau = atof(next().c_str());
    else if (a == "--bit-window") o.bitWindow = atof(next().c_str());
    else if (a == "--afc-gain") o.afcGain = atof(next().c_str());
    else if (a == "--mode") { std::string m = next(); o.mode = m == "selective" ? 1 : m == "flutter" ? 2 : m == "normal" ? 0 : atoi(m.c_str()); }
    else if (a == "--engines") o.allEngines = next() == "all";
    else if (a == "--corr-edge") o.corrEdge = atof(next().c_str());
    else if (a == "--corr-accept") o.corrAccept = atof(next().c_str());
    else if (a == "--profile") o.profile = next();
    else if (a == "--snr") { o.snr = atof(next().c_str()); o.haveSnr = true; }
    else if (a == "--seed") o.seed = static_cast<unsigned>(atoi(next().c_str()));
    else if (a == "--usos") o.params.unshiftOnSpace = true;
    else if (a == "--no-usos") o.params.unshiftOnSpace = false;
    else if (a == "--ustty") o.params.variant = BaudotVariant::USTTY;
    else if (a == "--in") {
      std::string v = next();
      if (!v.empty() && v.find_first_not_of("0123456789") == std::string::npos) o.inDev = atoi(v.c_str());
      else o.inName = v;
    }
    else if (a == "--out") o.outDev = atoi(next().c_str());
    else if (a == "--model") o.model = atoi(next().c_str());
    else if (a == "--device") o.device = next();
    else if (a == "--serial-baud") o.baudRate = atoi(next().c_str());
    else if (a == "--seconds") o.seconds = atof(next().c_str());
    else if (a == "--debug") o.debug = true;
    else if (a == "--start") o.start = atof(next().c_str());
    else if (a == "--limit") o.limit = atof(next().c_str());
    else if (a == "--quiet") o.quiet = true;
    else if (a == "--iq") o.iq = true;
    else if (a == "--center") o.iqCenter = atof(next().c_str());
    else if (a == "--psk31") o.modem = ModemMode::Psk31;
    else if (a == "--psk63") o.modem = ModemMode::Psk63;
    else if (a == "--qpsk31") o.modem = ModemMode::Qpsk31;
    else if (a == "--qpsk63") o.modem = ModemMode::Qpsk63;
    else if (a == "--olivia" || a == "--contestia") {
      const std::string v = next();
      if (!modemFromName((a == "--olivia" ? "OLIVIA " : "CONTESTIA ") + v, o.modem) && o.badOption.empty()) o.badOption = a + " " + v;
    }
    else if (a == "--cw") o.modem = ModemMode::Cw;
    else if (a == "--tone") o.cwTone = atof(next().c_str());
    else if (a == "--wpm") o.cwWpm = atof(next().c_str());
    else if (a == "--lsb") o.lsb = true;
    else if (a == "--carrier") o.carrier = atof(next().c_str());
    // A mistyped option must not be taken for a file name ("No such file or directory").
    else if (a.size() > 1 && a[0] == '-' && !isdigit(static_cast<unsigned char>(a[1])) && a[1] != '.') {
      if (o.badOption.empty()) o.badOption = a;
    }
    else o.positional.push_back(a);
  }
  return o;
}

DemodConfig demodConfig(const Opts& o) {
  DemodConfig c;
  c.params = o.params;
  c.afc = o.afc;
  c.atc = o.atc;
  c.squelch = static_cast<float>(o.squelch);
  if (o.bitWindow > 0) c.bitWindow = o.bitWindow;
  if (o.afcGain > 0) c.afcGain = o.afcGain;
  if (o.corrEdge > 0) c.corrEdgeThreshold = o.corrEdge;
  if (o.corrAccept > 0) c.corrAcceptScore = o.corrAccept;
  return c;
}

// Switch the receiver to PSK, Olivia or CW when asked to.
void applyPsk(Receiver& rx, const Opts& o) {
  if (!isAudioMode(o.modem)) return;
  CwConfig cc = rx.cwConfig();
  cc.toneHz = o.cwTone;
  cc.afc = o.afc;
  cc.squelch = static_cast<float>(o.squelch);
  rx.configureCw(cc);
  PskConfig c = rx.pskConfig();
  c.carrierHz = o.carrier;
  c.afc = o.afc;
  c.squelch = static_cast<float>(o.squelch);
  rx.configurePsk(c);
  rx.setAudioReverse(o.lsb);
  rx.setMode(o.modem);
}

// Apply per-slot filter overrides after the bank has been configured.
void applyFilterOverrides(Receiver& rx, const Opts& o) {
  if (o.allEngines)   // run every engine; voting membership stays as configured (codec2 does not vote)
    for (size_t i = 0; i < rx.bank().size(); ++i) rx.setSlotEnabled(i, true, rx.bank().slot(i).votes);
  if (o.filterBits <= 0 && o.window < 0 && o.atcTau <= 0 && o.mode < 0) return;
  for (size_t i = 0; i < std::min<size_t>(2, rx.bank().size()); ++i) {   // matched-filter engines only
    rx.configureSlot(i, [&](DemodConfig& c) {
      if (o.mode >= 0) applyDecoderMode(c, static_cast<DecoderMode>(o.mode));
      if (o.filterBits > 0) c.filterLengthBits = o.filterBits;
      if (o.window >= 0) c.matchedWindow = o.window;
      if (o.atcTau > 0) c.atcTauSec = o.atcTau;
    });
  }
}

// PSK, Olivia or Contestia: the text as the transmitter sends it, with its preamble and
// postamble or its edge tones, between two stretches of silence.
std::vector<float> encodeAudioMode(const Opts& o, const std::string& text) {
  if (isCw(o.modem)) {   // a keyed tone, as the CW ID is made: something for the decoder to read
    const auto el = morseElements(text, o.cwWpm > 0 ? o.cwWpm : 20);
    CwTone tone;
    tone.prepare(el, o.rate, o.cwTone, 0.6f);
    std::vector<float> out(static_cast<size_t>(o.rate * 0.5), 0.f);
    const size_t at = out.size(), n = static_cast<size_t>(cwDuration(el) * o.rate) + 1;
    out.resize(at + n + static_cast<size_t>(o.rate * 0.5), 0.f);
    tone.generate(out.data() + at, n);
    return out;
  }
  PskModulator psk(o.rate);
  OliviaModulator olivia(o.rate);
  TextModulator* mod = &psk;
  if (isOlivia(o.modem)) {
    olivia.setParams({modemInfo(o.modem).tones, modemInfo(o.modem).bandwidthHz, isContestia(o.modem)});
    olivia.setReverse(o.lsb);
    mod = &olivia;
  } else {
    psk.setBaud(pskBaud(o.modem));
    psk.setQpsk(isQpsk(o.modem));
    psk.setReverse(o.lsb);
    psk.setPreamble(32);
  }
  mod->setCarrier(o.carrier);
  mod->setAmplitude(0.6f);
  mod->setIdleMode(TextModulator::Idle::Keepalive);
  for (unsigned char c : text) {
    if (c == '\n') mod->queueChar('\r');   // a line end goes out as CR LF, as from the window
    mod->queueChar(c);
  }
  std::vector<float> out(static_cast<size_t>(o.rate * 0.5), 0.f), buf(1024);
  auto run = [&] {
    mod->generate(buf.data(), buf.size());
    out.insert(out.end(), buf.begin(), buf.end());
  };
  do run(); while (mod->pending() > 0 || mod->sendingChar());
  if (mod == &psk) psk.queueCarrier(32);
  mod->setIdleMode(TextModulator::Idle::Silence);
  do run(); while (mod->busy());
  out.insert(out.end(), static_cast<size_t>(o.rate * 0.5), 0.f);
  return out;
}

int cmdEncode(const Opts& o) {
  if (o.positional.size() < 3) { std::cerr << "usage: encode TEXT out.wav\n"; return 2; }
  if (isAudioMode(o.modem)) {
    const std::vector<float> out = encodeAudioMode(o, o.positional[1]);
    std::string err;
    if (!writeWavFile(o.positional[2], out, o.rate, err)) { std::cerr << err << "\n"; return 1; }
    std::cout << "wrote " << o.positional[2] << " (" << modemModeName(o.modem) << ", " << out.size() / o.rate << " s)\n";
    return 0;
  }
  RttyModulator mod(o.rate, o.params);
  mod.setIdleMode(RttyModulator::Idle::Silence);
  mod.setAmplitude(0.6f);
  BaudotEncoder enc(o.params.variant);
  enc.setUnshiftOnSpace(o.params.unshiftOnSpace);
  for (int i = 0; i < 2; ++i) mod.queueCode(baudot::LTRS);
  for (uint8_t c : enc.encode(o.positional[1] + "\n")) mod.queueCode(c);
  mod.queueCode(baudot::LTRS);
  std::vector<float> out;
  std::vector<float> buf(1024);
  // lead-in silence
  out.assign(static_cast<size_t>(o.rate * 0.2), 0.f);
  while (mod.pending() > 0 || mod.busy()) {
    mod.generate(buf.data(), buf.size());
    out.insert(out.end(), buf.begin(), buf.end());
  }
  out.insert(out.end(), static_cast<size_t>(o.rate * 0.2), 0.f);
  std::string err;
  if (!writeWavFile(o.positional[2], out, o.rate, err)) { std::cerr << err << "\n"; return 1; }
  std::cout << "wrote " << o.positional[2] << " (" << out.size() / o.rate << " s)\n";
  return 0;
}

void drainText(EventQueue& q, std::vector<std::string>& perSlot) {
  Event e;
  while (q.pop(e)) {
    if (auto* t = std::get_if<RxTextEvent>(&e)) {
      if (t->slot >= static_cast<int>(perSlot.size())) perSlot.resize(t->slot + 1);
      perSlot[t->slot] += t->text;
    }
  }
}

int cmdDecode(const Opts& o) {
  if (o.positional.size() < 2) { std::cerr << "usage: decode in.wav\n"; return 2; }
  std::vector<float> samples;
  double rate = 0;
  std::string err;
  if (o.iq) {
    // Complex baseband (SDR recording): shift the center to an audio frequency and take the real part.
    std::vector<float> i, q;
    if (!readIqFile(o.positional[1], i, q, rate, err)) { std::cerr << err << "\n"; return 1; }
    double fc = o.iqCenter > 0 ? o.iqCenter : rate / 4.0 + rate / 2.0;
    // The complex baseband spans +-rate/2 around the center: upsample so the real
    // signal (center + rate/2) fits comfortably below the new Nyquist frequency.
    double outRate = std::max(rate, 2.5 * (fc + rate / 2.0));
    if (outRate > rate) {
      Resampler ri(rate, outRate, 0 /* SRC_SINC_BEST_QUALITY */), rq(rate, outRate, 0);
      std::vector<float> i2, q2;
      ri.process(i.data(), i.size(), i2);
      rq.process(q.data(), q.size(), q2);
      size_t n = std::min(i2.size(), q2.size());
      i2.resize(n); q2.resize(n);
      i.swap(i2); q.swap(q2);
      rate = outRate;
    }
    samples.resize(i.size());
    double ph = 0, inc = 2.0 * M_PI * fc / rate;
    float peak = 1e-9f;
    for (size_t n = 0; n < i.size(); ++n) {
      samples[n] = static_cast<float>(i[n] * std::cos(ph) - q[n] * std::sin(ph));
      peak = std::max(peak, std::fabs(samples[n]));
      ph += inc; if (ph > 2 * M_PI) ph -= 2 * M_PI;
    }
    for (auto& v : samples) v = v / peak * 0.8f;
    std::cerr << "I/Q input: center shifted to " << fc << " Hz at " << rate << " Hz sample rate (tones are relative to the center)\n";
  } else if (!readAudioFile(o.positional[1], samples, rate, err)) { std::cerr << err << "\n"; return 1; }
  if (o.start > 0) {
    size_t s0 = std::min(samples.size(), static_cast<size_t>(o.start * rate));
    samples.erase(samples.begin(), samples.begin() + s0);
  }
  if (o.limit > 0 && samples.size() > static_cast<size_t>(o.limit * rate)) samples.resize(static_cast<size_t>(o.limit * rate));
  EventQueue q;
  Receiver rx(nullptr, &q);
  rx.configure(demodConfig(o));
  applyFilterOverrides(rx, o);
  applyPsk(rx, o);
  size_t pos = 0;
  std::vector<std::string> text;
  while (pos < samples.size()) {
    size_t n = std::min<size_t>(4096, samples.size() - pos);
    rx.processSamples(samples.data() + pos, n, rate);
    pos += n;
    drainText(q, text);   // the queue keeps only the newest 10000 events; do not let text fall off the end
  }
  // Where the signal was and how good, before the decoder lets go of it.
  const DemodStatus last = rx.audioStatus();
  rx.finish();
  drainText(q, text);
  if (isAudioMode(o.modem)) {
    DemodStatus st = rx.audioStatus();
    st.afcOffsetHz = last.afcOffsetHz;
    st.quality = last.quality;
    std::cout << "== " << modemModeName(o.modem) << " (chars " << st.chars << ", AFC " << st.afcOffsetHz << " Hz, quality " << st.quality;
    if (isCw(o.modem)) std::cout << ", " << last.wpm << " WPM";
    std::cout << ") ==\n";
    const size_t slot = static_cast<size_t>(rx.primarySlot());
    if (slot < text.size() && !o.quiet) std::cout << text[slot] << "\n";
    return 0;
  }
  for (size_t i = 0; i < rx.bank().size(); ++i) {
    auto st = rx.bank().slot(i).demod->status();
    std::cout << "== " << rx.bank().slot(i).label << " (chars " << st.chars << ", framing errors "
              << st.framingErrors << ", AFC " << st.afcOffsetHz << " Hz) ==\n";
    if (i < text.size() && !o.quiet) std::cout << text[i] << "\n";
  }
  int v = rx.voteSlot();
  size_t voteChars = v < static_cast<int>(text.size()) ? text[v].size() : 0;
  std::cout << "== Vote (chars " << voteChars << ", framing errors 0, AFC 0 Hz) ==\n";
  if (v < static_cast<int>(text.size()) && !o.quiet) std::cout << text[v] << "\n";
  return 0;
}

// --in N opens PortAudio device N; --in NAME the device `devices` lists under that name,
// e.g. a sound server's "server:alsa_input...".
bool openCliInput(AudioEngine& engine, const Opts& o, std::string& err) {
  if (o.inName.empty()) return engine.openInput(o.inDev, o.rate, -1, err);
  const auto devices = AudioEngine::listDevices();
  const AudioDeviceInfo* d = findAudioDevice(devices, o.inName, true);
  if (!d) { err = "no input device named \"" + o.inName + "\" (see gtty-cli devices)"; return false; }
  return engine.openInput(d->index, o.rate, -1, err, d->serverNode);
}

int cmdListen(const Opts& o) {
  AudioEngine engine;
  std::string err;
  if (!openCliInput(engine, o, err)) { std::cerr << "audio: " << err << "\n"; return 1; }
  std::cerr << "listening at " << engine.inputRate() << " Hz; Ctrl-C to stop\n";
  EventQueue q;
  Receiver rx(&engine, &q);
  rx.configure(demodConfig(o));
  applyPsk(rx, o);
  rx.start();
  const size_t slot = isAudioMode(o.modem) ? static_cast<size_t>(rx.primarySlot()) : 0;
  std::vector<std::string> text;
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    text.clear();
    drainText(q, text);
    if (slot < text.size() && !text[slot].empty()) { std::cout << text[slot] << std::flush; }
  }
}

int cmdRecord(const Opts& o) {
  if (o.positional.size() < 2) { std::cerr << "usage: record out.wav [--in DEV] [--seconds N]\n"; return 2; }
  AudioEngine engine;
  std::string err;
  if (!openCliInput(engine, o, err)) { std::cerr << "audio: " << err << "\n"; return 1; }
  double rate = engine.inputRate();
  std::cerr << "recording " << o.seconds << " s at " << rate << " Hz\n";
  std::vector<float> all, buf(4096);
  auto t0 = std::chrono::steady_clock::now();
  while (std::chrono::steady_clock::now() - t0 < std::chrono::duration<double>(o.seconds)) {
    size_t n = engine.rxRing().pop(buf.data(), buf.size());
    if (n == 0) { std::this_thread::sleep_for(std::chrono::milliseconds(5)); continue; }
    all.insert(all.end(), buf.begin(), buf.begin() + n);
  }
  std::cerr << "captured " << all.size() << " samples (" << all.size() / rate << " s of audio in "
            << o.seconds << " s wall clock, " << engine.inputOverruns() << " overruns)\n";
  if (!writeWavFile(o.positional[1], all, rate, err)) { std::cerr << err << "\n"; return 1; }
  return 0;
}

// A recording through the two-path fading channel, then white noise for the wanted
// signal-to-noise ratio. The signal power is taken from the parts of the file that are
// not silent, so the ratio holds while the station is sending.
int cmdChannel(const Opts& o) {
  const HfChannelProfile* profile = findHfChannelProfile(o.profile);
  if (o.positional.size() < 3 || !profile) {
    std::cerr << "usage: channel in.wav out.wav [--profile KEY] [--snr DB] [--seed N]\nprofiles:\n";
    for (const auto& p : hfChannelProfiles())
      std::fprintf(stderr, "  %-15s %s (%.1f ms, %.1f Hz)\n", p.key, p.name, p.delayMs, p.dopplerHz);
    return 2;
  }
  std::vector<float> x;
  double rate = 0;
  std::string err;
  if (!readAudioFile(o.positional[1], x, rate, err)) { std::cerr << err << "\n"; return 1; }
  float peak = 0;
  for (float v : x) peak = std::max(peak, std::fabs(v));
  const size_t block = std::max<size_t>(1, static_cast<size_t>(rate / 100));
  double power = 0;
  size_t counted = 0;
  for (size_t i = 0; i + block <= x.size(); i += block) {
    double p = 0;
    for (size_t k = 0; k < block; ++k) p += x[i + k] * x[i + k];
    if (p / block > 1e-4 * peak * peak) { power += p; counted += block; }
  }
  if (counted == 0) { std::cerr << "the file is silent\n"; return 1; }
  power /= static_cast<double>(counted);
  std::vector<float> y = applyHfChannel(x, rate, *profile, o.seed);
  if (o.haveSnr) addWhiteNoise(y, rate, o.snr, o.seed + 1, power);
  float outPeak = 1e-9f;
  for (float v : y) outPeak = std::max(outPeak, std::fabs(v));
  if (outPeak > 0.95f) for (auto& v : y) v *= 0.95f / outPeak;   // fades up and noise must not clip
  if (!writeWavFile(o.positional[2], y, rate, err)) { std::cerr << err << "\n"; return 1; }
  std::cout << "wrote " << o.positional[2] << ": " << profile->name;
  if (o.haveSnr) std::cout << ", " << o.snr << " dB SNR in 3 kHz";
  std::cout << "\n";
  return 0;
}

int cmdDevices() {
  for (const auto& d : AudioEngine::listDevices()) {
    // The sound server's devices share PortAudio's "pipewire"/"pulse" index: pick them by name.
    if (d.serverNode.empty()) std::printf("%3d  ", d.index);
    else std::printf("  -  ");
    std::printf("%-50s %-10s in:%d out:%d %.0f Hz\n", d.name.c_str(), d.hostApi.c_str(),
                d.maxInputs, d.maxOutputs, d.defaultSampleRate);
    if (!d.inputKind.empty()) std::printf("       input:  %s\n", d.inputKind.c_str());
    if (!d.outputKind.empty()) std::printf("       output: %s\n", d.outputKind.c_str());
    if (!d.card.empty()) std::printf("       card:   %s\n", d.card.c_str());
    if (d.maxInputs > 0) std::printf("       shown as: %s\n", d.label(true).c_str());
    if (d.maxOutputs > 0) std::printf("       shown as: %s\n", d.label(false).c_str());
  }
  std::printf("default input %d, default output %d\n", AudioEngine::defaultInputDevice(),
              AudioEngine::defaultOutputDevice());
  return 0;
}

int cmdRigs(const Opts& o) {
  std::string filter = o.positional.size() > 1 ? o.positional[1] : "";
  for (auto& c : filter) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
  for (const auto& m : RigControl::listModels()) {
    std::string hay = m.mfg + " " + m.name;
    for (auto& c : hay) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    if (!filter.empty() && hay.find(filter) == std::string::npos) continue;
    std::printf("%5d  %-20s %-28s %-10s %s\n", m.model, m.mfg.c_str(), m.name.c_str(),
                m.version.c_str(), m.status.c_str());
  }
  return 0;
}

int cmdRig(const Opts& o) {
  RigControl rig;
  RigConfig c;
  c.model = o.model;
  c.device = o.device;
  c.baud = o.baudRate;
  c.pttType = "NONE";
  std::string err;
  if (o.debug) rig_set_debug(RIG_DEBUG_TRACE);
  if (!rig.open(c, err)) { std::cerr << err << "\n"; return 1; }
  std::this_thread::sleep_for(std::chrono::milliseconds(600));
  RigState s = rig.state();
  std::printf("freq %.0f Hz  mode %s  width %d  ptt %d  %s\n", s.freqHz, s.mode.c_str(), s.widthHz,
              s.ptt, s.error.c_str());
  return 0;
}

}  // namespace

#include "core/rig/tinyfsk_keyer.h"
#include <chrono>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

namespace {

const char* const kTinyFskUsage =
    "usage: gtty-cli tinyfsk <dev> --text STR [--baud 45|50|75] [--invert] [--abort]\n";

// Keys the transmitter the adapter is wired to: the text is asked for, never made up.
int gtty_run_tinyfsk_cli(int argc, char **argv) {
  if (argc < 3) {
    std::cerr << kTinyFskUsage;
    return 1;
  }
  std::string dev = argv[2];
  std::string text;
  double baud = 45.45;
  bool invert = false;
  bool do_abort = false;

  for (int i = 3; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--text" && i + 1 < argc) text = argv[++i];
    else if (a == "--baud" && i + 1 < argc) {
      std::string v = argv[++i];
      if (v == "45" || v == "45.45") baud = 45.45;
      else if (v == "50") baud = 50;
      else if (v == "75") baud = 75;
      else {
        std::cerr << "tinyfsk: --baud " << v << ": the adapter sends at 45 (45.45), 50 or 75 baud\n";
        return 1;
      }
    }
    else if (a == "--invert") invert = true;
    else if (a == "--abort") do_abort = true;
    else {
      std::cerr << "tinyfsk: unknown option " << a << "\n" << kTinyFskUsage;
      return 1;
    }
  }
  text = gtty::tinyFskText(text);
  if (text.empty()) {
    std::cerr << "tinyfsk: --text is needed: this transmits\n" << kTinyFskUsage;
    return 1;
  }

  gtty::RttyParams params;
  params.baud = baud;

  gtty::TinyFskKeyer keyer;
  std::string err;
  if (!keyer.open(dev, params, invert, err)) {
    std::cerr << "TinyFskKeyer::open failed: " << err << "\n";
    return 1;
  }
  auto report = [&keyer] {
    std::string e = keyer.takeError();
    if (!e.empty()) std::cerr << e << "\n";
  };
  // An adapter that resets when its port is opened takes a few seconds to start.
  while (!keyer.ready()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  report();
  if (keyer.failed()) return 1;

  size_t queued = 0;
  for (char ch : text) {
    if (keyer.sendChar(ch)) ++queued;
  }
  std::cout << "queued " << queued << " / " << text.size() << " characters\n";
  keyer.start();

  if (do_abort) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    keyer.abort();
    std::cout << "sent abort\n";
  } else {
    keyer.stop();
  }

  while (!keyer.failed() && (keyer.pending() > 0 || keyer.busy())) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  report();
  bool ok = !keyer.failed();
  keyer.close();
  return ok ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
  if (argc >= 2 && std::string(argv[1]) == "tinyfsk") return gtty_run_tinyfsk_cli(argc, argv);

  if (argc > 1 && (std::string(argv[1]) == "--version" || std::string(argv[1]) == "version")) {
    std::cout << "gtty-cli " << gtty::version() << "\n";
    return 0;
  }
  Opts o = parse(argc, argv);
  if (!o.badOption.empty()) {
    std::cerr << "gtty-cli: unknown option '" << o.badOption << "'\n";
    return 2;
  }
  if (o.positional.empty()) {
    std::cerr << "usage: gtty-cli encode|decode|listen|record|channel|devices|rigs|rig|tinyfsk [options] | --version\n";
    return 2;
  }
  const std::string& cmd = o.positional[0];
  if (cmd == "encode") return cmdEncode(o);
  if (cmd == "decode") return cmdDecode(o);
  if (cmd == "listen") return cmdListen(o);
  if (cmd == "devices") return cmdDevices();
  if (cmd == "record") return cmdRecord(o);
  if (cmd == "channel") return cmdChannel(o);
  if (cmd == "rigs") return cmdRigs(o);
  if (cmd == "rig") return cmdRig(o);
  std::cerr << "unknown command " << cmd << "\n";
  return 2;
}
