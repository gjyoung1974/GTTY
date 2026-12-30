// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Uploads to the online logbooks: the requests as text, the answers read, the logbook's
// record of what has been uploaded, and the whole path against stand-ins: a small HTTP
// server here for QRZ.com, Wavelog and World Radio League, a shell script for TQSL. Nothing leaves the machine.
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#else
#include <process.h>   // getpid
#endif

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "core/log/log_upload.h"
#include "core/net/socket_compat.h"
#include "check.h"

using namespace gtty;

namespace {

bool has(const std::string& s, const std::string& what) { return s.find(what) != std::string::npos; }

// Answers each request with what `answer` makes of it; keeps the requests.
struct HttpStandIn {
  int fd = -1;
  uint16_t port = 0;
  std::thread thread;
  std::atomic<bool> run{true};
  std::mutex mu;
  std::vector<std::string> requests;   // head and body
  std::function<std::pair<int, std::string>(const std::string& request)> answer;
  std::string extraHeaders;            // "Name: value\r\n"..., set by `answer` for the answer it gives

  bool start() {
    fd = net::socketFd(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (fd < 0 || bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || listen(fd, 8) != 0) return false;
    socklen_t len = sizeof a;
    getsockname(fd, reinterpret_cast<sockaddr*>(&a), &len);
    port = ntohs(a.sin_port);
    thread = std::thread([this] {
      while (run) {
        int c = accept(fd, nullptr, nullptr);
        if (c < 0) break;
        std::string req;
        char buf[4096];
        size_t want = std::string::npos;
        for (;;) {
          ssize_t n = recv(c, buf, sizeof buf, 0);
          if (n <= 0) break;
          req.append(buf, static_cast<size_t>(n));
          size_t head = req.find("\r\n\r\n");
          if (head == std::string::npos) continue;
          if (want == std::string::npos) {
            size_t cl = req.find("Content-Length:");
            want = head + 4 + (cl == std::string::npos ? 0 : static_cast<size_t>(std::atol(req.c_str() + cl + 15)));
          }
          if (req.size() >= want) break;
        }
        std::pair<int, std::string> a2{200, ""};
        extraHeaders.clear();
        if (answer) a2 = answer(req);
        { std::lock_guard<std::mutex> lk(mu); requests.push_back(req); }
        std::string out = "HTTP/1.1 " + std::to_string(a2.first) + " X\r\nContent-Type: text/plain\r\nConnection: close\r\n" + extraHeaders + "Content-Length: " +
                          std::to_string(a2.second.size()) + "\r\n\r\n" + a2.second;
        ssize_t ignored = send(c, out.data(), out.size(), net::sendFlags());
        (void)ignored;
        net::closeFd(c);
      }
    });
    return true;
  }
  ~HttpStandIn() {
    run = false;
#ifdef _WIN32
    if (fd >= 0) net::closeFd(fd);   // ends the accept() that waits on it
#else
    if (fd >= 0) { shutdown(fd, SHUT_RDWR); close(fd); }
#endif
    if (thread.joinable()) thread.join();
  }
  std::string url() const { return "http://127.0.0.1:" + std::to_string(port); }
};

Qso qso(int64_t id, const std::string& call) {
  Qso q;
  q.id = id;
  q.timeUtc = "2026-03-14 15:09:26";
  q.call = call;
  q.band = "20m";
  q.mode = "RTTY";
  q.freqHz = 14085250;
  return q;
}

}  // namespace

int main() {
  CHECK_EQ(std::string(uploadServiceId(UploadService::Lotw)), std::string("lotw"));
  CHECK_EQ(std::string(uploadServiceName(UploadService::Qrz)), std::string("QRZ.com"));

  // ----------------------------------------------- QRZ.com: the request and the answers
  {
    const std::string body = qrzInsertBody("ABCD-0123", "<call:4>W1AW<band:3>20m<comment:5>a & b<EOR>\n");
    CHECK(body.rfind("KEY=ABCD-0123&ACTION=INSERT&ADIF=", 0) == 0);
    CHECK(has(body, "%3Ccall%3A4%3EW1AW"));
    CHECK(has(body, "a%20%26%20b"));                 // nothing of the record can end a field
    CHECK(!has(body, "\n") && !has(body, "%0A"));
    CHECK(!has(body, "OPTION"));                     // an insert, never a replace of what is there

    UploadResult r = parseQrzResponse("RESULT=OK&LOGID=130877825&COUNT=1");
    CHECK(r.accepted && !r.duplicate && !r.retryLater);
    r = parseQrzResponse("RESULT=REPLACE&LOGID=130877825&COUNT=1\n");
    CHECK(r.accepted);
    r = parseQrzResponse("RESULT=FAIL&REASON=Unable to add QSO to database: duplicate&EXTENDED=");
    CHECK(r.accepted && r.duplicate);
    r = parseQrzResponse("STATUS=FAIL&REASON=Unable to add QSO to database: duplicate&EXTENDED=");
    CHECK(r.accepted && r.duplicate);
    r = parseQrzResponse("RESULT=FAIL&REASON=wrong station_callsign for this logbook W1AW doesnt match book callsign K1ABC&EXTENDED=");
    CHECK(!r.accepted && !r.setupProblem);
    CHECK(has(r.message, "wrong station_callsign"));
    r = parseQrzResponse("RESULT=AUTH&REASON=invalid api key ABCD");
    CHECK(!r.accepted && r.setupProblem);
    CHECK(has(r.message, "API key") && has(r.message, "invalid api key"));
    r = parseQrzResponse("RESULT=FAIL&REASON=a+b%3Dc & d=e");   // escapes, and a reason with & and = in it
    CHECK_EQ(r.message, std::string("a b=c & d=e"));
    r = parseQrzResponse("");
    CHECK(!r.accepted);
    CHECK_EQ(r.message, std::string("no answer"));
    r = parseQrzResponse("<html><body>503 Service Unavailable</body></html>");
    CHECK(!r.accepted && has(r.message, "not understood"));
  }

  CHECK_EQ(std::string(uploadServiceId(UploadService::Wrl)), std::string("wrl"));
  CHECK_EQ(std::string(uploadServiceName(UploadService::Wrl)), std::string("World Radio League"));

  // ----------------------------------------------- World Radio League: the request and the answers
  {
    UploadConfig cfg;
    cfg.myCall = "N0CALL";
    cfg.myGrid = "EN82";
    cfg.wrlKey = " wrl_live_abc123\n";                 // pasted with what came along
    Qso q = qso(1, "W1AW");
    q.rstRcvd = "579";
    q.name = "Hiram \"Old Man\"";
    q.grid = "FN31pr";
    q.qth = "Newington";
    HttpRequest req = wrlContactRequest(cfg, q, "");
    CHECK_EQ(req.url, std::string("https://api.worldradioleague.com/v1/contacts"));
    CHECK(req.headers == std::vector<std::string>({"Accept: application/json", "Authorization: Bearer wrl_live_abc123",
                                                   "Content-Type: application/json"}));
    CHECK_EQ(req.body, std::string(R"({"programId":"gtty","call":"W1AW","timestamp":"2026-03-14T15:09:26Z","freq":14.085250,)"
                                   R"("band":"20m","mode":"RTTY","rstSent":"599","rstRcvd":"579","stationCallsign":"N0CALL",)"
                                   R"("myGridsquare":"EN82","name":"Hiram \"Old Man\"","gridsquare":"FN31pr","qth":"Newington"})"));
    CHECK(!has(req.body, "wrl_live"));                 // the key goes in the header only

    // The logbook by its id; the address as someone might type it.
    cfg.wrlUrl = "http://127.0.0.1:8080/v1/";
    req = wrlContactRequest(cfg, q, "3f2b8c1e-5d4a-4f6b-9a7c-2e1d0b9a8c7f");
    CHECK_EQ(req.url, std::string("http://127.0.0.1:8080/v1/contacts"));
    CHECK(has(req.body, R"({"programId":"gtty","logbookId":"3f2b8c1e-5d4a-4f6b-9a7c-2e1d0b9a8c7f","call":"W1AW")"));

    // One mode field: the submode where there is one. The exchange has no field: it goes in the notes.
    // Locators it would refuse the QSO for are left out, and what is too long is cut.
    cfg.myGrid = "nowhere";
    q.mode = "PSK31";
    q.grid = "ZZ99";
    q.comment = "first one";
    q.exchSent = "001";
    q.exchRcvd = "023 CT";
    q.qth = std::string(99, 'x') + "\xc3\xa9" + "y";    // the 100th byte is the first of a two-byte character
    req = wrlContactRequest(cfg, q, "");
    CHECK(has(req.body, R"("mode":"PSK31")"));
    CHECK(!has(req.body, "ridsquare"));
    CHECK(has(req.body, R"("notes":"first one; exchange sent 001, received 023 CT")"));
    CHECK(has(req.body, "\"qth\":\"" + std::string(99, 'x') + "\"}") || has(req.body, "\"qth\":\"" + std::string(99, 'x') + "\","));
    q.exchRcvd.clear();                                // only the serial gtty counted: not worth a note
    CHECK(has(wrlContactRequest(cfg, q, "").body, R"("notes":"first one")"));

    CHECK(wrlIsLogbookId("3f2b8c1e-5d4a-4f6b-9a7c-2e1d0b9a8c7f"));
    CHECK(!wrlIsLogbookId("Home"));
    CHECK(!wrlIsLogbookId("3f2b8c1e-5d4a-4f6b-9a7c-2e1d0b9a8c7"));
    CHECK(!wrlIsLogbookId("3f2b8c1e 5d4a 4f6b 9a7c 2e1d0b9a8c7f"));

    // The answers, as the API's description gives them.
    UploadResult r = parseWrlResponse(201, R"({"data":{"id":"3f2b8c1e-5d4a-4f6b-9a7c-2e1d0b9a8c7f","call":"W1AW","enrichment":"pending"},)"
                                           R"("meta":{"logbookResolution":"sole"},"error":null})");
    CHECK(r.accepted && !r.duplicate && !r.retryLater && !r.setupProblem);
    r = parseWrlResponse(409, R"({"data":null,"meta":null,"error":{"code":"DUPLICATE_CONTACT","message":"This QSO is already in the )"
                              R"(operator's log.","existingContactId":"3f2b8c1e-5d4a-4f6b-9a7c-2e1d0b9a8c7f","hint":"A contact with..."}})");
    CHECK(r.accepted && r.duplicate);
    r = parseWrlResponse(409, R"({"data":null,"meta":null,"error":{"code":"CONFLICT","message":"The logbook is locked."}})");
    CHECK(!r.accepted && r.setupProblem);
    CHECK_EQ(r.message, std::string("The logbook is locked"));
    r = parseWrlResponse(401, R"({"data":null,"meta":null,"error":{"code":"INVALID_KEY","message":"The API key is not valid.",)"
                              R"("hint":"Check for truncation or extra whitespace when copying the key.","requestId":"379f8bce"}})");
    CHECK(!r.accepted && r.setupProblem && !r.retryLater);
    CHECK_EQ(r.message, std::string("the API key was not accepted (The API key is not valid)"));
    r = parseWrlResponse(403, R"({"data":null,"meta":null,"error":{"code":"MEMBERSHIP_REQUIRED","message":"This account's tier is not permitted to use the API."}})");
    CHECK(!r.accepted && r.setupProblem);
    CHECK(has(r.message, "tier is not permitted"));
    r = parseWrlResponse(404, R"({"data":null,"meta":null,"error":{"code":"NOT_FOUND","message":"No such logbook.","field":"logbookId"}})");
    CHECK(!r.accepted && r.setupProblem);
    CHECK_EQ(r.message, std::string("No such logbook (logbookId)"));
    r = parseWrlResponse(422, R"({"data":null,"meta":null,"error":{"code":"LOGBOOK_REQUIRED","message":"This account has several logbooks )"
                              R"(and no default, so the destination is ambiguous.","field":"logbookId","hint":"Send `logbookId` explicitly"}})");
    CHECK(!r.accepted && r.setupProblem);
    CHECK(has(r.message, "Preferences") && has(r.message, "several logbooks"));
    // Something wrong with this one QSO: the next may well be taken.
    r = parseWrlResponse(422, R"({"data":null,"meta":null,"error":{"code":"VALIDATION_ERROR","message":"Expected an ISO-8601 UTC timestamp.","field":"timestamp"}})");
    CHECK(!r.accepted && !r.setupProblem && !r.retryLater);
    CHECK_EQ(r.message, std::string("Expected an ISO-8601 UTC timestamp"));
    r = parseWrlResponse(400, R"({"data":null,"meta":null,"error":{"code":"VALIDATION_ERROR","message":"Unrecognised field \"grid_square\".","field":"grid_square"}})");
    CHECK(!r.accepted && !r.setupProblem);
    CHECK_EQ(r.message, std::string("Unrecognised field \"grid_square\""));
    r = parseWrlResponse(429, R"({"data":null,"meta":null,"error":{"code":"RATE_LIMITED","message":"Daily API quota exhausted.","hint":"Retry after 2026-08-06T00:00:00.000Z."}})");
    CHECK(!r.accepted && r.retryLater && !r.setupProblem);
    CHECK(has(r.message, "Daily API quota exhausted") && has(r.message, "2026-08-06"));
    r = parseWrlResponse(500, R"({"data":null,"meta":null,"error":{"code":"INTERNAL_ERROR","message":"An unexpected error occurred."}})");
    CHECK(!r.accepted && r.retryLater);
    r = parseWrlResponse(502, "<html>Bad Gateway</html>");
    CHECK(!r.accepted && r.retryLater);
    CHECK_EQ(r.message, std::string("HTTP 502"));
    r = parseWrlResponse(400, "");
    CHECK(!r.accepted && !r.retryLater);
    CHECK_EQ(r.message, std::string("HTTP 400"));

    // The logbooks, to find one by its name.
    cfg.wrlUrl = "https://api.worldradioleague.com";
    CHECK_EQ(wrlLogbooksRequest(cfg, "").url, std::string("https://api.worldradioleague.com/v1/logbooks?limit=100"));
    CHECK_EQ(wrlLogbooksRequest(cfg, "a+b/c=").url, std::string("https://api.worldradioleague.com/v1/logbooks?limit=100&cursor=a%2Bb%2Fc%3D"));
    CHECK(wrlLogbooksRequest(cfg, "").headers == std::vector<std::string>({"Accept: application/json", "Authorization: Bearer wrl_live_abc123"}));
    std::vector<WrlLogbook> all;
    std::string next = "x";
    CHECK(parseWrlLogbooks(R"({"data":[{"id":"11111111-1111-4111-8111-111111111111","name":"Home","description":"the \"id\": of {things}, [and] more",)"
                           R"("defaultCallSign":null,"isLocked":false,"createdAt":"2026-01-02T03:04:05Z"},)"
                           "\n {\"name\" : \"POTA 2026\", \"tags\":[{\"id\":\"no\"}], \"id\" : \"22222222-2222-4222-8222-222222222222\"}],"
                           R"("meta":{"count":2,"limit":100,"nextCursor":"abc=="},"error":null})", all, next));
    CHECK_EQ(all.size(), size_t{2});
    if (all.size() == 2) {
      CHECK(all[0].id == "11111111-1111-4111-8111-111111111111" && all[0].name == "Home");
      CHECK(all[1].id == "22222222-2222-4222-8222-222222222222" && all[1].name == "POTA 2026");
    }
    CHECK_EQ(next, std::string("abc=="));
    CHECK(parseWrlLogbooks(R"({"data":[],"meta":{"count":0,"limit":100,"nextCursor":null},"error":null})", all, next));
    CHECK(all.size() == 2 && next.empty());
    CHECK(!parseWrlLogbooks(R"({"data":null,"meta":null,"error":{"code":"INVALID_KEY","message":"no"}})", all, next));
    CHECK(!parseWrlLogbooks(R"({"data":[{"id":"1111)", all, next));
    CHECK(!parseWrlLogbooks("", all, next));
    std::string id, err;
    CHECK(wrlFindLogbook(all, " pota 2026 ", id, err));
    CHECK_EQ(id, std::string("22222222-2222-4222-8222-222222222222"));
    CHECK(!wrlFindLogbook(all, "Contest", id, err));
    CHECK(id.empty() && has(err, "Contest") && has(err, "Home, POTA 2026"));
    all.push_back({"33333333-3333-4333-8333-333333333333", "home"});
    CHECK(!wrlFindLogbook(all, "Home", id, err));
    CHECK(has(err, "more than one"));
    CHECK(!wrlFindLogbook({}, "Home", id, err));
    CHECK(has(err, "none"));
  }

  // ----------------------------------------------- Wavelog: addresses, requests, answers
  {
    CHECK(wavelogIsV2("wl2_abc"));
    CHECK(!wavelogIsV2("wl65f0a1"));
    CHECK_EQ(wavelogEndpoint("https://log.example.org", true), std::string("https://log.example.org/index.php/api/v2/qso"));
    CHECK_EQ(wavelogEndpoint("https://log.example.org/", false), std::string("https://log.example.org/index.php/api/qso"));
    CHECK_EQ(wavelogEndpoint(" https://example.org/wavelog/index.php/ ", true), std::string("https://example.org/wavelog/index.php/api/v2/qso"));
    CHECK_EQ(wavelogEndpoint("https://example.org/index.php/api/qso", true), std::string("https://example.org/index.php/api/v2/qso"));
    CHECK_EQ(wavelogEndpoint("log.example.org", false), std::string("https://log.example.org/index.php/api/qso"));
    CHECK_EQ(wavelogEndpoint("http://192.168.1.5:8086", true), std::string("http://192.168.1.5:8086/index.php/api/v2/qso"));
    CHECK_EQ(wavelogEndpoint("", true), std::string(""));

    UploadConfig cfg;
    cfg.wavelogUrl = "https://log.example.org";
    cfg.wavelogStationId = 3;
    cfg.wavelogKey = "wl2_secret";
    HttpRequest req = wavelogRequest(cfg, "<call:4>W1AW<comment:9>say \"hi\"\n<EOR>");
    CHECK_EQ(req.url, std::string("https://log.example.org/index.php/api/v2/qso"));
    bool bearer = false;
    for (const auto& h : req.headers) bearer = bearer || h == "Authorization: Bearer wl2_secret";
    CHECK(bearer);
    CHECK(!has(req.body, "wl2_secret"));             // v2: the token is in the header only
    CHECK(has(req.body, "\"station_profile_id\":3"));
    CHECK(has(req.body, "\"import_type\":\"adif\""));
    CHECK(has(req.body, "\"adif\":\"<call:4>W1AW<comment:9>say \\\"hi\\\"\\n<EOR>\""));

    cfg.wavelogKey = "wl65f0a1";
    req = wavelogRequest(cfg, "<call:4>W1AW<EOR>");
    CHECK_EQ(req.url, std::string("https://log.example.org/index.php/api/qso"));
    for (const auto& h : req.headers) CHECK(!has(h, "Authorization"));
    CHECK(has(req.body, "\"key\":\"wl65f0a1\""));
    CHECK(has(req.body, "\"station_profile_id\":\"3\""));
    CHECK(has(req.body, "\"type\":\"adif\""));
    CHECK(has(req.body, "\"string\":\"<call:4>W1AW<EOR>\""));

    // API v2
    UploadResult r = parseWavelogResponse(true, 201, R"({"data":{"parsed":1,"imported":1,"skipped":0,"messages":[]},"meta":{}})");
    CHECK(r.accepted && !r.duplicate);
    r = parseWavelogResponse(true, 201, R"({"data": {"parsed": 1, "imported": 0, "skipped": 1, "messages": []}})");
    CHECK(r.accepted && r.duplicate);
    r = parseWavelogResponse(true, 401, R"({"error":{"code":"invalid_token","message":"Unknown token"}})");
    CHECK(!r.accepted && r.setupProblem && has(r.message, "token was not accepted") && has(r.message, "Unknown token"));
    r = parseWavelogResponse(true, 403, R"({"error":{"code":"insufficient_scope","message":"Token is missing the required scope: qso:write","details":{"required_scope":"qso:write"}}})");
    CHECK(!r.accepted && r.setupProblem && has(r.message, "qso:write"));
    r = parseWavelogResponse(true, 403, R"({"error":{"code":"forbidden","message":"station_profile_id does not belong to the API key owner"}})");
    CHECK(!r.accepted && has(r.message, "station location"));
    r = parseWavelogResponse(true, 400, R"({"error":{"code":"validation_error","message":"No valid QSO records found in ADIF"}})");
    CHECK(!r.accepted && !r.setupProblem && !r.retryLater);
    CHECK_EQ(r.message, std::string("No valid QSO records found in ADIF"));
    r = parseWavelogResponse(true, 429, R"({"error":{"code":"rate_limited","message":"Too many requests","details":{"retry_after":30}}})");
    CHECK(!r.accepted && r.retryLater);
    r = parseWavelogResponse(true, 404, "<html>Not Found</html>");
    CHECK(!r.accepted && r.setupProblem && has(r.message, "3.1"));
    r = parseWavelogResponse(true, 502, "");
    CHECK(!r.accepted && r.retryLater);
    r = parseWavelogResponse(true, 200, "");
    CHECK(!r.accepted && has(r.message, "no answer"));

    // The older API
    r = parseWavelogResponse(false, 201, R"({"status":"created","type":"adif","string":"","adif_count":1,"adif_errors":0,"messages":[""]})");
    CHECK(r.accepted);
    r = parseWavelogResponse(false, 401, R"({"status":"failed","reason":"missing or wrong api key"})");
    CHECK(!r.accepted && r.setupProblem);
    CHECK_EQ(r.message, std::string("missing or wrong api key"));
    r = parseWavelogResponse(false, 401, R"({"status":"failed","reason":"station id does not belong to the API key owner."})");
    CHECK(!r.accepted && has(r.message, "station id"));
    r = parseWavelogResponse(false, 400, R"({"status":"abort","type":"adif","string":"","adif_count":1,"adif_errors":1,"messages":["","Date\/Time: 2026-03-14<br>Call: W1AW<br>Duplicate for station"]})");
    CHECK(r.accepted && r.duplicate);
    r = parseWavelogResponse(false, 400, R"({"status":"abort","adif_count":1,"adif_errors":1,"messages":["","QSO on 2026-03-14: You tried to import a QSO without valid date."]})");
    CHECK(!r.accepted && has(r.message, "without valid date"));
    r = parseWavelogResponse(false, 200, R"({"status":"failed","reason":"wrong JSON"})");
    CHECK(!r.accepted);
    r = parseWavelogResponse(false, 200, "");        // what it answers to a body it does not take
    CHECK(!r.accepted && has(r.message, "no answer"));
  }

  // ----------------------------------------------- LoTW: the command and what TQSL's status says
  {
    UploadConfig cfg;
    auto argv = tqslCommand(cfg, "/tmp/x.adi");
    CHECK(argv == std::vector<std::string>({"tqsl", "-d", "-u", "-a", "compliant", "-x", "/tmp/x.adi"}));
    cfg.tqslPath = "/opt/tqsl/bin/tqsl";
    cfg.lotwLocation = " Home QTH ";
    argv = tqslCommand(cfg, "/tmp/x.adi");
    CHECK(argv == std::vector<std::string>({"/opt/tqsl/bin/tqsl", "-d", "-u", "-a", "compliant", "-x", "-l", "Home QTH", "/tmp/x.adi"}));

    CHECK(tqslResult(0, "").accepted);
    CHECK(tqslResult(8, "").accepted && tqslResult(8, "").duplicate);
    CHECK(tqslResult(9, "").accepted && !tqslResult(9, "").duplicate);
    for (int code : {1, 2, 4, 5, 6, 7, 10, 42}) CHECK(!tqslResult(code, "").accepted && !tqslResult(code, "").retryLater);
    for (int code : {3, 11}) CHECK(!tqslResult(code, "").accepted && tqslResult(code, "").retryLater);
    UploadResult r = tqslResult(10, "Warning: something\nStation location 'Hom' is not defined\n");
    CHECK(has(r.message, "Station Location") && has(r.message, "'Hom' is not defined"));

    const std::string file = adifFile({qso(1, "W1AW"), qso(2, "K1ABC")}, "N0CALL", "EM48");
    CHECK(file[0] != '<');                           // a header, so the first tag is not taken for a QSO's
    CHECK(has(file, "<EOH>"));
    CHECK(has(file, "<call:4>W1AW") && has(file, "<call:5>K1ABC"));
    CHECK(has(file, "<qso_date:8>20260314") && has(file, "<time_on:6>150926"));
    CHECK(has(file, "<band:3>20m") && has(file, "<mode:4>RTTY") && has(file, "<freq:9>14.085250"));
    CHECK(has(file, "<station_callsign:6>N0CALL"));
    size_t n = 0;
    for (size_t at = 0; (at = file.find("<EOR>", at)) != std::string::npos; ++at) ++n;
    CHECK_EQ(n, size_t{2});
  }

  // ----------------------------------------------- running a program
  {
#ifdef _WIN32
    const std::vector<std::string> sayAndFail{"cmd", "/c", "echo out& echo err 1>&2& exit 9"};
    const std::vector<std::string> sleeper{"ping", "-n", "30", "127.0.0.1"};
    const std::vector<std::string> reader{"cmd", "/c", "set /p x= & echo no-input"};
#else
    const std::vector<std::string> sayAndFail{"/bin/sh", "-c", "echo out; echo err >&2; exit 9"};
    const std::vector<std::string> sleeper{"/bin/sh", "-c", "sleep 30"};
    const std::vector<std::string> reader{"/bin/sh", "-c", "read x || echo no-input"};
#endif
    int status = -1;
    std::string out, err;
    CHECK(runProgram(sayAndFail, 10, status, out, err));
    CHECK_EQ(status, 9);
    CHECK(has(out, "out") && has(out, "err"));
    CHECK(!runProgram({"/no/such/gtty-program"}, 10, status, out, err));
    CHECK(has(err, "/no/such/gtty-program"));
    auto t0 = std::chrono::steady_clock::now();
    CHECK(!runProgram(sleeper, 1, status, out, err));
    CHECK(has(err, "did not finish"));
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
    // Told to stop while it runs: ended, and no answer.
    std::atomic<bool> cancel{false};
    std::thread stopper([&] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); cancel = true; });
    t0 = std::chrono::steady_clock::now();
    CHECK(!runProgram(sleeper, 60, status, out, err, &cancel));
    stopper.join();
    CHECK(has(err, "stopped"));
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
    CHECK(runProgram(reader, 10, status, out, err));   // nothing to read: it cannot wait for the keyboard
    CHECK(has(out, "no-input"));
  }

  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / ("gtty-test-upload-" + std::to_string(getpid()));
  fs::remove_all(dir);
  fs::create_directories(dir);

  // ----------------------------------------------- the logbook's record of uploads
  {
    Logbook lb;
    std::string err;
    CHECK(lb.open((dir / "log.sqlite").string(), err));
    Qso a = qso(0, "W1AW"), b = qso(0, "K1ABC"), c = qso(0, "DL1ABC");
    CHECK(lb.add(a, err) && lb.add(b, err) && lb.add(c, err));
    CHECK_EQ(lb.countNotUploaded("qrz"), 3);
    auto pending = lb.notUploaded("qrz", 100);
    CHECK_EQ(pending.size(), size_t{3});
    if (pending.size() == 3) { CHECK_EQ(pending[0].call, std::string("W1AW")); CHECK_EQ(pending[2].call, std::string("DL1ABC")); }   // oldest first
    CHECK_EQ(lb.notUploaded("qrz", 2).size(), size_t{2});
    CHECK(lb.markUploaded(b.id, "qrz"));
    CHECK(lb.markUploaded(b.id, "qrz"));               // twice is once
    CHECK_EQ(lb.countNotUploaded("qrz"), 2);
    CHECK_EQ(lb.countNotUploaded("lotw"), 3);          // each logbook on its own
    pending = lb.notUploaded("qrz", 100);
    CHECK(pending.size() == 2 && pending[0].call == "W1AW" && pending[1].call == "DL1ABC");
    CHECK(lb.markAllUploaded("lotw"));
    CHECK_EQ(lb.countNotUploaded("lotw"), 0);
    Qso d = qso(0, "JA1ABC");
    CHECK(lb.add(d, err));                             // logged after "all": pending again
    CHECK_EQ(lb.countNotUploaded("lotw"), 1);
    CHECK_EQ(lb.count(), 4);
    lb.close();
    Logbook again;
    CHECK(again.open((dir / "log.sqlite").string(), err));
    CHECK_EQ(again.countNotUploaded("qrz"), 3);
    CHECK_EQ(again.countNotUploaded("lotw"), 1);
    Logbook closed;
    CHECK(!closed.markUploaded(1, "qrz"));
    CHECK_EQ(closed.countNotUploaded("qrz"), 0);
    CHECK(closed.notUploaded("qrz", 5).empty());
  }

  // ----------------------------------------------- LoTW through a stand-in for TQSL
  {
    // Notes its arguments and the file it was given; its exit status is in a file beside it.
#ifdef _WIN32
    const fs::path tqsl = dir / "tqsl.cmd";
    {
      std::ofstream f(tqsl, std::ios::binary);
      f << "@echo off\r\nset d=%~dp0\r\nbreak > \"%d%args\"\r\n:next\r\nif \"%~1\"==\"\" goto done\r\n"
           ">>\"%d%args\" echo %~1\r\nset last=%~1\r\nshift\r\ngoto next\r\n:done\r\n"
           "copy /y \"%last%\" \"%d%log.adi\" >nul\r\necho signing %last%\r\nset /p s=<\"%d%status\"\r\nexit %s%\r\n";
    }
#else
    const fs::path tqsl = dir / "tqsl";
    {
      std::ofstream f(tqsl);
      f << "#!/bin/sh\nd=$(dirname \"$0\")\nprintf '%s\\n' \"$@\" > \"$d/args\"\nfor a; do last=$a; done\ncp \"$last\" \"$d/log.adi\"\n"
           "echo \"signing $last\"\nexit $(cat \"$d/status\")\n";
    }
    chmod(tqsl.c_str(), 0755);
#endif
    auto setStatus = [&](int s) { std::ofstream(dir / "status") << s; };
    UploadConfig cfg;
    cfg.myCall = "N0CALL";
    cfg.tqslPath = tqsl.string();
    cfg.lotwLocation = "Home";
    std::vector<int64_t> ids;
    UploadResult got;
    int calls = 0;
    auto each = [&](const std::vector<int64_t>& i, const UploadResult& r) { ids = i; got = r; ++calls; };

    setStatus(0);
    uploadQsos(UploadService::Lotw, cfg, {qso(5, "W1AW"), qso(6, "K1ABC")}, each);
    CHECK_EQ(calls, 1);                                // one run of TQSL for all of them
    CHECK(ids == std::vector<int64_t>({5, 6}));
    CHECK(got.accepted);
    std::stringstream args, log;
    args << std::ifstream(dir / "args").rdbuf();
    log << std::ifstream(dir / "log.adi").rdbuf();
    CHECK(args.str().rfind("-d\n-u\n-a\ncompliant\n-x\n-l\nHome\n", 0) == 0);
    CHECK(has(log.str(), "<call:4>W1AW") && has(log.str(), "<call:5>K1ABC") && has(log.str(), "<EOH>"));
    // The file TQSL was given is gone again.
    std::string given = args.str().substr(args.str().rfind('\n', args.str().size() - 2) + 1);
    given.pop_back();
    CHECK(has(given, "gtty-lotw-") && !fs::exists(given));

    setStatus(8);
    uploadQsos(UploadService::Lotw, cfg, {qso(5, "W1AW")}, each);
    CHECK(got.accepted && got.duplicate);
    setStatus(11);
    uploadQsos(UploadService::Lotw, cfg, {qso(5, "W1AW")}, each);
    CHECK(!got.accepted && got.retryLater);
    setStatus(2);
    uploadQsos(UploadService::Lotw, cfg, {qso(5, "W1AW")}, each);
    CHECK(!got.accepted && has(got.message, "rejected") && has(got.message, "signing"));
    cfg.tqslPath = (dir / "no-tqsl-here").string();
    uploadQsos(UploadService::Lotw, cfg, {qso(5, "W1AW")}, each);
    CHECK(!got.accepted && has(got.message, "no-tqsl-here") && has(got.message, "TQSL"));
    calls = 0;
    uploadQsos(UploadService::Lotw, cfg, {}, each);    // nothing to upload: TQSL is not run
    CHECK_EQ(calls, 0);
  }

  // ----------------------------------------------- QRZ.com and Wavelog over HTTP
  if (!httpAvailable()) {
    std::printf("built without libcurl: the HTTP uploads are not tested\n");
  } else {
    HttpStandIn server;
    CHECK(server.start());
    UploadConfig cfg;
    cfg.myCall = "N0CALL";
    cfg.userAgent = "gtty/test (N0CALL)";
    cfg.qrzKey = "KEY-1";
    cfg.qrzUrl = server.url() + "/api";
    std::vector<std::pair<int64_t, UploadResult>> got;
    auto each = [&](const std::vector<int64_t>& i, const UploadResult& r) { for (auto id : i) got.push_back({id, r}); };

    // QRZ.com: one request a QSO; a duplicate counts as there; a refused key ends the run.
    server.answer = [](const std::string& req) -> std::pair<int, std::string> {
      if (has(req, "K1ABC")) return {200, "RESULT=FAIL&REASON=Unable to add QSO to database: duplicate&EXTENDED="};
      if (has(req, "DL1BAD")) return {200, "RESULT=AUTH&REASON=invalid api key"};
      return {200, "RESULT=OK&LOGID=1&COUNT=1"};
    };
    uploadQsos(UploadService::Qrz, cfg, {qso(1, "W1AW"), qso(2, "K1ABC"), qso(3, "DL1BAD"), qso(4, "JA1ABC")}, each);
    CHECK_EQ(got.size(), size_t{3});
    if (got.size() == 3) {
      CHECK(got[0].first == 1 && got[0].second.accepted && !got[0].second.duplicate);
      CHECK(got[1].first == 2 && got[1].second.accepted && got[1].second.duplicate);
      CHECK(got[2].first == 3 && !got[2].second.accepted && got[2].second.setupProblem);
    }
    {
      std::lock_guard<std::mutex> lk(server.mu);
      CHECK_EQ(server.requests.size(), size_t{3});
      if (!server.requests.empty()) {
        const std::string& r = server.requests[0];
        CHECK(r.rfind("POST /api HTTP/1.1", 0) == 0);
        CHECK(has(r, "User-Agent: gtty/test (N0CALL)"));
        CHECK(has(r, "Content-Type: application/x-www-form-urlencoded"));
        CHECK(has(r, "KEY=KEY-1&ACTION=INSERT&ADIF=%3Ccall%3A4%3EW1AW"));
        CHECK(has(r, "station_callsign%3A6%3EN0CALL"));
      }
      server.requests.clear();
    }
    // A server in trouble: try again later, and leave the others for then.
    got.clear();
    server.answer = [](const std::string&) -> std::pair<int, std::string> { return {503, "busy"}; };
    uploadQsos(UploadService::Qrz, cfg, {qso(1, "W1AW"), qso(2, "K1ABC")}, each);
    CHECK(got.size() == 1 && !got[0].second.accepted && got[0].second.retryLater);
    got.clear();
    cfg.qrzKey.clear();                                // no key: nothing is sent
    { std::lock_guard<std::mutex> lk(server.mu); server.requests.clear(); }
    uploadQsos(UploadService::Qrz, cfg, {qso(1, "W1AW")}, each);
    CHECK(got.size() == 1 && got[0].second.setupProblem);
    { std::lock_guard<std::mutex> lk(server.mu); CHECK(server.requests.empty()); }

    // Wavelog, API v2
    got.clear();
    cfg.wavelogUrl = server.url();
    cfg.wavelogKey = "wl2_token";
    cfg.wavelogStationId = 2;
    server.answer = [](const std::string& req) -> std::pair<int, std::string> {
      if (!has(req, "Authorization: Bearer wl2_token")) return {401, R"({"error":{"code":"unauthorized","message":"No token"}})"};
      if (has(req, "K1ABC")) return {201, R"({"data":{"parsed":1,"imported":0,"skipped":1,"messages":[]}})"};
      return {201, R"({"data":{"parsed":1,"imported":1,"skipped":0,"messages":[]}})"};
    };
    uploadQsos(UploadService::Wavelog, cfg, {qso(1, "W1AW"), qso(2, "K1ABC")}, each);
    CHECK(got.size() == 2 && got[0].second.accepted && !got[0].second.duplicate && got[1].second.accepted && got[1].second.duplicate);
    {
      std::lock_guard<std::mutex> lk(server.mu);
      CHECK_EQ(server.requests.size(), size_t{2});
      if (!server.requests.empty()) {
        const std::string& r = server.requests[0];
        CHECK(r.rfind("POST /index.php/api/v2/qso HTTP/1.1", 0) == 0);
        CHECK(has(r, "Content-Type: application/json"));
        CHECK(has(r, "\"station_profile_id\":2,\"import_type\":\"adif\",\"adif\":\"<call:4>W1AW"));
      }
      server.requests.clear();
    }
    // Wavelog, the older API
    got.clear();
    cfg.wavelogKey = "wlkey";
    server.answer = [](const std::string& req) -> std::pair<int, std::string> {
      if (!has(req, "\"key\":\"wlkey\"")) return {401, R"({"status":"failed","reason":"missing or wrong api key"})"};
      return {201, R"({"status":"created","type":"adif","string":"","adif_count":1,"adif_errors":0,"messages":[""]})"};
    };
    uploadQsos(UploadService::Wavelog, cfg, {qso(1, "W1AW")}, each);
    CHECK(got.size() == 1 && got[0].second.accepted);
    {
      std::lock_guard<std::mutex> lk(server.mu);
      CHECK(server.requests.size() == 1 && server.requests[0].rfind("POST /index.php/api/qso HTTP/1.1", 0) == 0);
      CHECK(server.requests.size() == 1 && !has(server.requests[0], "Authorization"));
    }
    // Nobody there: try again later.
    got.clear();
    cfg.wavelogUrl = "http://127.0.0.1:1";
    uploadQsos(UploadService::Wavelog, cfg, {qso(1, "W1AW"), qso(2, "K1ABC")}, each);
    CHECK(got.size() == 1 && !got[0].second.accepted && got[0].second.retryLater);

    // World Radio League: one request a QSO to the default logbook; a duplicate counts as
    // there, a QSO it finds fault with is left and the next one tried.
    const std::string wrlOk = R"({"data":{"id":"3f2b8c1e-5d4a-4f6b-9a7c-2e1d0b9a8c7f","enrichment":"pending"},"meta":{},"error":null})";
    const std::string wrlDup = R"({"data":null,"meta":null,"error":{"code":"DUPLICATE_CONTACT","message":"This QSO is already in the operator's log.",)"
                               R"("existingContactId":"3f2b8c1e-5d4a-4f6b-9a7c-2e1d0b9a8c7f"}})";
    const std::string wrlBadKey = R"({"data":null,"meta":null,"error":{"code":"INVALID_KEY","message":"The API key is not valid."}})";
    auto requests = [&server] { std::lock_guard<std::mutex> lk(server.mu); return server.requests; };
    auto forget = [&server] { std::lock_guard<std::mutex> lk(server.mu); server.requests.clear(); };
    got.clear();
    forget();
    cfg.wrlUrl = server.url();
    cfg.wrlKey = "wrl_live_key";
    server.answer = [&](const std::string& req) -> std::pair<int, std::string> {
      if (!has(req, "Authorization: Bearer wrl_live_key")) return {401, wrlBadKey};
      if (has(req, "K1ABC")) return {409, wrlDup};
      if (has(req, "DL1BAD")) return {422, R"({"data":null,"meta":null,"error":{"code":"VALIDATION_ERROR","message":"Not a callsign.","field":"call"}})"};
      return {201, wrlOk};
    };
    uploadQsos(UploadService::Wrl, cfg, {qso(1, "W1AW"), qso(2, "K1ABC"), qso(3, "DL1BAD"), qso(4, "JA1ABC")}, each);
    CHECK_EQ(got.size(), size_t{4});
    if (got.size() == 4) {
      CHECK(got[0].first == 1 && got[0].second.accepted && !got[0].second.duplicate);
      CHECK(got[1].first == 2 && got[1].second.accepted && got[1].second.duplicate);
      CHECK(got[2].first == 3 && !got[2].second.accepted && !got[2].second.setupProblem);
      CHECK_EQ(got[2].second.message, std::string("Not a callsign"));   // what the service said
      CHECK(got[3].first == 4 && got[3].second.accepted);
    }
    {
      const auto reqs = requests();
      CHECK_EQ(reqs.size(), size_t{4});                // no logbook named: none asked for
      if (!reqs.empty()) {
        const std::string& r = reqs[0];
        CHECK(r.rfind("POST /v1/contacts HTTP/1.1", 0) == 0);
        CHECK(has(r, "User-Agent: gtty/test (N0CALL)"));
        CHECK(has(r, "Content-Type: application/json"));
        CHECK(has(r, R"({"programId":"gtty","call":"W1AW","timestamp":"2026-03-14T15:09:26Z","freq":14.085250,"band":"20m","mode":"RTTY")"));
        CHECK(has(r, R"("stationCallsign":"N0CALL")"));
      }
    }
    // A key it does not take ends the run; so does a server in trouble, to be tried again later.
    got.clear();
    forget();
    cfg.wrlKey = "wrl_live_other";
    uploadQsos(UploadService::Wrl, cfg, {qso(1, "W1AW"), qso(2, "K1ABC")}, each);
    CHECK(got.size() == 1 && got[0].first == 1 && got[0].second.setupProblem && has(got[0].second.message, "API key"));
    CHECK_EQ(requests().size(), size_t{1});
    got.clear();
    cfg.wrlKey = "wrl_live_key";
    server.answer = [](const std::string&) -> std::pair<int, std::string> { return {503, "busy"}; };
    uploadQsos(UploadService::Wrl, cfg, {qso(1, "W1AW"), qso(2, "K1ABC")}, each);
    CHECK(got.size() == 1 && !got[0].second.accepted && got[0].second.retryLater);
    // No key: nothing is sent.
    got.clear();
    forget();
    cfg.wrlKey.clear();
    uploadQsos(UploadService::Wrl, cfg, {qso(1, "W1AW")}, each);
    CHECK(got.size() == 1 && got[0].second.setupProblem);
    CHECK(requests().empty());
    cfg.wrlKey = "wrl_live_key";

    // A logbook by its name: looked up once for the run, over as many pages as there are,
    // and its id goes with every QSO.
    got.clear();
    forget();
    cfg.wrlLogbook = "pota 2026";
    server.answer = [&](const std::string& req) -> std::pair<int, std::string> {
      if (has(req, "GET /v1/logbooks?limit=100 HTTP"))
        return {200, R"({"data":[{"id":"11111111-1111-4111-8111-111111111111","name":"Home"}],"meta":{"count":1,"limit":100,"nextCursor":"p/2"},"error":null})"};
      if (has(req, "GET /v1/logbooks?limit=100&cursor=p%2F2 HTTP"))
        return {200, R"({"data":[{"id":"22222222-2222-4222-8222-222222222222","name":"POTA 2026"}],"meta":{"count":1,"limit":100,"nextCursor":null},"error":null})"};
      if (has(req, "POST /v1/contacts") && has(req, R"("logbookId":"22222222-2222-4222-8222-222222222222")")) return {201, wrlOk};
      return {404, R"({"data":null,"meta":null,"error":{"code":"NOT_FOUND","message":"No such logbook.","field":"logbookId"}})"};
    };
    uploadQsos(UploadService::Wrl, cfg, {qso(1, "W1AW"), qso(2, "K1ABC")}, each);
    CHECK(got.size() == 2 && got[0].second.accepted && got[1].second.accepted);
    {
      const auto reqs = requests();
      CHECK_EQ(reqs.size(), size_t{4});
      if (reqs.size() == 4) {
        CHECK(reqs[0].rfind("GET /v1/logbooks", 0) == 0 && has(reqs[0], "Authorization: Bearer wrl_live_key"));
        CHECK(reqs[1].rfind("GET /v1/logbooks", 0) == 0);
        CHECK(reqs[2].rfind("POST /v1/contacts", 0) == 0 && reqs[3].rfind("POST /v1/contacts", 0) == 0);
      }
    }
    // A name no logbook has: nothing is sent, and the names there are, are said.
    got.clear();
    forget();
    cfg.wrlLogbook = "Contest";
    uploadQsos(UploadService::Wrl, cfg, {qso(1, "W1AW"), qso(2, "K1ABC")}, each);
    CHECK(got.size() == 1 && got[0].first == 1 && got[0].second.setupProblem);
    if (!got.empty()) CHECK(has(got[0].second.message, "Contest") && has(got[0].second.message, "Home, POTA 2026"));
    for (const auto& r : requests()) CHECK(r.rfind("GET ", 0) == 0);
    // An id is used as it is: no list is asked for.
    got.clear();
    forget();
    cfg.wrlLogbook = "22222222-2222-4222-8222-222222222222";
    uploadQsos(UploadService::Wrl, cfg, {qso(1, "W1AW")}, each);
    CHECK(got.size() == 1 && got[0].second.accepted);
    CHECK(requests().size() == 1 && requests()[0].rfind("POST /v1/contacts", 0) == 0);
    cfg.wrlLogbook.clear();

    // Told to wait a moment (60 contacts a minute are taken): waited for, and the same QSO
    // sent again. Told to wait until tomorrow: left for the next upload.
    got.clear();
    forget();
    std::atomic<int> asked{0};
    server.answer = [&](const std::string&) -> std::pair<int, std::string> {
      if (++asked != 2) return {201, wrlOk};
      server.extraHeaders = "Retry-After: 1\r\n";
      return {429, R"({"data":null,"meta":null,"error":{"code":"RATE_LIMITED","message":"Too many requests."}})"};
    };
    const auto before = std::chrono::steady_clock::now();
    uploadQsos(UploadService::Wrl, cfg, {qso(1, "W1AW"), qso(2, "K1ABC"), qso(3, "JA1ABC")}, each);
    CHECK(std::chrono::steady_clock::now() - before >= std::chrono::milliseconds(900));
    CHECK(got.size() == 3 && got[0].second.accepted && got[1].first == 2 && got[1].second.accepted && got[2].second.accepted);
    {
      const auto reqs = requests();
      CHECK_EQ(reqs.size(), size_t{4});
      if (reqs.size() == 4) CHECK(has(reqs[1], "K1ABC") && has(reqs[2], "K1ABC") && has(reqs[3], "JA1ABC"));
    }
    got.clear();
    forget();
    server.answer = [&](const std::string&) -> std::pair<int, std::string> {
      server.extraHeaders = "Retry-After: 40000\r\n";
      return {429, R"({"data":null,"meta":null,"error":{"code":"RATE_LIMITED","message":"Daily API quota exhausted.","hint":"Retry after 2026-08-06T00:00:00.000Z."}})"};
    };
    uploadQsos(UploadService::Wrl, cfg, {qso(1, "W1AW"), qso(2, "K1ABC")}, each);
    CHECK(got.size() == 1 && !got[0].second.accepted && got[0].second.retryLater && has(got[0].second.message, "Daily API quota"));
    CHECK_EQ(requests().size(), size_t{1});
    // It keeps saying wait: twice is enough for one QSO.
    got.clear();
    forget();
    server.answer = [&](const std::string&) -> std::pair<int, std::string> {
      server.extraHeaders = "Retry-After: 1\r\n";
      return {429, R"({"data":null,"meta":null,"error":{"code":"RATE_LIMITED","message":"Too many requests."}})"};
    };
    uploadQsos(UploadService::Wrl, cfg, {qso(1, "W1AW"), qso(2, "K1ABC")}, each);
    CHECK(got.size() == 1 && got[0].second.retryLater);
    CHECK_EQ(requests().size(), size_t{3});
    // And the wait ends when the upload is stopped.
    {
      got.clear();
      server.answer = [&](const std::string&) -> std::pair<int, std::string> {
        server.extraHeaders = "Retry-After: 60\r\n";
        return {429, "{}"};
      };
      std::atomic<bool> cancel{false};
      std::thread stopper([&cancel] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); cancel = true; });
      const auto t0 = std::chrono::steady_clock::now();
      uploadQsos(UploadService::Wrl, cfg, {qso(1, "W1AW")}, each, &cancel);
      stopper.join();
      CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
      CHECK(got.empty());                              // nothing is said about what was cut short
    }
    // Nobody there: try again later.
    got.clear();
    cfg.wrlUrl = "http://127.0.0.1:1";
    uploadQsos(UploadService::Wrl, cfg, {qso(1, "W1AW"), qso(2, "K1ABC")}, each);
    CHECK(got.size() == 1 && !got[0].second.accepted && got[0].second.retryLater);
    cfg.wrlUrl = server.url();

    // ------------------------------------------- the queue
    cfg.qrzKey = "KEY-1";
    cfg.wavelogUrl = server.url();
    cfg.wavelogKey = "wl2_token";
    server.answer = [](const std::string& req) -> std::pair<int, std::string> {
      if (has(req, "/v1/contacts")) return {201, R"({"data":{"id":"x"},"meta":{},"error":null})"};
      if (has(req, "/api/v2/qso")) return {201, R"({"data":{"parsed":1,"imported":1,"skipped":0,"messages":[]}})"};
      return {200, "RESULT=OK&LOGID=1&COUNT=1"};
    };
    LogUploader up;
    std::mutex mu;
    std::vector<std::string> done;
    std::atomic<int> idle{0};
    up.onResult = [&](UploadService s, const std::vector<int64_t>& ids, const UploadResult& r) {
      std::lock_guard<std::mutex> lk(mu);
      for (auto id : ids) done.push_back(std::string(uploadServiceId(s)) + ":" + std::to_string(id) + (r.accepted ? ":ok" : ":no"));
    };
    up.onIdle = [&] { ++idle; };
    up.configure(cfg);
    up.add(UploadService::Qrz, {qso(1, "W1AW"), qso(2, "K1ABC")});
    up.add(UploadService::Wavelog, {qso(1, "W1AW")});
    up.add(UploadService::Wrl, {qso(1, "W1AW")});
    up.add(UploadService::Qrz, {});                    // nothing: not a job
    for (int i = 0; i < 500; ++i) {
      { std::lock_guard<std::mutex> lk(mu); if (done.size() == 4 && idle > 0) break; }
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    {
      std::lock_guard<std::mutex> lk(mu);
      CHECK(done == std::vector<std::string>({"qrz:1:ok", "qrz:2:ok", "wavelog:1:ok", "wrl:1:ok"}));   // in the order added
    }
    CHECK(idle >= 1);
    CHECK_EQ(up.queued(), size_t{0});
    up.stop();
    up.add(UploadService::Qrz, {qso(9, "W1AW")});      // and it starts again after a stop
    for (int i = 0; i < 500; ++i) {
      { std::lock_guard<std::mutex> lk(mu); if (done.size() == 5) break; }
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    { std::lock_guard<std::mutex> lk(mu); CHECK(done.size() == 5 && done[4] == "qrz:9:ok"); }
  }

  // ----------------------------------------------- stopping in the middle of a TQSL run
  {
#ifdef _WIN32
    const fs::path slow = dir / "slow-tqsl.cmd";
    { std::ofstream f(slow, std::ios::binary); f << "@ping -n 30 127.0.0.1 >nul\r\n"; }
#else
    const fs::path slow = dir / "slow-tqsl";
    { std::ofstream f(slow); f << "#!/bin/sh\nexec sleep 30\n"; }
    chmod(slow.c_str(), 0755);
#endif
    UploadConfig cfg;
    cfg.myCall = "N0CALL";
    cfg.tqslPath = slow.string();
    LogUploader up;
    std::atomic<int> results{0};
    up.onResult = [&](UploadService, const std::vector<int64_t>&, const UploadResult&) { ++results; };
    up.configure(cfg);
    up.add(UploadService::Lotw, {qso(1, "W1AW")});
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    auto t0 = std::chrono::steady_clock::now();
    up.stop();                                          // as when the window closes
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
    CHECK_EQ(results.load(), 0);                        // nothing is said about what was cut short: it stays to be uploaded
  }

  fs::remove_all(dir);
  TEST_MAIN_END();
}
