// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Logged QSOs sent on to the online logbooks: ARRL's Logbook of The World (signed and
// uploaded by the operator's own TQSL, run as a command), the QRZ.com logbook (its
// key=value API), Wavelog (its JSON API, v2 with a wl2_ token or the older one with a
// key) and World Radio League (its JSON API, one contact a request). The requests and the reading of the answers are plain functions, tested as text;
// LogUploader runs them one after the other on a thread of its own.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "core/log/logbook.h"

namespace gtty {

enum class UploadService { Lotw, Qrz, Wavelog, Wrl };
inline constexpr UploadService kUploadServices[] = {UploadService::Lotw, UploadService::Qrz, UploadService::Wavelog,
                                                    UploadService::Wrl};
const char* uploadServiceId(UploadService s);     // "lotw", "qrz", "wavelog", "wrl": the name in the logbook file
const char* uploadServiceName(UploadService s);   // "LoTW", "QRZ.com", "Wavelog", "World Radio League"

struct UploadResult {
  bool accepted = false;     // the logbook has the QSO: taken now, or it had it already
  bool duplicate = false;    // ... it had it already
  bool retryLater = false;   // not reached, or told to wait: the QSOs after this one are not tried now
  bool setupProblem = false; // the key, the address or the station is wrong: the others would fare the same
  std::string message;       // what the service said, for the operator
};

struct UploadConfig {
  std::string myCall, myGrid;
  std::string userAgent = "gtty";
  // LoTW
  std::string tqslPath = "tqsl";          // the TQSL program: a name on the PATH, or a path
  std::string lotwLocation;               // TQSL's Station Location; blank: the one TQSL has for the callsign
  int tqslTimeoutSec = 180;
  // QRZ.com logbook
  std::string qrzKey;
  std::string qrzUrl = "https://logbook.qrz.com/api";
  // Wavelog
  std::string wavelogUrl;                 // the site: https://log.example.org or https://example.org/wavelog
  std::string wavelogKey;                 // a wl2_ token (API v2) or a read/write API key (the older API)
  int wavelogStationId = 1;               // the station location's number
  // World Radio League
  std::string wrlKey;                     // wrl_live_...: one key for the whole account
  std::string wrlUrl = "https://api.worldradioleague.com";
  std::string wrlLogbook;                 // a logbook's name or its id; blank: the account's default logbook
};

// ---- QRZ.com
// The form body of ACTION=INSERT for one ADIF record.
std::string qrzInsertBody(const std::string& key, const std::string& adifRecord);
// "RESULT=OK&LOGID=130877825&COUNT=1", "RESULT=FAIL&REASON=...", "RESULT=AUTH&REASON=...".
UploadResult parseQrzResponse(const std::string& body);

// ---- Wavelog
struct HttpRequest {
  std::string url;
  std::vector<std::string> headers;       // "Name: value"
  std::string body;
};
// True for an API v2 token (they start "wl2_"); the older keys go to the older endpoint.
bool wavelogIsV2(const std::string& key);
// url as typed, with or without a trailing slash or index.php, to the endpoint for adding QSOs.
std::string wavelogEndpoint(const std::string& url, bool v2);
HttpRequest wavelogRequest(const UploadConfig& cfg, const std::string& adifRecords);
UploadResult parseWavelogResponse(bool v2, long httpStatus, const std::string& body);

// ---- World Radio League (https://worldradioleague.com/developer, API 1.1.0)
struct WrlLogbook { std::string id, name; };
// True for a logbook's id (a UUID) as against its name.
bool wrlIsLogbookId(const std::string& s);
// POST /v1/contacts for one QSO. `logbookId` blank: the account's default logbook.
HttpRequest wrlContactRequest(const UploadConfig& cfg, const Qso& q, const std::string& logbookId);
// 201 logged; 409 DUPLICATE_CONTACT: it has the QSO; otherwise {"error":{"code":...,"message":...}}.
UploadResult parseWrlResponse(long httpStatus, const std::string& body);
// GET /v1/logbooks, a page of them; `cursor` is the page before's nextCursor.
HttpRequest wrlLogbooksRequest(const UploadConfig& cfg, const std::string& cursor);
// The logbooks of one page and the cursor of the next ("" at the end). False: not such an answer.
bool parseWrlLogbooks(const std::string& body, std::vector<WrlLogbook>& out, std::string& nextCursor);
// The id of the logbook called `name` (case is not minded) among `all`. False with `err`
// when there is none, or more than one.
bool wrlFindLogbook(const std::vector<WrlLogbook>& all, const std::string& name, std::string& id, std::string& err);

// ---- LoTW
// The command that signs and uploads `adifPath`, without questions: tqsl -d -u -a compliant -x [-l location] file
std::vector<std::string> tqslCommand(const UploadConfig& cfg, const std::string& adifPath);
// What TQSL's exit status means. `output` is what it printed, quoted in the message where it helps.
UploadResult tqslResult(int exitStatus, const std::string& output);
// A whole ADIF file (header and records) of these QSOs, as TQSL and the import pages take it.
std::string adifFile(const std::vector<Qso>& qsos, const std::string& myCall, const std::string& myGrid);

// ---- doing it
// Runs a program and waits for it; its standard output and error come back in `output`.
// False with `err` when it could not be started, ran longer than timeoutSec (it is killed)
// or `cancel` became true while it ran (it is told to end).
bool runProgram(const std::vector<std::string>& argv, int timeoutSec, int& exitStatus, std::string& output, std::string& err,
                const std::atomic<bool>* cancel = nullptr);
#ifdef _WIN32
// Writes `content` to a new file in the temporary directory (run_program_win.cpp).
bool writeTempFile(const std::string& prefix, const std::string& suffix, const std::string& content, std::string& path, std::string& err);
#endif
// One HTTP POST. False with `err` when the server was not reached; an HTTP error status is an answer.
// `retryAfterSec`, when asked for, is the answer's Retry-After in seconds (0: none).
bool httpPost(const HttpRequest& req, const std::string& userAgent, long& status, std::string& response, std::string& err,
              long* retryAfterSec = nullptr);
// The same as a GET; the request's body is not sent.
bool httpGet(const HttpRequest& req, const std::string& userAgent, long& status, std::string& response, std::string& err,
             long* retryAfterSec = nullptr);
bool httpAvailable();   // built with libcurl

// One upload, blocking: all of `qsos` in one run for LoTW; QRZ.com, Wavelog and World Radio
// League one QSO at a time, `each` called after every one. World Radio League told to wait
// for up to kWrlMaxWaitSec is waited for, and the QSO sent again. Returns after the last, after the first that says
// retryLater or setupProblem, or once `cancel` is true (nothing is reported for what was cut short).
inline constexpr long kWrlMaxWaitSec = 90;
void uploadQsos(UploadService service, const UploadConfig& cfg, const std::vector<Qso>& qsos,
                const std::function<void(const std::vector<int64_t>& ids, const UploadResult& r)>& each,
                const std::atomic<bool>* cancel = nullptr);

class LogUploader {
 public:
  LogUploader() = default;
  ~LogUploader();
  LogUploader(const LogUploader&) = delete;
  LogUploader& operator=(const LogUploader&) = delete;

  void configure(const UploadConfig& cfg);       // for the uploads added from now on
  void add(UploadService service, std::vector<Qso> qsos);
  void stop();                                   // waits for the HTTP request in hand, ends a TQSL run, drops the rest
  size_t queued() const;

  // Both run on the uploader's thread. onResult: the QSOs with these ids, and what became
  // of them. onIdle: the queue has run empty.
  std::function<void(UploadService service, const std::vector<int64_t>& ids, const UploadResult& r)> onResult;
  std::function<void()> onIdle;

 private:
  struct Job { UploadService service; UploadConfig cfg; std::vector<Qso> qsos; };
  void loop();
  mutable std::mutex mu_;
  std::condition_variable cv_;
  std::deque<Job> jobs_;
  std::thread thread_;
  bool run_ = false;
  std::atomic<bool> cancel_{false};
  UploadConfig cfg_;
};

}  // namespace gtty
