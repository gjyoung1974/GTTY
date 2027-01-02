// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/net/fldigi_rpc.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <stdexcept>

#include "core/log/adif.h"
#include "core/log/logbook.h"
#include "core/rig/rig_control.h"
#include "core/transmitter.h"
#include "core/version.h"

namespace gtty {

std::string loggerTxInhibitReason(const TxConfig& tx, bool ownsPttLine, bool outputOpen,
                                  bool catEnabled, bool catOpen) {
  if (catEnabled || catOpen)
    return "Logger TX refused: disable and close GTTY CAT control; logger must be the only CAT owner";
  if (!tx.txMode.empty())
    return "Logger TX refused: clear Rig mode on TX; logger owns CAT mode";
  if (tx.method == TxConfig::Method::CatText)
    return "Logger TX refused: CAT text keying is not allowed; logger owns CAT";
  const bool tinyPtt = tx.method == TxConfig::Method::TinyFsk && tx.tinyfskPtt;
  if (tx.pttViaRig && !tinyPtt && !ownsPttLine)
    return "Logger TX refused: rig/CAT PTT may use CAT; configure a separate GTTY DTR/RTS PTT port or TinyFSK PTT";
  if (!tinyPtt && !ownsPttLine)
    return "Logger TX refused: GTTY must control PTT (separate DTR/RTS port or TinyFSK PTT), not VOX/external PTT";
  if (tx.method == TxConfig::Method::Afsk && !outputOpen)
    return "Logger TX refused: AFSK audio output device is not open";
  return {};
}

namespace {
std::string upperCase(std::string s) {
  for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}
}  // namespace

const std::vector<std::string>& FldigiRpc::methods() {
  static const std::vector<std::string> k = {
      "system.listMethods", "system.methodHelp", "system.methodSignature", "fldigi.name", "fldigi.version",
      "fldigi.version_struct", "fldigi.name_version", "fldigi.list", "fldigi.terminate",
      "modem.get_name", "modem.get_mode", "modem.get_submode", "modem.get_names", "modem.set_by_name", "modem.get_id", "modem.get_carrier",
      "modem.set_carrier", "modem.inc_carrier", "modem.get_afc_search_range", "modem.get_bandwidth",
      "main.get_frequency", "main.set_frequency", "main.inc_frequency", "main.get_trx_status", "main.get_trx_state",
      "main.tx", "main.rx", "main.abort", "main.tune", "main.get_afc", "main.set_afc", "main.toggle_afc",
      "main.get_squelch", "main.set_squelch", "main.toggle_squelch", "main.get_squelch_level",
      "main.set_squelch_level", "main.get_reverse", "main.set_reverse", "main.toggle_reverse",
      "main.get_sideband", "main.set_sideband", "main.run_macro", "main.get_max_macro_id", "main.get_status1",
      "main.get_status2", "main.get_lock", "main.set_lock", "main.get_rsid", "main.set_rsid",
      "text.get_rx_length", "text.get_rx", "text.clear_rx", "text.add_tx", "text.add_tx_bytes", "text.clear_tx",
      "gtty.get_contest_clicks", "gtty.transmit_text", "gtty.live_start", "gtty.live_append", "gtty.live_end",
      "log.get_call", "log.set_call", "log.get_name", "log.set_name", "log.get_rst_in", "log.set_rst_in",
      "log.get_rst_out", "log.set_rst_out", "log.get_exchange", "log.set_exchange", "log.get_serial_number",
      "log.set_serial_number", "log.get_serial_number_sent", "log.get_frequency", "log.get_date_on", "log.get_date_off", "log.get_time_on",
      "log.get_time_off", "log.get_band", "log.get_locator", "log.set_locator", "log.get_qth", "log.set_qth",
      "log.get_country", "log.get_province", "log.get_state", "log.get_az", "log.get_notes", "log.set_notes",
      "log.clear",
      "rig.get_name", "rig.set_name", "rig.get_frequency", "rig.set_frequency", "rig.get_modes", "rig.set_modes",
      "rig.get_mode", "rig.set_mode", "rig.get_bandwidths", "rig.set_bandwidths", "rig.get_bandwidth",
      "rig.set_bandwidth", "rig.take_control", "rig.release_control", "rig.get_notch", "rig.set_notch",
      "spot.get_auto", "spot.set_auto", "spot.toggle_auto", "spot.pskrep.get_count"};
  return k;
}

void FldigiRpc::releaseLive() {
  live_ = Live::None;
  liveContext_.clear();
  liveEmptySince_.reset();
  host_.releaseLiveHold();
}

void FldigiRpc::pollLive() {
  if (live_ == Live::None) return;
  if (host_.loggerTxContext() != liveContext_) {
    releaseLive();
    host_.abortTx();
    return;
  }
  if (!host_.transmitting()) { releaseLive(); return; }
  const auto now = now_();
  if (host_.mode() != ModemMode::Rtty || !host_.loggerTxInhibitReason().empty() ||
      now - liveStarted_ >= liveTxLimit) {
    releaseLive();
    host_.abortTx();
    return;
  }
  if (live_ != Live::Sending) return;
  if (host_.txStopping()) { releaseLive(); return; }
  if (host_.pendingTx() > 0 || host_.hasUnsentTx()) {
    liveEmptySince_.reset();
  } else if (!liveEmptySince_) {
    liveEmptySince_ = now;
  } else if (now - *liveEmptySince_ >= liveIdleLimit) {
    releaseLive();
    host_.abortTx();
  }
}

xmlrpc::Value FldigiRpc::call(const std::string& m, const std::vector<xmlrpc::Value>& p) {
  using V = xmlrpc::Value;
  using F = FldigiHost::Field;
  FldigiHost& h = host_;
  auto arg = [&](size_t i) -> const V& { static const V none; return i < p.size() ? p[i] : none; };
  auto hz = [](double v) { return V::integer(static_cast<int64_t>(std::lround(v))); };
  pollLive();
  if (live_ != Live::None &&
      (m == "main.tx" || m == "main.run_macro" || m == "text.add_tx" ||
       m == "text.add_tx_bytes" || m == "text.clear_tx"))
    throw std::runtime_error("Live TX session owns the transmitter and TX buffer");

  if (m == "system.listMethods") {
    std::vector<V> v;
    for (const auto& name : methods()) v.push_back(V::string(name));
    return V::array(std::move(v));
  }
  if (m == "system.methodHelp") return V::string("gtty: fldigi-compatible method");
  if (m == "system.methodSignature") return V::array({V::string("undef")});
  if (m == "fldigi.name") return V::string("gtty");
  if (m == "fldigi.version") return V::string(gtty::version());
  if (m == "fldigi.name_version") return V::string(std::string("gtty ") + gtty::version());
  if (m == "fldigi.version_struct") {
    int maj = 0, min = 0, pat = 0;
    std::sscanf(gtty::version(), "%d.%d.%d", &maj, &min, &pat);
    return V::strct({{"major", V::integer(maj)}, {"minor", V::integer(min)}, {"patch", V::integer(pat)}});
  }
  if (m == "fldigi.list") {
    std::vector<V> v;
    for (const auto& name : methods())
      v.push_back(V::strct({{"name", V::string(name)}, {"signature", V::string("undef")}, {"help", V::string("")}}));
    return V::array(std::move(v));
  }
  if (m == "fldigi.terminate") return V::nil();
  if (m == "gtty.get_contest_clicks") return V::string(h.contestClicks(arg(0).asString()));
  if (m == "gtty.transmit_text" || m == "gtty.live_start" || m == "gtty.live_append") {
    if (p.size() != 1 || arg(0).type != V::Type::String || arg(0).s.empty())
      throw std::runtime_error("Expected non-empty transmit text");
    if (arg(0).s.find('\0') != std::string::npos) throw std::runtime_error("Text contains a NUL byte");
    if (h.mode() != ModemMode::Rtty) throw std::runtime_error("Modem is not in RTTY mode");
    // The logger owns CAT in a live session only. gtty.transmit_text keeps what it had
    // when it was released: gtty may hold the rig, and PTT may be the rig's or VOX.
    if (m != "gtty.transmit_text") {
      const auto inhibited = h.loggerTxInhibitReason();
      if (!inhibited.empty()) throw std::runtime_error(inhibited);
    }
    if (m == "gtty.live_append") {
      if (live_ != Live::Sending || !h.transmitting() || h.txStopping())
        throw std::runtime_error("No active live RTTY transmission");
      h.appendLiveText(arg(0).s);
      liveEmptySince_.reset();
      return V::nil();
    }
    if (live_ != Live::None || h.transmitting() || h.hasUnsentTx())
      throw std::runtime_error("Transmitter or TX buffer is busy");
    if (m == "gtty.live_start") {
      liveStarted_ = now_();
      liveEmptySince_.reset();
      liveContext_ = h.loggerTxContext();
      try {
        h.startLiveText(arg(0).s);
        if (!h.transmitting() || h.txStopping())
          throw std::runtime_error("Could not start live transmitter; do not retry automatically");
        live_ = Live::Sending;
      } catch (...) {
        releaseLive();
        h.abortTx();
        throw;
      }
    } else {
      try {
        h.transmitContestText(arg(0).s);
        if (!h.transmitting() || h.txStopping())
          throw std::runtime_error("Could not start transmitter; do not retry automatically");
      } catch (...) {
        h.abortTx();
        throw;
      }
    }
    return V::nil();
  }
  if (m == "gtty.live_end") {
    if (!p.empty()) throw std::runtime_error("Expected no arguments");
    if (live_ != Live::Sending || !h.transmitting() || h.txStopping())
      throw std::runtime_error("No active live RTTY transmission");
    h.endLiveText();
    live_ = Live::Draining;
    return V::nil();
  }

  // The modem by fldigi's names: RTTY, BPSK31, BPSK63, OLIVIA-8/250 ... get_mode and get_submode are ADIF's.
  const ModemMode mode = h.mode();
  if (m == "modem.get_name") return V::string(fldigiModemName(mode));
  if (m == "modem.get_mode" || m == "modem.get_submode") {
    std::string adif, submode;
    adifMode(modemModeName(mode), adif, submode);
    return V::string(m == "modem.get_mode" ? adif : submode);
  }
  if (m == "modem.get_names") {
    std::vector<V> names;
    for (const auto& i : kModemTable) names.push_back(V::string(i.fldigiName));
    return V::array(std::move(names));
  }
  if (m == "modem.set_by_name") {   // returns the name it had
    const std::string old = fldigiModemName(mode);
    ModemMode want;
    if (!modemFromName(arg(0).asString(), want)) throw std::runtime_error("No such modem: " + arg(0).asString());
    h.setMode(want);
    return V::string(old);
  }
  if (m == "modem.get_id") return V::integer(modemInfo(mode).fldigiId);
  if (m == "modem.get_bandwidth") return V::integer(static_cast<int>(isAudioMode(mode) ? modemWidthHz(mode) : h.rttyShiftHz()));
  if (m == "modem.get_afc_search_range") return V::integer(static_cast<int>(h.afcRangeHz()));
  if (m == "modem.get_carrier") return hz(h.carrierHz(true));
  if (m == "modem.set_carrier" || m == "modem.inc_carrier") {
    h.setCarrier(m == "modem.inc_carrier" ? h.carrierHz(false) + arg(0).asDouble() : arg(0).asDouble());
    return hz(h.carrierHz(false));
  }

  if (m == "main.get_frequency" || m == "rig.get_frequency") return V::number(h.dialHz());
  if (m == "main.set_frequency" || m == "rig.set_frequency") { const double old = h.dialHz(); h.setDial(arg(0).asDouble()); return V::number(old); }
  if (m == "main.inc_frequency") { h.setDial(h.dialHz() + arg(0).asDouble()); return V::number(h.dialHz()); }
  if (m == "main.get_trx_status") return V::string(h.transmitting() ? "tx" : "rx");
  if (m == "main.get_trx_state") return V::string(h.transmitting() ? "TX" : "RX");
  if (m == "main.tx") { h.startTx(); return V::nil(); }
  if (m == "main.rx") { releaseLive(); h.stopTx(); return V::nil(); }
  if (m == "main.abort") { releaseLive(); h.abortTx(); return V::nil(); }
  if (m == "main.tune") return V::nil();
  if (m == "main.get_afc") return V::boolean(h.afc());
  if (m == "main.set_afc" || m == "main.toggle_afc") {
    const bool old = h.afc();
    h.setAfc(m == "main.toggle_afc" ? !old : arg(0).asBool());
    return V::boolean(old);
  }
  if (m == "main.get_squelch") return V::boolean(h.squelch() > 0);
  if (m == "main.set_squelch" || m == "main.toggle_squelch") {
    const double level = h.squelch();
    const bool old = level > 0, on = m == "main.toggle_squelch" ? !old : arg(0).asBool();
    h.setSquelch(on ? (old ? level : 0.5) : 0.0);
    return V::boolean(old);
  }
  if (m == "main.get_squelch_level") return V::number(h.squelch() * 100.0);
  if (m == "main.set_squelch_level") {
    const double old = h.squelch() * 100.0;
    h.setSquelch(std::clamp(arg(0).asDouble() / 100.0, 0.0, 1.0));
    return V::number(old);
  }
  if (m == "main.get_reverse") return V::boolean(h.reverse());
  if (m == "main.set_reverse" || m == "main.toggle_reverse") {
    const bool old = h.reverse();
    h.setReverse(m == "main.toggle_reverse" ? !old : arg(0).asBool());
    return V::boolean(old);
  }
  if (m == "main.get_sideband") return V::string(h.upperSideband() ? "USB" : "LSB");
  if (m == "main.set_sideband") return V::nil();
  if (m == "main.run_macro") { h.runMacro(static_cast<int>(arg(0).asInt())); return V::nil(); }
  if (m == "main.get_max_macro_id") return V::integer(static_cast<int64_t>(h.macroCount()) - 1);
  if (m == "main.get_status1" || m == "main.get_status2") return V::string("");
  if (m == "main.get_lock" || m == "main.get_rsid") return V::boolean(false);
  if (m == "main.set_lock" || m == "main.set_rsid") return V::boolean(false);

  if (m == "text.get_rx_length") return V::integer(static_cast<int64_t>(h.rxText().size()));
  if (m == "text.get_rx") {
    const std::string& rx = h.rxText();
    const int64_t size = static_cast<int64_t>(rx.size());
    int64_t start = std::clamp<int64_t>(arg(0).asInt(), 0, size), len = arg(1).asInt();
    if (len < 0 || len > size - start) len = size - start;
    return V::base64(rx.substr(static_cast<size_t>(start), static_cast<size_t>(len)));
  }
  if (m == "text.clear_rx") { h.clearRx(); return V::nil(); }
  if (m == "text.add_tx" || m == "text.add_tx_bytes") { h.addTx(arg(0).asString()); return V::nil(); }
  if (m == "text.clear_tx") { h.clearTx(); return V::nil(); }

  if (m == "log.get_call") return V::string(h.field(F::Call));
  if (m == "log.set_call") { h.setField(F::Call, upperCase(arg(0).asString())); return V::nil(); }
  if (m == "log.get_name") return V::string(h.field(F::Name));
  if (m == "log.set_name") { h.setField(F::Name, arg(0).asString()); return V::nil(); }
  if (m == "log.get_rst_in") return V::string(h.field(F::RstIn));
  if (m == "log.set_rst_in") { h.setField(F::RstIn, arg(0).asString()); return V::nil(); }
  if (m == "log.get_rst_out") return V::string(h.field(F::RstOut));
  if (m == "log.set_rst_out") { h.setField(F::RstOut, arg(0).asString()); return V::nil(); }
  if (m == "log.get_exchange") return V::string(h.field(F::Exchange));
  if (m == "log.set_exchange") { h.setField(F::Exchange, arg(0).asString()); return V::nil(); }
  if (m == "log.get_serial_number" || m == "log.get_serial_number_sent") {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%03d", h.serial());
    return V::string(buf);
  }
  if (m == "log.set_serial_number") { h.setSerial(static_cast<int>(std::lround(arg(0).asDouble()))); return V::nil(); }
  // The Frequency field of fldigi's log row: the frequency of the station being received
  // (its mark, or its carrier), not the dial, as text in kHz. TLF takes it for the rig's
  // frequency and CQRLOG logs it.
  if (m == "log.get_frequency") {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3f", h.signalHz() / 1000.0);
    return V::string(buf);
  }
  if (m == "log.get_date_on" || m == "log.get_date_off") {   // YYYYMMDD
    const std::string now = Logbook::nowUtc();
    return V::string(now.substr(0, 4) + now.substr(5, 2) + now.substr(8, 2));
  }
  if (m == "log.get_time_on" || m == "log.get_time_off") {   // HHMM
    const std::string now = Logbook::nowUtc();
    return V::string(now.substr(11, 2) + now.substr(14, 2));
  }
  if (m == "log.get_band") return V::string(bandForFrequency(h.dialHz()));
  if (m == "log.get_locator") return V::string(h.field(F::Locator));
  if (m == "log.set_locator") { h.setField(F::Locator, arg(0).asString()); return V::nil(); }
  if (m == "log.get_qth") return V::string(h.field(F::Qth));
  if (m == "log.set_qth") { h.setField(F::Qth, arg(0).asString()); return V::nil(); }
  if (m == "log.get_country" || m == "log.get_province" || m == "log.get_state" || m == "log.get_az" || m == "log.get_notes") return V::string("");
  if (m == "log.set_notes") return V::nil();
  if (m == "log.clear") { h.clearLog(); return V::nil(); }

  if (m == "rig.get_name") return V::string(rigName_.empty() ? h.rigName() : rigName_);
  if (m == "rig.set_name") { rigName_ = arg(0).asString(); return V::nil(); }
  if (m == "rig.get_modes") return V::array({V::string("RTTY"), V::string("RTTYR"), V::string("USB"), V::string("LSB"), V::string("PKTUSB"), V::string("PKTLSB")});
  if (m == "rig.set_modes" || m == "rig.set_bandwidths" || m == "rig.set_bandwidth") return V::nil();
  if (m == "rig.get_mode") return V::string(h.rigMode());
  if (m == "rig.set_mode") { h.setRigMode(arg(0).asString()); return V::nil(); }
  if (m == "rig.get_bandwidths") return V::array({});
  if (m == "rig.get_bandwidth") return V::string(h.rigBandwidthHz() > 0 ? std::to_string(h.rigBandwidthHz()) : "");
  if (m == "rig.take_control" || m == "rig.release_control") return V::nil();
  if (m == "rig.get_notch") return V::integer(static_cast<int64_t>(h.notchHz()));
  if (m == "rig.set_notch") { h.setNotch(std::max(0.0, arg(0).asDouble())); return V::nil(); }
  if (m == "spot.get_auto") return V::boolean(false);
  if (m == "spot.set_auto" || m == "spot.toggle_auto") return V::boolean(false);
  if (m == "spot.pskrep.get_count") return V::integer(0);

  throw std::runtime_error("unknown method " + m);
}

}  // namespace gtty
