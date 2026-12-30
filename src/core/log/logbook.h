// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// SQLite logbook with ADIF export and dupe checking.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct sqlite3;

namespace gtty {

struct Qso {
  int64_t id = 0;
  std::string timeUtc;   // YYYY-MM-DD HH:MM:SS
  std::string call;
  std::string band;
  std::string mode = "RTTY";
  double freqHz = 0;
  std::string rstSent = "599";
  std::string rstRcvd = "599";
  std::string exchSent;
  std::string exchRcvd;
  std::string name;
  std::string qth;
  std::string grid;
  std::string comment;
  std::string contest;   // the Cabrillo name of the contest it was logged in ("CQ-WPX-RTTY"); blank: none
};

class Logbook {
 public:
  Logbook() = default;
  ~Logbook();
  Logbook(const Logbook&) = delete;
  Logbook& operator=(const Logbook&) = delete;

  bool open(const std::string& path, std::string& err);
  void close();
  bool isOpen() const { return db_ != nullptr; }

  bool add(Qso& q, std::string& err);  // fills q.id
  // The QSO with q.id, as q has it now. What the online logbooks were sent stays as it was:
  // an upload is not sent again because the QSO was corrected.
  bool update(const Qso& q, std::string& err);
  // The QSO and the note of where it was uploaded, both or neither.
  bool remove(int64_t qsoId, std::string& err);
  // "YYYY-MM-DD HH:MM:SS" with a date and time that can be: what the exports, the uploads
  // and the contest's start date take a QSO's time to be.
  static bool isTimeUtc(const std::string& s);
  std::vector<Qso> recent(int limit) const;
  std::vector<Qso> search(const std::string& query, int limit = 500) const;
  std::vector<Qso> find(const std::string& call) const;
  // Worked before on this band and in this mode. In a contest (setContest) only that
  // contest's QSOs count, and the mode does not: a station is worked once a band.
  bool isDupe(const std::string& call, const std::string& band, const std::string& mode) const;
  // The contest being worked, and the UTC date or time ("2026-09-26", "2026-09-26 00:00:00")
  // from which its QSOs count: last year's running of the same contest has the same name.
  // Both blank: no contest.
  void setContest(const std::string& contest, const std::string& since);
  const std::string& contest() const { return contest_; }
  // The QSOs of a contest from `since` on (blank: all of them), oldest first.
  std::vector<Qso> forContest(const std::string& contest, const std::string& since) const;
  int countContest(const std::string& contest, const std::string& since) const;
  int count() const;
  bool exportAdif(const std::string& path, std::string& err) const;

  // Which QSOs an online logbook has (core/log/log_upload.h). `service` is its short name.
  bool markUploaded(int64_t qsoId, const std::string& service);
  bool markAllUploaded(const std::string& service);            // every QSO in the log, as it is now
  std::vector<Qso> notUploaded(const std::string& service, int limit) const;   // oldest first
  int countNotUploaded(const std::string& service) const;

  static std::string nowUtc();

 private:
  sqlite3* db_ = nullptr;
  std::string contest_, contestSince_;
};

}  // namespace gtty
