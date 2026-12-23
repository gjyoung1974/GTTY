#include "core/log/logbook.h"

#include "core/log/adif.h"

#include <sqlite3.h>

#include <chrono>
#include <ctime>
#include <fstream>

namespace gtty {

Logbook::~Logbook() { close(); }

bool Logbook::open(const std::string& path, std::string& err) {
  close();
  if (sqlite3_open(path.c_str(), &db_) != SQLITE_OK) {
    err = sqlite3_errmsg(db_);
    sqlite3_close(db_);
    db_ = nullptr;
    return false;
  }
  const char* ddl =
      "CREATE TABLE IF NOT EXISTS qsos ("
      " id INTEGER PRIMARY KEY AUTOINCREMENT, time_utc TEXT NOT NULL, call TEXT NOT NULL,"
      " band TEXT, mode TEXT, freq_hz REAL, rst_sent TEXT, rst_rcvd TEXT, exch_sent TEXT,"
      " exch_rcvd TEXT, name TEXT, qth TEXT, grid TEXT, comment TEXT);"
      "CREATE INDEX IF NOT EXISTS qsos_call ON qsos(call);"
      // One row per QSO and online logbook that has it.
      "CREATE TABLE IF NOT EXISTS uploads ("
      " qso_id INTEGER NOT NULL, service TEXT NOT NULL, at TEXT NOT NULL, PRIMARY KEY (qso_id, service));";
  char* msg = nullptr;
  if (sqlite3_exec(db_, ddl, nullptr, nullptr, &msg) != SQLITE_OK) {
    err = msg ? msg : "ddl failed";
    sqlite3_free(msg);
    return false;
  }
  // A logbook from before there were contests has no column for one.
  bool hasContest = false;
  sqlite3_stmt* st = nullptr;
  if (sqlite3_prepare_v2(db_, "PRAGMA table_info(qsos)", -1, &st, nullptr) == SQLITE_OK) {
    while (sqlite3_step(st) == SQLITE_ROW) {
      const unsigned char* name = sqlite3_column_text(st, 1);
      if (name && std::string(reinterpret_cast<const char*>(name)) == "contest") hasContest = true;
    }
  }
  sqlite3_finalize(st);
  if (!hasContest && sqlite3_exec(db_, "ALTER TABLE qsos ADD COLUMN contest TEXT", nullptr, nullptr, &msg) != SQLITE_OK) {
    err = msg ? msg : "cannot add the contest column";
    sqlite3_free(msg);
    sqlite3_close(db_);
    db_ = nullptr;
    return false;
  }
  return true;
}

void Logbook::close() {
  if (db_) { sqlite3_close(db_); db_ = nullptr; }
}

std::string Logbook::nowUtc() {
  auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
  gmtime_r(&t, &tm);
  char buf[32];
  std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", &tm);
  return buf;
}

bool Logbook::add(Qso& q, std::string& err) {
  if (!db_) { err = "logbook not open"; return false; }
  if (q.timeUtc.empty()) q.timeUtc = nowUtc();
  sqlite3_stmt* st = nullptr;
  const char* sql =
      "INSERT INTO qsos(time_utc,call,band,mode,freq_hz,rst_sent,rst_rcvd,exch_sent,exch_rcvd,"
      "name,qth,grid,comment,contest) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?)";
  if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) { err = sqlite3_errmsg(db_); return false; }
  int i = 1;
  auto bind = [&](const std::string& s) { sqlite3_bind_text(st, i++, s.c_str(), -1, SQLITE_TRANSIENT); };
  bind(q.timeUtc); bind(q.call); bind(q.band); bind(q.mode);
  sqlite3_bind_double(st, i++, q.freqHz);
  bind(q.rstSent); bind(q.rstRcvd); bind(q.exchSent); bind(q.exchRcvd);
  bind(q.name); bind(q.qth); bind(q.grid); bind(q.comment); bind(q.contest);
  bool ok = sqlite3_step(st) == SQLITE_DONE;
  if (!ok) err = sqlite3_errmsg(db_);
  sqlite3_finalize(st);
  if (ok) q.id = sqlite3_last_insert_rowid(db_);
  return ok;
}

