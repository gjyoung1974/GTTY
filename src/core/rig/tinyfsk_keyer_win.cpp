#include "core/rig/tinyfsk_keyer.h"

namespace gtty {

TinyFskKeyer::~TinyFskKeyer() { close(); }

bool TinyFskKeyer::open(const std::string&, const RttyParams&, bool, std::string& err) {
  err = "TinyFSK is not yet supported on Windows";
  return false;
}

void TinyFskKeyer::close() {}
void TinyFskKeyer::setParams(const RttyParams&, bool) {}
void TinyFskKeyer::start() {}
void TinyFskKeyer::stop() {}
void TinyFskKeyer::abort() {}

}  // namespace gtty
