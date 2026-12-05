// PSK31 modulator: queues ASCII characters and generates BPSK at 31.25 baud, the phase
// reversals shaped with a cosine envelope so the signal stays 31 Hz wide. A reversal is
// a 0 and no reversal a 1; characters go out in Varicode with "00" between them.
// queueChar() may be called from one thread while generate() runs in the audio thread
// (lock-free).
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "core/ring_buffer.h"

namespace gtty {

class PskModulator {
 public:
  static constexpr double kBaud = 31.25;
  // What goes out while nothing is queued: nothing (the carrier ramps down), a steady
  // carrier (tune), or reversals (the idle of a transmission, which keeps the far end in step).
  enum class Idle { Silence, Carrier, Reversals };

  explicit PskModulator(double sampleRate = 48000.0);

  void setSampleRate(double fs) { fs_.store(fs); }
  void setCarrier(double hz) { carrier_.store(hz); }
  void setAmplitude(float a) { amplitude_.store(a); }
  void setIdleMode(Idle m) { idle_.store(static_cast<int>(m)); }
  // Phase reversals sent each time the carrier comes up from silence, before anything
  // queued: the far end needs them to find the symbol timing.
  void setPreamble(int symbols) { preamble_.store(symbols); }

  // Producer side.
  bool queueChar(unsigned char c) { return c < 128 && push(c); }
  // n symbols of steady carrier (a postamble).
  void queueCarrier(int n) { while (n-- > 0 && push(kCarrier)) {} }
  size_t pending() const { return queue_.size(); }
  // True while a queued character is going out (not during the idle pattern).
  bool sendingChar() const { return sendingChar_.load(); }
  void clearQueue() { queue_.clear(); }
  // Start from silence at the next generate(), whatever was going out.
  void restart() { restart_.store(true); }

  // Consumer (audio thread) side.
  void generate(float* out, size_t n);
  // True while anything is going out: a character, the idle pattern or a ramp.
  bool busy() const { return busy_.load(); }
  // Characters whose transmission has started, for echoing to the screen.
  size_t takeSentChars(uint8_t* out, size_t max) { return sent_.pop(out, max); }

 private:
  static constexpr uint8_t kCarrier = 0x80;   // queue entry: one symbol of steady carrier
  enum class Shape { Off, RampUp, Hold, Reverse, RampDown };

  bool push(uint8_t v) { return queue_.push(&v, 1) == 1; }
  int nextBit();        // 0, 1, or -1 when there is nothing to send
  void nextSymbol();

  std::atomic<double> fs_;
  std::atomic<double> carrier_{1500.0};
  std::atomic<float> amplitude_{0.5f};
  std::atomic<int> idle_{static_cast<int>(Idle::Silence)};
  std::atomic<int> preamble_{0};
  std::atomic<bool> busy_{false};
  std::atomic<bool> sendingChar_{false};
  std::atomic<bool> restart_{false};

  SpscRing<uint8_t> queue_{1 << 12};
  SpscRing<uint8_t> sent_{1 << 12};

  // Audio-thread state.
  Shape shape_ = Shape::Off;
  bool on_ = false;          // the carrier is up
  double sign_ = 1.0;        // its phase: +1 or -1
  double symRemain_ = 0;     // samples left in the current symbol (fractional)
  double symLen_ = 1;        // its length
  uint32_t bits_ = 0;        // the character being sent, with its "00"
  int bitsLeft_ = 0;
  int heldBit_ = -1;         // the bit waiting for the ramp up and the preamble to finish
  int preambleLeft_ = 0;
  double phase_ = 0;
};

}  // namespace gtty
