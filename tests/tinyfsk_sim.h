// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// A TinyFSK adapter on the master side of a pseudo-terminal: the TinyFSK 1.1.0 sketch
// (K0SM) run on a simulated clock, with a receiver on its FSK pin.
//
// The sketch's own functions are below under its own names, line for line: loop(),
// processHalfBit(), getNextSendChar(), setPTT() and the rest. Around them is what the
// board gives it:
//   - the UART: a receive buffer of 63 that overflows, bytes arriving at 9600 baud, a
//     transmit buffer of 64 that Serial.write() waits on, bytes leaving at 9600 baud;
//   - Timer1, which sets a flag every half bit, and only a flag: a loop that stands still
//     (delay(), a long print, an EEPROM write) loses the ticks in between;
//   - the EEPROM (two bytes, optionally a file) and its 3.3 ms a write;
//   - the two pins. Every change of the FSK pin while PTT is keyed is kept, and an
//     asynchronous receiver reads the characters back from it as a radio and a printer
//     would: that is `decoded`, where `text` is only what the sketch took from its buffer;
//   - the boot loader, deaf for a while after a reset, and optionally the reset itself
//     each time the port is opened (an Arduino's DTR).
//
// What is not here: the levels and rise times of real pins, a USB serial chip's own
// buffering and latency, and anything the AVR does with memory the sketch writes outside
// its arrays (the send buffer's counter is a byte and wraps at 256: counted, see
// `bufferWraps`).
//
// The adapter's clock runs `speedup` times faster than the real one; the boot loader's
// time is real time.
#pragma once
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class TinyFskSim {
 public:
  struct Options {
    double speedup = 10;       // the adapter's clock runs this many times faster
    int bootMs = 100;          // real time in the boot loader, deaf, before the banner
    bool silent = false;       // prints nothing at all: no banner, no echo, no "cmd:"
    int wireBaud = 9600;       // bytes reach the UART at this speed; 0: all at once, as a
                               // pty delivers them, which is harder on the buffer
    bool resetOnOpen = false;  // the board resets each time the port is opened (Linux)
    bool radioMarkHigh = true; // the level the radio on the FSK pin takes as mark
    bool logCodes = false;     // onLog gets every code keyed, not only the summaries
    std::string eepromPath;    // the two EEPROM bytes are kept in this file
  };
  // What the adapter did, for the test to read.
  struct Seen {
    std::string text;          // the characters the sketch took from its buffer, as ASCII
    std::string decoded;       // what a receiver on the FSK pin printed (US-TTY figures)
    std::string decodedUsos;   // the same receiver, unshifting on space
    int codes = 0;             // Baudot codes keyed, shifts and idles included
    int rxCodes = 0;           // codes the receiver framed
    int idles = 0;             // of the codes keyed, idles with nothing to send
    int framingErrors = 0;     // codes the receiver found no stop bit after
    int cutShort = 0;          // codes PTT dropped in the middle of
    bool ptt = false;
    int keyed = 0;             // times PTT went on
    int aborts = 0;            // '\\' received
    int overflows = 0;         // bytes lost because the serial buffer was full
    int lostInBoot = 0;        // bytes written to it while it was in the boot loader
    int bufferWraps = 0;       // times the send buffer's counter wrapped: 256 characters gone
    int badLookups = 0;        // bytes over 126, past the end of the sketch's table
    int eepromWrites = 0;
    int commands = 0;          // '~' commands answered
    int resets = 0;
    double baud = 45.45;
    bool markHigh = true;      // a blank EEPROM
    double leadMs = 0;         // PTT on to the first start bit, the last time
    double minStartBits = 0;   // the shortest start bit keyed, in bits (0: none yet)
    double minStopBits = 0;    // the shortest stop the receiver saw between two codes
    std::chrono::steady_clock::time_point pttOffAt{};
  };

  // Both are called from the adapter's thread; set them before open().
  // What happened, at the adapter's time in seconds.
  std::function<void(double, const std::string&)> onLog;
  // The pins after a change, at the adapter's time in microseconds: PTT, and whether the
  // radio takes the FSK pin as mark.
  std::function<void(int64_t, bool, bool)> onPin;

  explicit TinyFskSim(Options o) : opt_(o) {}
  TinyFskSim() : TinyFskSim(Options{}) {}
  ~TinyFskSim() { close(); }

  // False where there are no pseudo-terminals.
  bool open() {
    master_ = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (master_ < 0 || grantpt(master_) != 0 || unlockpt(master_) != 0) return false;
    device_ = ptsname(master_);
    // Raw from the start: the line discipline would echo the banner back.
    slave_ = ::open(device_.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (slave_ < 0) return false;
    termios tio{};
    tcgetattr(slave_, &tio);
    cfmakeraw(&tio);
    tcsetattr(slave_, TCSANOW, &tio);
    if (opt_.resetOnOpen) {
      // Not held open: the master then shows a hangup until somebody opens the port.
      ::close(slave_);
      slave_ = -1;
      portOpen_ = false;
    }
    if (!opt_.eepromPath.empty()) {
      if (FILE* f = std::fopen(opt_.eepromPath.c_str(), "rb")) {
        (void)!std::fread(eeprom_, 1, sizeof eeprom_, f);
        std::fclose(f);
      }
    }
    epoch_ = Clock::now();
    reset();
    seen_.resets = 0;
    run_ = true;
    thread_ = std::thread([this] { pump(); });
    return true;
  }
  void close() {
    if (run_.exchange(false) && thread_.joinable()) thread_.join();
    if (slave_ >= 0) ::close(slave_);
    if (master_ >= 0) ::close(master_);
    slave_ = master_ = -1;
  }
  // The cable pulled: the port fails for whoever has it open.
  void unplug() { close(); }

  const std::string& device() const { return device_; }
  Seen seen() const { std::lock_guard<std::mutex> lk(mu_); return seen_; }

 private:
  using Clock = std::chrono::steady_clock;
  using Us = int64_t;   // the adapter's time, microseconds

  // ---------------------------------------------------------------- the sketch's constants
  static constexpr int FSK_PIN = 11, PTT_PIN = 13;
  static constexpr bool LOW = false, HIGH = true;
  static constexpr int EE_SPEED_ADDR = 0, EE_POLARITY_ADDR = 1;
  static constexpr int LTRS_SHIFT = 0x1F, FIGS_SHIFT = 0x1B, SHIFT_UNKNOWN = 0;
  static constexpr int ASCII_NULL = 0x00, ASCII_LF = 0x0A, ASCII_CR = 0x0D;
  static constexpr int SEND_BUFFER_SIZE = 500;
  static constexpr int TX_END_FLAG = 0xFF;
  static constexpr int START_BIT_POS = -1, STOP_BIT_POS = 5;
  static constexpr uint8_t TX_ON = '[', TX_END = ']', TX_ABORT = '\\';
  static constexpr uint8_t COMMAND_ESCAPE = '~', COMMAND_POLARITY_MARK_HIGH = '0', COMMAND_POLARITY_MARK_LOW = '1',
                           COMMAND_45BAUD = '4', COMMAND_50BAUD = '5', COMMAND_75BAUD = '7', COMMAND_DUMP_CONFIG = '?';
  static constexpr int STOP_BITS_1R5 = 2;
  static constexpr int USOS_ON = 2, USOS_MMTTY_HACK = 3;
  static constexpr int usos = USOS_MMTTY_HACK;
  static constexpr int stopBits = STOP_BITS_1R5;
  static constexpr int pttLeadMillis = 150, pttTailMillis = 25;
  static constexpr int asciiToBaudot[127] = {
      0,  0,  0,  0,  0,  0,  0,  5,  0,  0,  2,  0,  0,  8,  0,  0,    //   0
      0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,    //  16
      4,  13, 17, 20, 9,  25, 26, 11, 15, 18, 25, 17, 12, 3,  28, 29,   //  32  space ! " # $ % & ' ( ) * + , - . /
      22, 23, 19, 1,  10, 16, 21, 7,  6,  24, 14, 30, 25, 30, 25, 25,   //  48  0-9 : ; < = > ?
      25, 3,  25, 14, 9,  1,  13, 26, 20, 6,  11, 15, 18, 28, 12, 24,   //  64  @ A-O
      22, 23, 10, 5,  16, 7,  30, 19, 29, 21, 17, 15, 20, 18, 25, 4,    //  80  P-Z [ \ ] ^ _
      25, 3,  25, 14, 9,  1,  13, 26, 20, 6,  11, 15, 18, 28, 12, 24,   //  96  ` a-o
      22, 23, 10, 5,  16, 7,  30, 19, 29, 21, 17, 15, 20, 18, 25};      // 112  p-z { | } ~

  // The sketch's variables: a reset puts them back.
  struct Fw {
    float baudrate = 45.45f;
    bool mark = LOW, space = HIGH;
    uint8_t sendBufferArray[SEND_BUFFER_SIZE] = {};
    uint8_t sendBufferBytes = 0;   // a byte, as in the sketch
    uint8_t lastAsciiByteSent = 0;
    bool endWhenBufferEmpty = true;
    uint8_t currentShiftState = SHIFT_UNKNOWN;
    bool ptt = false;
    bool isrFlag = false;
    bool configurationMode = false;
    int sendingChar = LTRS_SHIFT;
    int stopBitCounter = 0;
    int bitPos = START_BIT_POS;
    bool midBit = false;
  };

  // ------------------------------------------------------------------------- the sketch
  void setup() {
    eeLoad();
    displayConfiguration();
    initTimer();
    Serial_write("\ncmd:\n");
  }

  void loop() {
    if (Serial_available() > 0) {
      uint8_t b = Serial_read();
      if (fw_.configurationMode) {
        handleConfigurationCommand(b);
      } else {
        if (b == TX_ABORT) {
          ++seen_.aborts;
          aborting_ = true;
          setPTT(false);
          aborting_ = false;
          resetSendBuffer();
          fw_.endWhenBufferEmpty = true;
          return;
        } else if (b == TX_ON) {
          fw_.endWhenBufferEmpty = false;
          setPTT(true);
          return;
        } else if (b == TX_END) {
          fw_.endWhenBufferEmpty = true;
        } else if (b == COMMAND_ESCAPE) {
          fw_.configurationMode = true;
          displayConfigurationPrompt();
        } else {
          addToSendBuffer(b);
        }
      }
    }
    if (fw_.isrFlag) {
      processHalfBit();
      timer(t_);   // a tick that came while that stood still is cleared with the flag
      fw_.isrFlag = false;
    }
  }

  void handleConfigurationCommand(uint8_t b) {
    ++seen_.commands;
    switch (b) {
      case COMMAND_POLARITY_MARK_HIGH:
        fw_.mark = HIGH;
        fw_.space = LOW;
        EEPROM_write(EE_POLARITY_ADDR, b);
        break;
      case COMMAND_POLARITY_MARK_LOW:
        fw_.mark = LOW;
        fw_.space = HIGH;
        EEPROM_write(EE_POLARITY_ADDR, b);
        break;
      case COMMAND_45BAUD:
        fw_.baudrate = 45.45f;
        initTimer();
        EEPROM_write(EE_SPEED_ADDR, b);
        break;
      case COMMAND_50BAUD:
        fw_.baudrate = 50.0f;
        initTimer();
        EEPROM_write(EE_SPEED_ADDR, b);
        break;
      case COMMAND_75BAUD:
        fw_.baudrate = 75.0f;
        initTimer();
        EEPROM_write(EE_SPEED_ADDR, b);
        break;
      case COMMAND_DUMP_CONFIG:
        break;
      default:
        Serial_write("\nNot a recognized command. Exiting configuration mode.\n");
    }
    displayConfiguration();
    fw_.configurationMode = false;
  }

  void eeLoad() {
    uint8_t speedChar = eeprom_[EE_SPEED_ADDR];
    uint8_t polarity = eeprom_[EE_POLARITY_ADDR];
    fw_.mark = polarity == COMMAND_POLARITY_MARK_LOW ? LOW : HIGH;
    fw_.space = !fw_.mark;
    switch (speedChar) {
      case COMMAND_50BAUD: fw_.baudrate = 50.0f; break;
      case COMMAND_75BAUD: fw_.baudrate = 75.0f; break;
      default: fw_.baudrate = 45.45f; break;
    }
    seen_.markHigh = fw_.mark;
  }

  // Timer1 fires every half bit. The sketch's arithmetic, in float as on the AVR:
  // 11001 us at 45.45 baud, 10000 at 50, 6666 at 75.
  void initTimer() {
    long bitPeriod = static_cast<long>((1.0f / fw_.baudrate) * 1000000.0f);
    halfBitUs_ = static_cast<long>(static_cast<float>(bitPeriod) / 2.0f);
    nextTick_ = t_ + halfBitUs_;
    timerOn_ = true;
    seen_.baud = fw_.baudrate == 45.45f ? 45.45 : fw_.baudrate;
  }

  void displayConfigurationPrompt() {
    Serial_write("\nEnter configuration command.  Valid commands are:\n");
    Serial_write("   0    Set FSK polarity mark = HIGH\n");
    Serial_write("   1    Set FSK polarity mark = LOW\n");
    Serial_write("   4    Set 45.45 baud\n");
    Serial_write("   5    Set 50.0 baud\n");
    Serial_write("   7    Set 75.0 baud\n");
    Serial_write("\n   ?    Show current configuration\n");
  }

  void displayConfiguration() {
    char speed[32];
    std::snprintf(speed, sizeof speed, "%.2f", static_cast<double>(fw_.baudrate));
    Serial_write("\nTinyFSK ");
    Serial_write("1.1.0");
    Serial_write("\nCurrent configuration:\n");
    Serial_write("   Speed (baud):  ");
    Serial_write(speed);
    Serial_write("\n");
    Serial_write("   Polarity       ");
    Serial_write(fw_.mark == LOW ? " mark = logical LOW" : " mark = logical HIGH");
    Serial_write("\n");
    seen_.markHigh = fw_.mark;
  }

  void processHalfBit() {
    if (!fw_.ptt) return;
    if (fw_.midBit) {
      fw_.midBit = false;
      return;
    }
    if (fw_.bitPos == START_BIT_POS) {
      fw_.sendingChar = getNextSendChar();
      if (fw_.ptt) {
        if (fw_.sendingChar == TX_END_FLAG) {
          setPTT(false);
          return;
        } else {
          digitalWrite(FSK_PIN, fw_.space);
          fw_.bitPos++;
          fw_.midBit = true;
          keyedCode();
        }
      }
    } else if (fw_.bitPos == STOP_BIT_POS) {
      if (fw_.stopBitCounter == 0) {
        digitalWrite(FSK_PIN, fw_.mark);
        fw_.stopBitCounter = stopBits;
      } else {
        fw_.stopBitCounter--;
        if (fw_.stopBitCounter == 0) {
          fw_.bitPos = START_BIT_POS;
          if (fw_.sendingChar == LTRS_SHIFT || (usos == USOS_ON && fw_.sendingChar == 0x04)) {
            fw_.currentShiftState = LTRS_SHIFT;
          } else if (fw_.sendingChar == FIGS_SHIFT) {
            fw_.currentShiftState = FIGS_SHIFT;
          }
        }
      }
    } else {
      if (fw_.bitPos == 0) {   // the start bit ends here
        double bits = static_cast<double>(t_ - startBitAt_) / (2.0 * halfBitUs_);
        if (seen_.minStartBits == 0 || bits < seen_.minStartBits) seen_.minStartBits = bits;
        if (tx_.firstStartBits == 0) tx_.firstStartBits = bits;
      }
      bool b = (fw_.sendingChar & (0x01 << fw_.bitPos));
      digitalWrite(FSK_PIN, b ? fw_.mark : fw_.space);
      fw_.bitPos++;
      fw_.midBit = true;
    }
  }

  void resetSendBuffer() {
    for (int i = 0; i < SEND_BUFFER_SIZE; i++) fw_.sendBufferArray[i] = 0;
    fw_.sendBufferBytes = 0;
  }

  void addToSendBuffer(uint8_t newByte) {
    // "if (sendBufferBytes < SEND_BUFFER_SIZE)": a byte is always under 500.
    fw_.sendBufferBytes++;
    int at = fw_.sendBufferBytes - 1;
    if (at < 0) {
      // The counter went from 255 to 0: the sketch writes in front of its array, and the
      // 256 characters it held are no longer counted.
      ++seen_.bufferWraps;
      log("the send buffer's counter wrapped: 256 characters lost");
      return;
    }
    fw_.sendBufferArray[at] = newByte;
  }

  uint8_t getNextSendChar() {
    uint8_t rVal = LTRS_SHIFT;
    kind_ = Kind::Shift;
    if (fw_.sendBufferBytes > 0) {
      uint8_t asciiByte = fw_.sendBufferArray[0];
      if (fw_.currentShiftState != LTRS_SHIFT && requiresLetters(asciiByte)) {
        return LTRS_SHIFT;
      } else if (fw_.currentShiftState != FIGS_SHIFT && requiresFigures(asciiByte)) {
        return FIGS_SHIFT;
      } else if (usos == USOS_MMTTY_HACK && fw_.currentShiftState != LTRS_SHIFT && requiresFigures(asciiByte) &&
                 fw_.sendingChar == 0x04) {
        return FIGS_SHIFT;
      } else {
        if (asciiByte < 127) {
          rVal = static_cast<uint8_t>(asciiToBaudot[asciiByte]);
        } else {
          ++seen_.badLookups;   // the sketch reads past its table: whatever is there
          rVal = 0;
        }
        fw_.lastAsciiByteSent = asciiByte;
        fw_.sendBufferBytes--;
        if (fw_.sendBufferBytes > 0) {
          for (int i = 0; i < fw_.sendBufferBytes; i++) fw_.sendBufferArray[i] = fw_.sendBufferArray[i + 1];
        }
        echo(asciiByte);
        seen_.text.push_back(static_cast<char>(asciiByte));
        tx_.took.push_back(static_cast<char>(asciiByte));
        kind_ = Kind::Char;
      }
    } else {
      if (fw_.endWhenBufferEmpty) {
        rVal = TX_END_FLAG;
      } else {
        ++seen_.idles;
        ++tx_.idles;
        kind_ = Kind::Idle;
        if (fw_.currentShiftState == SHIFT_UNKNOWN) rVal = LTRS_SHIFT;
        else rVal = fw_.currentShiftState;
      }
    }
    return rVal;
  }

  static bool requiresLetters(uint8_t asciiByte) {
    return (asciiByte >= 'A' && asciiByte <= 'Z') || (asciiByte >= 'a' && asciiByte <= 'z');
  }
  static bool requiresFigures(uint8_t asciiByte) {
    return !requiresLetters(asciiByte) && (asciiByte != ASCII_NULL) && (asciiByte != ASCII_LF) &&
           (asciiByte != ASCII_CR) && (asciiByte != ' ');
  }

  void setPTT(bool b) {
    if (b) {
      digitalWrite(FSK_PIN, fw_.mark);
      digitalWrite(PTT_PIN, HIGH);
      delay(pttLeadMillis);
    } else {
      digitalWrite(PTT_PIN, LOW);
      digitalWrite(FSK_PIN, fw_.space);
      delay(pttTailMillis);
      fw_.stopBitCounter = 0;
      fw_.bitPos = -1;
      fw_.currentShiftState = SHIFT_UNKNOWN;
      fw_.lastAsciiByteSent = 0;
      Serial_write("\ncmd:\n");
    }
    fw_.ptt = b;
  }

  void echo(uint8_t b) { serialOut(b); }

  // --------------------------------------------------------------------------- the board
  static constexpr Us kLoopUs = 10;       // once round loop()
  static constexpr Us kByteUs = 1042;     // a byte at 9600 baud
  static constexpr Us kEepromUs = 3300;   // EEPROM.write()

  int Serial_available() const { return static_cast<int>(rx_.size()); }
  uint8_t Serial_read() {
    uint8_t b = rx_.front();
    rx_.pop_front();
    return b;
  }
  void Serial_write(const std::string& s) { for (char c : s) serialOut(static_cast<uint8_t>(c)); }
  // The UART sends one byte and holds 64 more: with those full, write() waits.
  void serialOut(uint8_t b) {
    if (opt_.silent) return;
    Us queued = txDoneAt_ > t_ ? (txDoneAt_ - t_ + kByteUs - 1) / kByteUs : 0;
    if (queued > 64) t_ = txDoneAt_ - 64 * kByteUs;
    txDoneAt_ = std::max(txDoneAt_, t_) + kByteUs;
    out_.push_back({txDoneAt_, b});
  }
  void delay(int ms) { t_ += static_cast<Us>(ms) * 1000; }
  void EEPROM_write(int addr, uint8_t v) {
    eeprom_[addr] = v;
    ++seen_.eepromWrites;
    t_ += kEepromUs;
    if (!opt_.eepromPath.empty()) {
      if (FILE* f = std::fopen(opt_.eepromPath.c_str(), "wb")) {
        std::fwrite(eeprom_, 1, sizeof eeprom_, f);
        std::fclose(f);
      }
    }
  }
  void timer(Us now) {
    while (timerOn_ && nextTick_ <= now) {
      fw_.isrFlag = true;
      nextTick_ += halfBitUs_;
    }
  }
  void digitalWrite(int pin, bool level) {
    bool& now = pin == PTT_PIN ? pttPin_ : fskPin_;
    if (now == level) return;
    now = level;
    if (pin == PTT_PIN) level ? keyedOn() : keyedOff();
    else if (pttPin_) edges_.push_back({t_, level});
    if (onPin) onPin(t_, pttPin_, fskPin_ == opt_.radioMarkHigh);
  }

  // ------------------------------------------------------- what went out, and the receiver
  struct Edge { Us at; bool level; };
  struct Transmission {
    Us start = 0;
    std::string took, decoded, decodedUsos, line;
    int codes = 0, shifts = 0, idles = 0, framingErrors = 0;
    double firstStartBits = 0, minStopBits = 0;
    bool leadKnown = false;
  };

  void log(const std::string& s) { if (onLog) onLog(static_cast<double>(t_) / 1e6, s); }
  static std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
      if (c == '\r') out += "\\r";
      else if (c == '\n') out += "\\n";
      else if (c == '\a') out += "\\a";
      else if (c < 0x20 || c > 0x7e) { char b[8]; std::snprintf(b, sizeof b, "\\x%02x", c); out += b; }
      else out.push_back(static_cast<char>(c));
    }
    return out + "\"";
  }

  void keyedOn() {
    seen_.ptt = true;
    ++seen_.keyed;
    tx_ = {};
    tx_.start = t_;
    edges_.clear();
    edges_.push_back({t_, fskPin_});
    rxFrom_ = t_;
    stopFrom_ = -1;
    rxWaitMark_ = false;
    rxFigs_ = rxFigsUsos_ = false;
    log("PTT on");
  }
  void keyedOff() {
    receive(t_, true);
    seen_.ptt = false;
    seen_.pttOffAt = Clock::now();
    if (!onLog) return;
    char b[200];
    std::snprintf(b, sizeof b, "PTT off%s after %.3f s: %d codes (%d shifts, %d idles)",
                  aborting_ ? " (abort)" : resetting_ ? " (reset)" : "",
                  static_cast<double>(t_ - tx_.start) / 1e6, tx_.codes, tx_.shifts, tx_.idles);
    std::string s = b;
    if (tx_.leadKnown) {
      std::snprintf(b, sizeof b, "; lead %.1f ms, first start bit %.2f bits", seen_.leadMs, tx_.firstStartBits);
      s += b;
    }
    if (tx_.minStopBits > 0) {
      std::snprintf(b, sizeof b, ", shortest stop %.2f bits", tx_.minStopBits);
      s += b;
    }
    s += "\n    took     " + quoted(tx_.took) + "\n    printed  " + quoted(tx_.decoded);
    if (tx_.decodedUsos != tx_.decoded) s += "\n    printed, unshifting on space  " + quoted(tx_.decodedUsos);
    if (tx_.framingErrors) s += "\n    " + std::to_string(tx_.framingErrors) + " framing error(s)";
    log(s);
  }
  // A start bit has just been written.
  void keyedCode() {
    startBitAt_ = t_;
    ++seen_.codes;
    ++tx_.codes;
    if (!tx_.leadKnown) {
      tx_.leadKnown = true;
      seen_.leadMs = static_cast<double>(t_ - tx_.start) / 1000.0;
    }
    if (kind_ == Kind::Shift) ++tx_.shifts;
    if (opt_.logCodes && onLog) {
      char b[64];
      const char* shift = fw_.sendingChar == FIGS_SHIFT ? "FIGS" : "LTRS";
      if (kind_ == Kind::Char) std::snprintf(b, sizeof b, "  %02d  %s", fw_.sendingChar, quoted(std::string(1, tx_.took.back())).c_str());
      else std::snprintf(b, sizeof b, "  %02d  %s%s", fw_.sendingChar, shift, kind_ == Kind::Idle ? " (idle)" : "");
      log(b);
    }
  }

  // The FSK pin as the radio takes it: mark or space.
  bool markAt(Us at) const {
    auto it = std::upper_bound(edges_.begin(), edges_.end(), at, [](Us v, const Edge& e) { return v < e.at; });
    bool level = it == edges_.begin() ? edges_.front().level : std::prev(it)->level;
    return level == opt_.radioMarkHigh;
  }
  // The first time at or after `from` that the line is mark (or space).
  bool find(bool mark, Us from, Us& at) const {
    if (markAt(from) == mark) { at = from; return true; }
    auto it = std::upper_bound(edges_.begin(), edges_.end(), from, [](Us v, const Edge& e) { return v < e.at; });
    for (; it != edges_.end(); ++it) {
      if ((it->level == opt_.radioMarkHigh) == mark) { at = it->at; return true; }
    }
    return false;
  }
  // An asynchronous receiver at the adapter's nominal speed: a start bit is the line going
  // to space, each of the five bits is read in its middle, and the line has to be mark in
  // the middle of the first stop bit.
  void receive(Us now, bool final) {
    if (edges_.empty()) return;
    const double bit = 1e6 / seen_.baud;
    for (;;) {
      if (rxWaitMark_) {
        Us m;
        if (!find(true, rxFrom_, m)) return;
        rxFrom_ = m;
        rxWaitMark_ = false;
      }
      Us te;
      if (!find(false, rxFrom_, te) || te >= now) return;
      Us stopAt = te + static_cast<Us>(6.5 * bit);
      if (now < stopAt) {
        if (final) ++seen_.cutShort;
        return;
      }
      if (stopFrom_ >= 0) {
        double stop = static_cast<double>(te - stopFrom_) / bit;
        if (tx_.minStopBits == 0 || stop < tx_.minStopBits) tx_.minStopBits = stop;
        if (seen_.minStopBits == 0 || stop < seen_.minStopBits) seen_.minStopBits = stop;
      }
      int code = 0;
      for (int k = 0; k < 5; ++k) {
        if (markAt(te + static_cast<Us>((1.5 + k) * bit))) code |= 1 << k;
      }
      ++seen_.rxCodes;
      print(code, false, rxFigs_, seen_.decoded, tx_.decoded);
      print(code, true, rxFigsUsos_, seen_.decodedUsos, tx_.decodedUsos);
      rxFrom_ = stopAt;
      if (markAt(stopAt)) {
        stopFrom_ = te + static_cast<Us>(6.0 * bit);
      } else {
        ++seen_.framingErrors;
        ++tx_.framingErrors;
        stopFrom_ = -1;
        rxWaitMark_ = true;
      }
    }
  }
  // A code as a US-TTY printer prints it. This table is the receiver's own, not the
  // sketch's and not gtty's.
  static void print(int code, bool unshiftOnSpace, bool& figs, std::string& all, std::string& one) {
    static constexpr char kLetters[32] = {0,   'E', '\n', 'A', ' ', 'S', 'I', 'U', '\r', 'D', 'R', 'J', 'N', 'F', 'C', 'K',
                                          'T', 'Z', 'L',  'W', 'H', 'Y', 'P', 'Q', 'O',  'B', 'G', 0,   'M', 'X', 'V', 0};
    static constexpr char kFigures[32] = {0,   '3', '\n', '-', ' ', '\a', '8', '7', '\r', '$', '4', '\'', ',', '!', ':', '(',
                                          '5', '"', ')',  '2', '#', '6',  '0', '1', '9',  '?', '&', 0,    '.', '/', ';', 0};
    if (code == LTRS_SHIFT) { figs = false; return; }
    if (code == FIGS_SHIFT) { figs = true; return; }
    char c = figs ? kFigures[code] : kLetters[code];
    if (unshiftOnSpace && code == 0x04) figs = false;
    if (c == 0) return;
    all.push_back(c);
    one.push_back(c);
  }

  // ---------------------------------------------------------------------------- the clock
  Us realNow() const {
    auto us = std::chrono::duration<double, std::micro>(Clock::now() - epoch_).count();
    return static_cast<Us>(us * opt_.speedup);
  }
  // The board, reset: the pins float, and the boot loader runs.
  void reset() {
    resetting_ = true;
    digitalWrite(PTT_PIN, LOW);
    digitalWrite(FSK_PIN, LOW);
    resetting_ = false;
    fw_ = Fw{};
    rx_.clear();
    wire_.clear();
    out_.clear();
    timerOn_ = false;
    booting_ = true;
    bootEnd_ = Clock::now() + std::chrono::milliseconds(opt_.bootMs);
    ++seen_.resets;
  }
  // The sketch up to `target`: once round loop() for every byte and every tick, and
  // straight to the next of those when there is neither.
  void advance(Us target) {
    while (t_ < target) {
      while (!wire_.empty() && wire_.front().at <= t_) {
        if (rx_.size() < 63) {
          rx_.push_back(wire_.front().byte);
        } else {
          ++seen_.overflows;
          log("serial buffer full: a byte lost");
        }
        wire_.pop_front();
      }
      timer(t_);
      if (rx_.empty() && !fw_.isrFlag) {
        Us next = target;
        if (timerOn_) next = std::min(next, nextTick_);
        if (!wire_.empty()) next = std::min(next, wire_.front().at);
        t_ = std::max(t_ + 1, next);
        continue;
      }
      loop();
      t_ += kLoopUs;
    }
  }

  void pump() {
    while (run_) {
      {
        std::lock_guard<std::mutex> lk(mu_);
        Us now = realNow();
        if (opt_.resetOnOpen) {
          pollfd p{master_, 0, 0};
          bool isOpen = ::poll(&p, 1, 0) >= 0 && !(p.revents & POLLHUP);
          if (isOpen && !portOpen_) {
            t_ = std::max(t_, now);
            log("port opened: the board resets");
            reset();
          } else if (!isOpen && portOpen_) {
            t_ = std::max(t_, now);
            log("port closed");
          }
          portOpen_ = isOpen;
        }
        uint8_t in[256];
        ssize_t n = ::read(master_, in, sizeof in);
        const Us wireByteUs = opt_.wireBaud > 0 ? 10000000 / opt_.wireBaud : 0;
        for (ssize_t i = 0; i < n; ++i) {
          if (booting_) {
            ++seen_.lostInBoot;
          } else {
            wireAt_ = std::max(wireAt_, now) + wireByteUs;
            wire_.push_back({wireAt_, in[i]});
          }
        }
        if (booting_ && Clock::now() >= bootEnd_) {
          booting_ = false;
          t_ = std::max(t_, now);
          txDoneAt_ = t_;
          wireAt_ = t_;
          setup();
        }
        if (!booting_) {
          advance(now);
          if (pttPin_) receive(t_, false);
        }
        std::string due;
        while (!out_.empty() && out_.front().at <= now) {
          due.push_back(static_cast<char>(out_.front().byte));
          out_.pop_front();
        }
        if (!due.empty() && portOpen_) (void)!::write(master_, due.data(), due.size());
      }
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
  }

  struct Timed { Us at; uint8_t byte; };

  Options opt_;
  int master_ = -1, slave_ = -1;
  std::string device_;
  std::thread thread_;
  std::atomic<bool> run_{false};
  mutable std::mutex mu_;
  Seen seen_;                     // mu_, as is all below
  Clock::time_point epoch_{}, bootEnd_{};
  bool booting_ = true;
  bool portOpen_ = true;
  bool aborting_ = false, resetting_ = false;

  Fw fw_;
  uint8_t eeprom_[2] = {0xff, 0xff};
  Us t_ = 0;                      // the adapter's time: how far the sketch has run
  bool timerOn_ = false;
  Us halfBitUs_ = 11001, nextTick_ = 0;
  std::deque<uint8_t> rx_;        // the UART's receive buffer
  std::deque<Timed> wire_;        // bytes on their way to it
  std::deque<Timed> out_;         // bytes on their way to the computer
  Us wireAt_ = 0, txDoneAt_ = 0;
  bool pttPin_ = false, fskPin_ = false;

  Transmission tx_;
  std::vector<Edge> edges_;       // the FSK pin since PTT went on
  Us startBitAt_ = 0;
  enum class Kind { Char, Shift, Idle };
  Kind kind_ = Kind::Shift;       // what getNextSendChar() last gave
  Us rxFrom_ = 0, stopFrom_ = -1;
  bool rxWaitMark_ = false;
  bool rxFigs_ = false, rxFigsUsos_ = false;
};