namespace {
Qso rowToQso(sqlite3_stmt* st) {
  Qso q;
  auto txt = [&](int c) { const unsigned char* s = sqlite3_column_text(st, c); return s ? std::string(reinterpret_cast<const char*>(s)) : std::string(); };
  q.id = sqlite3_column_int64(st, 0);
  q.timeUtc = txt(1); q.call = txt(2); q.band = txt(3); q.mode = txt(4);
  q.freqHz = sqlite3_column_double(st, 5);
  q.rstSent = txt(6); q.rstRcvd = txt(7); q.exchSent = txt(8); q.exchRcvd = txt(9);
  q.name = txt(10); q.qth = txt(11); q.grid = txt(12); q.comment = txt(13); q.contest = txt(14);
  return q;
}
const char* kSelect = "SELECT id,time_utc,call,band,mode,freq_hz,rst_sent,rst_rcvd,exch_sent,exch_rcvd,name,qth,grid,comment,contest FROM qsos";
}  // namespace

std::vector<Qso> Logbook::recent(int limit) const {
  std::vector<Qso> v;
  if (!db_) return v;
  std::string sql = std::string(kSelect) + " ORDER BY id DESC LIMIT ?";
  sqlite3_stmt* st = nullptr;
  if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return v;
  sqlite3_bind_int(st, 1, limit);
  while (sqlite3_step(st) == SQLITE_ROW) v.push_back(rowToQso(st));
  sqlite3_finalize(st);
  return v;
}

std::vector<Qso> Logbook::find(const std::string& call) const {
  std::vector<Qso> v;
  if (!db_) return v;
  std::string sql = std::string(kSelect) + " WHERE call = ? COLLATE NOCASE ORDER BY id DESC";
  sqlite3_stmt* st = nullptr;
  if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return v;
  sqlite3_bind_text(st, 1, call.c_str(), -1, SQLITE_TRANSIENT);
  while (sqlite3_step(st) == SQLITE_ROW) v.push_back(rowToQso(st));
  sqlite3_finalize(st);
  return v;
}

