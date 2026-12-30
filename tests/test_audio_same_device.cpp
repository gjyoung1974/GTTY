// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Receiving and transmitting on one sound device: the input has to keep delivering after the
// output opens. On macOS it did not on devices where the two asked for different buffer sizes
// (issue #91, aggregate devices). This opens a real device, so it is opt-in:
//   GTTY_TEST_AUDIO_DEVICE="BlackHole 2ch" ctest -R test_audio_same_device
// with the name of a device that has inputs and outputs, as Preferences lists it.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#include "core/audio/audio_engine.h"
#include "check.h"

using namespace gtty;

// Samples the input delivers in one second, after throwing away what was waiting.
static size_t deliveredInOneSecond(AudioEngine& e) {
  std::vector<float> buf(1 << 17);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  e.rxRing().pop(buf.data(), buf.size());
  std::this_thread::sleep_for(std::chrono::seconds(1));
  return e.rxRing().pop(buf.data(), buf.size());
}

int main() {
  const char* name = std::getenv("GTTY_TEST_AUDIO_DEVICE");
  if (!name || !*name) { std::printf("SKIP: set GTTY_TEST_AUDIO_DEVICE to a device with inputs and outputs\n"); return 77; }
  auto devices = AudioEngine::listDevices();
  const AudioDeviceInfo* d = findAudioDevice(devices, name, true);
  if (!d || d->maxOutputs < 1) { std::printf("SKIP: no device \"%s\" with inputs and outputs\n", name); return 77; }

  AudioEngine e;
  std::string err;
  CHECK(e.openInput(d->index, 0, -1, err, d->serverNode));
  const size_t alone = deliveredInOneSecond(e);
  CHECK(alone > 0.9 * e.inputRate());

  // The order the main window opens them in: input, then output.
  CHECK(e.openOutput(d->index, 0, err, d->serverNode));
  CHECK(e.inputOpen());
  CHECK(e.outputOpen());
  CHECK(deliveredInOneSecond(e) > 0.9 * e.inputRate());

  // The output opened again while the input runs, as after a change in Preferences.
  CHECK(e.openOutput(d->index, 0, err, d->serverNode));
  CHECK(deliveredInOneSecond(e) > 0.9 * e.inputRate());

  // An output that fails to open leaves the input running.
  CHECK(!e.openOutput(d->index, 0, err, d->serverNode, d->maxOutputs));
  CHECK(e.inputOpen());
  CHECK(deliveredInOneSecond(e) > 0.9 * e.inputRate());

  // The other order: the output first, then the input.
  e.closeInput();
  CHECK(e.openOutput(d->index, 0, err, d->serverNode));
  CHECK(e.openInput(d->index, 0, -1, err, d->serverNode));
  CHECK(deliveredInOneSecond(e) > 0.9 * e.inputRate());
  CHECK_EQ(e.inputOverruns(), size_t{0});
  TEST_MAIN_END();
}
