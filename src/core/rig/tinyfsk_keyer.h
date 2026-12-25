// FSK keying and hardware PTT through a TinyFSK v1.1.0 adapter (9600 8N1).
// Protocol: '[' starts TX, ']' ends TX, '\\' aborts TX, '~4'/'~5'/'~7' set
// baud (45.45/50/75), and '~0'/'~1' set mark/space polarity.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>

#include "core/ring_buffer.h"
#include "core/rtty_params.h"

namespace gtty {

class TinyFskKeyer {
 public:
  TinyFskKeyer() = default;
  ~TinyFskKeyer();
  TinyFskKeyer(const TinyFskKeyer&) = delete;
  TinyFskKeyer& operator=(const TinyFskKeyer&) = delete;

  bool open(const std::string& device, const RttyParams& p, bool invert, std::string& err);
  void close();
  bool isOpen() const { return fd_ >= 0; }
  void setParams(const RttyParams& p, bool invert);

  void start();          // sends '['
  void stop();           // finishes queued bytes, sends ']'
  void abort();          // clears queue, sends '\\'
  bool active() const { return active_.load(); }
  bool busy() const { return busy_.load(); }

  bool sendChar(char c) {
    auto b = static_cast<uint8_t>(c);
    return queue_.push(&b, 1) == 1;
  }
  size_t pending() const { return queue_.size(); }
  void clearQueue() { queue_.clear(); }

  std::function<void(char)> onCharSent;  // from the keyer thread

 private:
  void loop();
  void syncParamsLocked(int baud, bool invert);

  int fd_ = -1;
  std::thread thread_;
  std::atomic<bool> run_{false};
  std::atomic<bool> active_{false};
  std::atomic<bool> busy_{false};
  std::atomic<bool> abortReq_{false};

  std::atomic<int> reqBaud_{45};
  std::atomic<bool> reqInvert_{false};
  std::atomic<int> paramsVersion_{0};

  bool syncedValid_ = false;
  int syncedBaud_ = -1;
  bool syncedInvert_ = false;

  SpscRing<uint8_t> queue_{1 << 12};
};

}  // namespace gtty