bool Logbook::isDupe(const std::string& call, const std::string& band, const std::string& mode) const {
  if (!db_) return false;
  sqlite3_stmt* st = nullptr;
  // Case-blind here, so that no caller has to remember to upper-case the call first.
  const bool inContest = !contest_.empty();
  const char* sql = inContest
      ? "SELECT COUNT(*) FROM qsos WHERE call=? COLLATE NOCASE AND band=? COLLATE NOCASE AND contest=? COLLATE NOCASE AND time_utc>=?"
      : "SELECT COUNT(*) FROM qsos WHERE call=? COLLATE NOCASE AND band=? COLLATE NOCASE AND mode=? COLLATE NOCASE";
  if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return false;
  sqlite3_bind_text(st, 1, call.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(st, 2, band.c_str(), -1, SQLITE_TRANSIENT);
  if (inContest) {
    sqlite3_bind_text(st, 3, contest_.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, contestSince_.c_str(), -1, SQLITE_TRANSIENT);
  } else {
    sqlite3_bind_text(st, 3, mode.c_str(), -1, SQLITE_TRANSIENT);
  }
  int n = 0;
  if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
  sqlite3_finalize(st);
  return n > 0;
}

void Logbook::setContest(const std::string& contest, const std::string& since) {
  contest_ = contest;
  contestSince_ = since;
}

std::vector<Qso> Logbook::forContest(const std::string& contest, const std::string& since) const {
  std::vector<Qso> v;
  if (!db_) return v;
  // By time, then in the order logged: what the robots ask for.
  const std::string sql = std::string(kSelect) + " WHERE contest=? COLLATE NOCASE AND time_utc>=? ORDER BY time_utc, id";
  sqlite3_stmt* st = nullptr;
  if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return v;
  sqlite3_bind_text(st, 1, contest.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(st, 2, since.c_str(), -1, SQLITE_TRANSIENT);
  while (sqlite3_step(st) == SQLITE_ROW) v.push_back(rowToQso(st));
  sqlite3_finalize(st);
  return v;
}

int Logbook::countContest(const std::string& contest, const std::string& since) const {
  if (!db_) return 0;
  sqlite3_stmt* st = nullptr;
  const char* sql = "SELECT COUNT(*) FROM qsos WHERE contest=? COLLATE NOCASE AND time_utc>=?";
  if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return 0;
  sqlite3_bind_text(st, 1, contest.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(st, 2, since.c_str(), -1, SQLITE_TRANSIENT);
  int n = 0;
  if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
  sqlite3_finalize(st);
  return n;
}

int Logbook::count() const {
  if (!db_) return 0;
  sqlite3_stmt* st = nullptr;
  if (sqlite3_prepare_v2(db_, "SELECT COUNT(*) FROM qsos", -1, &st, nullptr) != SQLITE_OK) return 0;
  int n = 0;
  if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
  sqlite3_finalize(st);
  return n;
}

bool Logbook::exportAdif(const std::string& path, std::string& err) const {
  std::ofstream f(path);
  if (!f) { err = "cannot write " + path; return false; }
  f << "gtty ADIF export\n<ADIF_VER:5>3.1.4\n<PROGRAMID:4>gtty\n<EOH>\n";
  auto field = [&](const char* name, const std::string& v) {
    if (!v.empty()) f << '<' << name << ':' << v.size() << '>' << v;
  };
  for (const Qso& q : recent(1 << 30)) {
    std::string date = q.timeUtc.substr(0, 4) + q.timeUtc.substr(5, 2) + q.timeUtc.substr(8, 2);
    std::string time = q.timeUtc.size() >= 19 ? q.timeUtc.substr(11, 2) + q.timeUtc.substr(14, 2) + q.timeUtc.substr(17, 2) : "";
    field("CALL", q.call);
    field("QSO_DATE", date);
    field("TIME_ON", time);
    field("BAND", q.band);
    std::string mode, submode;
    adifMode(q.mode, mode, submode);
    field("MODE", mode);
    if (!submode.empty()) field("SUBMODE", submode);
    if (q.freqHz > 0) {
      char buf[32];
      snprintf(buf, sizeof buf, "%.6f", q.freqHz / 1e6);
      field("FREQ", buf);
    }
    field("RST_SENT", q.rstSent);
    field("RST_RCVD", q.rstRcvd);
    field("STX_STRING", q.exchSent);
    field("SRX_STRING", q.exchRcvd);
    field("NAME", q.name);
    field("QTH", q.qth);
    field("GRIDSQUARE", q.grid);
    field("COMMENT", q.comment);
    field("CONTEST_ID", q.contest);
    f << "<EOR>\n";
  }
  return true;
}

bool Logbook::markUploaded(int64_t qsoId, const std::string& service) {
  if (!db_) return false;
  sqlite3_stmt* st = nullptr;
  if (sqlite3_prepare_v2(db_, "INSERT OR REPLACE INTO uploads(qso_id, service, at) VALUES(?,?,?)", -1, &st, nullptr) != SQLITE_OK) return false;
  const std::string now = nowUtc();
  sqlite3_bind_int64(st, 1, qsoId);
  sqlite3_bind_text(st, 2, service.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(st, 3, now.c_str(), -1, SQLITE_TRANSIENT);
  const bool ok = sqlite3_step(st) == SQLITE_DONE;
  sqlite3_finalize(st);
  return ok;
}

bool Logbook::markAllUploaded(const std::string& service) {
  if (!db_) return false;
  sqlite3_stmt* st = nullptr;
  const char* sql = "INSERT OR IGNORE INTO uploads(qso_id, service, at) SELECT id, ?, ? FROM qsos";
  if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return false;
  const std::string now = nowUtc();
  sqlite3_bind_text(st, 1, service.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(st, 2, now.c_str(), -1, SQLITE_TRANSIENT);
  const bool ok = sqlite3_step(st) == SQLITE_DONE;
  sqlite3_finalize(st);
  return ok;
}

std::vector<Qso> Logbook::notUploaded(const std::string& service, int limit) const {
  std::vector<Qso> v;
  if (!db_) return v;
  const std::string sql = std::string(kSelect) + " WHERE id NOT IN (SELECT qso_id FROM uploads WHERE service = ?) ORDER BY id LIMIT ?";
  sqlite3_stmt* st = nullptr;
  if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return v;
  sqlite3_bind_text(st, 1, service.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(st, 2, limit);
  while (sqlite3_step(st) == SQLITE_ROW) v.push_back(rowToQso(st));
  sqlite3_finalize(st);
  return v;
}

int Logbook::countNotUploaded(const std::string& service) const {
  if (!db_) return 0;
  sqlite3_stmt* st = nullptr;
  const char* sql = "SELECT COUNT(*) FROM qsos WHERE id NOT IN (SELECT qso_id FROM uploads WHERE service = ?)";
  if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return 0;
  sqlite3_bind_text(st, 1, service.c_str(), -1, SQLITE_TRANSIENT);
  int n = 0;
  if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
  sqlite3_finalize(st);
  return n;
}

}  // namespace gtty
