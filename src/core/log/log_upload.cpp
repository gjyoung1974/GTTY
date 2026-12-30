// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/log/log_upload.h"

#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef GTTY_HAVE_CURL
#include <curl/curl.h>
#endif

#include "core/log/adif.h"

namespace gtty {

const char* uploadServiceId(UploadService s) {
  switch (s) {
    case UploadService::Lotw: return "lotw";
    case UploadService::Qrz: return "qrz";
    case UploadService::Wavelog: return "wavelog";
    case UploadService::Wrl: return "wrl";
  }
  return "";
}

const char* uploadServiceName(UploadService s) {
  switch (s) {
    case UploadService::Lotw: return "LoTW";
    case UploadService::Qrz: return "QRZ.com";
    case UploadService::Wavelog: return "Wavelog";
    case UploadService::Wrl: return "World Radio League";
  }
  return "";
}

namespace {

std::string percentEncode(const std::string& s) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += static_cast<char>(c);
    else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
  }
  return out;
}

std::string percentDecode(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '+') out += ' ';
    else if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
             std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
      out += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
      i += 2;
    } else out += s[i];
  }
  return out;
}

std::string lower(std::string s) {
  for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string trimmed(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// The last line or two of what a program printed, short enough for a toast.
std::string lastLines(const std::string& text, size_t max = 200) {
  std::string t = trimmed(text);
  if (t.size() > max) {
    t = t.substr(t.size() - max);
    size_t nl = t.find('\n');
    if (nl != std::string::npos) t = t.substr(nl + 1);
  }
  for (auto& c : t) if (c == '\n' || c == '\r') c = ' ';
  return t;
}

std::string jsonEscape(const std::string& s) {
  std::string out;
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
        else out += static_cast<char>(c);
    }
  }
  return out;
}

// The answers read here are small and flat enough to be searched for a key: no JSON
// parser. A string starting at `at` (on its opening quote); `at` is left after it.
std::string jsonStringAt(const std::string& j, size_t& at) {
  std::string out;
  for (++at; at < j.size() && j[at] != '"'; ++at) {
    if (j[at] != '\\' || at + 1 >= j.size()) { out += j[at]; continue; }
    char e = j[++at];
    if (e == 'n') out += '\n';
    else if (e == 't') out += '\t';
    else if (e == 'r') out += '\r';
    else if (e == 'u' && at + 4 < j.size()) {
      unsigned cp = static_cast<unsigned>(std::strtoul(j.substr(at + 1, 4).c_str(), nullptr, 16));
      at += 4;
      if (cp < 0x80) out += static_cast<char>(cp);
      else if (cp < 0x800) { out += static_cast<char>(0xc0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3f)); }
      else { out += static_cast<char>(0xe0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f)); out += static_cast<char>(0x80 | (cp & 0x3f)); }
    } else out += e;
  }
  if (at < j.size()) ++at;
  return out;
}

// Where the value of "key" starts, or npos.
size_t jsonValue(const std::string& j, const std::string& key) {
  const std::string k = "\"" + key + "\"";
  for (size_t at = j.find(k); at != std::string::npos; at = j.find(k, at + 1)) {
    size_t v = j.find_first_not_of(" \t\r\n", at + k.size());
    if (v == std::string::npos || j[v] != ':') continue;   // the same text as a value, not a key
    v = j.find_first_not_of(" \t\r\n", v + 1);
    return v;
  }
  return std::string::npos;
}

std::string jsonString(const std::string& j, const std::string& key) {
  size_t v = jsonValue(j, key);
  if (v == std::string::npos || j[v] != '"') return "";
  return jsonStringAt(j, v);
}

bool jsonNumber(const std::string& j, const std::string& key, long& out) {
  size_t v = jsonValue(j, key);
  if (v == std::string::npos) return false;
  if (j[v] == '"') ++v;   // "1" for 1
  char* end = nullptr;
  long n = std::strtol(j.c_str() + v, &end, 10);
  if (end == j.c_str() + v) return false;
  out = n;
  return true;
}

// The strings of the array "key", empty ones left out, joined.
std::string jsonStrings(const std::string& j, const std::string& key) {
  size_t v = jsonValue(j, key);
  if (v == std::string::npos || j[v] != '[') return "";
  std::string out;
  for (++v; v < j.size() && j[v] != ']';) {
    if (j[v] != '"') { ++v; continue; }
    std::string s = trimmed(jsonStringAt(j, v));
    if (s.empty()) continue;
    if (!out.empty()) out += "; ";
    out += s;
  }
  return out;
}

// Past the value that starts at `at`: a string, a number, a whole object or array.
void jsonSkip(const std::string& j, size_t& at) {
  if (at >= j.size()) return;
  if (j[at] == '"') { jsonStringAt(j, at); return; }
  if (j[at] != '{' && j[at] != '[') {
    while (at < j.size() && j[at] != ',' && j[at] != '}' && j[at] != ']') ++at;
    return;
  }
  for (int depth = 0; at < j.size();) {
    const char c = j[at];
    if (c == '"') { jsonStringAt(j, at); continue; }
    ++at;
    if (c == '{' || c == '[') ++depth;
    else if ((c == '}' || c == ']') && --depth == 0) return;
  }
}

// At most `max` bytes of `s`, not ending inside a UTF-8 character.
std::string clipped(const std::string& s, size_t max) {
  if (s.size() <= max) return s;
  size_t n = max;
  while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xc0) == 0x80) --n;
  return s.substr(0, n);
}

// Markup out of an error text (Wavelog's import messages carry <br>).
std::string plainText(const std::string& s) {
  std::string out;
  bool tag = false;
  for (char c : s) {
    if (c == '<') { tag = true; out += ' '; }
    else if (c == '>') tag = false;
    else if (!tag) out += c;
  }
  return trimmed(out);
}

}  // namespace

// ---------------------------------------------------------------- QRZ.com

std::string qrzInsertBody(const std::string& key, const std::string& adifRecord) {
  return "KEY=" + percentEncode(key) + "&ACTION=INSERT&ADIF=" + percentEncode(trimmed(adifRecord));
}

UploadResult parseQrzResponse(const std::string& body) {
  // key=value pairs joined by '&'. The value of REASON may itself hold '=' or '&' unescaped,
  // so a piece without a known key belongs to the value before it.
  std::string result, reason;
  std::string* last = nullptr;
  size_t at = 0;
  const std::string text = trimmed(body);
  while (at <= text.size()) {
    size_t amp = text.find('&', at);
    std::string piece = text.substr(at, amp == std::string::npos ? std::string::npos : amp - at);
    size_t eq = piece.find('=');
    std::string k = eq == std::string::npos ? "" : piece.substr(0, eq);
    bool key = !k.empty() && k.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ_") == std::string::npos;
    if (key) {
      std::string v = percentDecode(piece.substr(eq + 1));
      if (k == "RESULT" || k == "STATUS") { result = v; last = &result; }
      else if (k == "REASON") { reason = v; last = &reason; }
      else last = nullptr;
    } else if (last) {
      *last += "&" + percentDecode(piece);
    }
    if (amp == std::string::npos) break;
    at = amp + 1;
  }
  reason = trimmed(reason);
  UploadResult r;
  if (result == "OK" || result == "REPLACE") {
    r.accepted = true;
    r.message = result == "REPLACE" ? "replaced" : "added";
  } else if (result == "FAIL" && lower(reason).find("duplicate") != std::string::npos) {
    r.accepted = r.duplicate = true;
    r.message = "already in the logbook";
  } else if (result == "AUTH") {
    r.setupProblem = true;
    r.message = "the API key was not accepted" + (reason.empty() ? std::string() : " (" + reason + ")");
  } else if (result == "FAIL") {
    r.message = reason.empty() ? "refused" : reason;
  } else {
    r.message = text.empty() ? "no answer" : "answer not understood: " + lastLines(text, 120);
  }
  return r;
}

// ---------------------------------------------------------------- Wavelog

bool wavelogIsV2(const std::string& key) { return key.rfind("wl2_", 0) == 0; }

std::string wavelogEndpoint(const std::string& url, bool v2) {
  std::string base = trimmed(url);
  // Typed with the endpoint already on it: back to the site.
  for (const char* tail : {"/api/v2/qso", "/api/qso", "/api/v2", "/api"}) {
    const size_t n = std::strlen(tail);
    while (!base.empty() && base.back() == '/') base.pop_back();
    if (base.size() > n && base.compare(base.size() - n, n, tail) == 0) base.erase(base.size() - n);
  }
  while (!base.empty() && base.back() == '/') base.pop_back();
  if (base.empty()) return "";
  if (base.find("://") == std::string::npos) base = "https://" + base;
  const std::string index = "/index.php";
  if (base.size() < index.size() || base.compare(base.size() - index.size(), index.size(), index) != 0) base += index;
  return base + (v2 ? "/api/v2/qso" : "/api/qso");
}

HttpRequest wavelogRequest(const UploadConfig& cfg, const std::string& adifRecords) {
  HttpRequest req;
  const bool v2 = wavelogIsV2(cfg.wavelogKey);
  req.url = wavelogEndpoint(cfg.wavelogUrl, v2);
  req.headers = {"Content-Type: application/json", "Accept: application/json"};
  const std::string station = std::to_string(cfg.wavelogStationId);
  if (v2) {
    req.headers.push_back("Authorization: Bearer " + cfg.wavelogKey);
    req.body = "{\"station_profile_id\":" + station + ",\"import_type\":\"adif\",\"adif\":\"" + jsonEscape(adifRecords) + "\"}";
  } else {
    req.body = "{\"key\":\"" + jsonEscape(cfg.wavelogKey) + "\",\"station_profile_id\":\"" + station +
               "\",\"type\":\"adif\",\"string\":\"" + jsonEscape(adifRecords) + "\"}";
  }
  return req;
}

UploadResult parseWavelogResponse(bool v2, long status, const std::string& body) {
  UploadResult r;
  const std::string http = "HTTP " + std::to_string(status);
  if (status == 429 || status >= 500) r.retryLater = true;
  if (v2) {
    // {"data":{"parsed":1,"imported":1,"skipped":0,"messages":[]}}
    // {"error":{"code":"invalid_token","message":"...","details":{...}}}
    const std::string code = jsonString(body, "code");
    if (!code.empty() || status >= 400) {
      std::string msg = plainText(jsonString(body, "message"));
      if (code == "invalid_token" || code == "unauthorized" || code == "token_expired")
        msg = "the token was not accepted" + (msg.empty() ? std::string() : " (" + msg + ")");
      else if (code == "insufficient_scope") msg = "the token lacks the qso:write scope";
      else if (code == "forbidden") msg = "the station location does not belong to this token" + (msg.empty() ? std::string() : " (" + msg + ")");
      else if (code == "not_found" || (code.empty() && status == 404)) msg = "no API v2 at this address (needs Wavelog 3.1 or later)";
      r.message = msg.empty() ? http : msg;
      r.setupProblem = status == 401 || status == 403 || status == 404;
      return r;
    }
    long imported = 0, skipped = 0;
    const bool counted = jsonNumber(body, "imported", imported);
    jsonNumber(body, "skipped", skipped);
    if (counted && imported > 0) { r.accepted = true; r.message = "added"; }
    else if (counted && skipped > 0) { r.accepted = r.duplicate = true; r.message = "already in the logbook"; }
    else {
      const std::string msgs = plainText(jsonStrings(body, "messages"));
      r.message = !msgs.empty() ? msgs : body.empty() ? "no answer (" + http + ")" : "nothing was added";
    }
    return r;
  }
  // The older API: {"status":"created","type":"adif","string":"","adif_count":1,"adif_errors":0,"messages":[""]}
  //                {"status":"failed","reason":"missing or wrong api key"}
  //                {"status":"abort",...,"messages":["","<what went wrong>"]}
  const std::string st = jsonString(body, "status");
  if (st == "created") {
    long errors = 0;
    jsonNumber(body, "adif_errors", errors);
    if (errors == 0) { r.accepted = true; r.message = "added"; return r; }
  }
  std::string why = plainText(jsonString(body, "reason"));
  if (why.empty()) why = plainText(jsonStrings(body, "messages"));
  if (lower(why).find("duplicate") != std::string::npos) { r.accepted = r.duplicate = true; r.message = "already in the logbook"; return r; }
  if (why.empty() && trimmed(body).empty()) why = status == 404 ? "no Wavelog API at this address" : "no answer (" + http + ")";
  r.message = why.empty() ? http : why;
  r.setupProblem = status == 401 || status == 403 || status == 404;
  return r;
}

// ---------------------------------------------------------------- World Radio League

namespace {

// The API's address as typed or as it comes: no trailing slash, no /v1.
std::string wrlBase(const std::string& url) {
  std::string base = trimmed(url);
  while (!base.empty() && base.back() == '/') base.pop_back();
  if (base.size() > 3 && base.compare(base.size() - 3, 3, "/v1") == 0) base.erase(base.size() - 3);
  if (!base.empty() && base.find("://") == std::string::npos) base = "https://" + base;
  return base;
}

std::vector<std::string> wrlHeaders(const UploadConfig& cfg) {
  return {"Accept: application/json", "Authorization: Bearer " + trimmed(cfg.wrlKey)};
}

// A locator as World Radio League takes it: 2, 4, 6 or 8 characters. Any other is refused
// there with the whole QSO, so it is left out here.
bool wrlGrid(const std::string& g) {
  if (g.size() != 2 && g.size() != 4 && g.size() != 6 && g.size() != 8) return false;
  for (size_t i = 0; i < g.size(); ++i) {
    const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(g[i])));
    const bool ok = i < 2 ? c >= 'A' && c <= 'R' : (i / 2) % 2 == 1 ? c >= '0' && c <= '9' : c >= 'A' && c <= 'X';
    if (!ok) return false;
  }
  return true;
}

}  // namespace

bool wrlIsLogbookId(const std::string& s) {
  if (s.size() != 36) return false;
  for (size_t i = 0; i < s.size(); ++i) {
    const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
    if (dash ? s[i] != '-' : !std::isxdigit(static_cast<unsigned char>(s[i]))) return false;
  }
  return true;
}

HttpRequest wrlContactRequest(const UploadConfig& cfg, const Qso& q, const std::string& logbookId) {
  HttpRequest req;
  req.url = wrlBase(cfg.wrlUrl) + "/v1/contacts";
  req.headers = wrlHeaders(cfg);
  req.headers.push_back("Content-Type: application/json");
  // Only names the API knows: it refuses a contact with a field it does not.
  std::string j = "{\"programId\":\"gtty\"";
  auto str = [&j](const char* name, const std::string& v) {
    if (!v.empty()) j += std::string(",\"") + name + "\":\"" + jsonEscape(v) + "\"";
  };
  str("logbookId", logbookId);
  str("call", q.call);
  // timeUtc is "YYYY-MM-DD HH:MM:SS".
  str("timestamp", q.timeUtc.size() >= 19 ? q.timeUtc.substr(0, 10) + "T" + q.timeUtc.substr(11, 8) + "Z" : q.timeUtc);
  if (q.freqHz > 0) {
    char freq[32];
    std::snprintf(freq, sizeof freq, "%.6f", q.freqHz / 1e6);
    j += std::string(",\"freq\":") + freq;
  }
  str("band", q.band);
  // One mode field there: the submode where ADIF has one (PSK31, not PSK).
  std::string mode, submode;
  adifMode(q.mode, mode, submode);
  str("mode", submode.empty() ? mode : submode);
  str("rstSent", clipped(q.rstSent, 10));
  str("rstRcvd", clipped(q.rstRcvd, 10));
  str("stationCallsign", cfg.myCall);
  if (wrlGrid(cfg.myGrid)) str("myGridsquare", cfg.myGrid);
  str("name", clipped(q.name, 255));
  if (wrlGrid(q.grid)) str("gridsquare", q.grid);
  str("qth", clipped(q.qth, 100));
  // No field there for a contest exchange: it goes with the comment.
  std::string notes = q.comment;
  if (!q.exchRcvd.empty()) {
    if (!notes.empty()) notes += "; ";
    notes += "exchange";
    if (!q.exchSent.empty()) notes += " sent " + q.exchSent + ",";
    notes += " received " + q.exchRcvd;
  }
  str("notes", clipped(notes, 2000));
  req.body = j + "}";
  return req;
}

UploadResult parseWrlResponse(long status, const std::string& body) {
  // Every answer is {"data":...,"meta":...,"error":null or {"code":"INVALID_KEY","message":"...","field":"...","hint":"..."}}.
  // The codes are what to go by; the messages are for the operator.
  UploadResult r;
  if (status >= 200 && status < 300) { r.accepted = true; r.message = "added"; return r; }
  const size_t e = jsonValue(body, "error");
  const std::string error = e == std::string::npos ? "" : body.substr(e);
  const std::string code = jsonString(error, "code"), field = jsonString(error, "field"), hint = jsonString(error, "hint");
  std::string msg = trimmed(jsonString(error, "message"));
  if (!msg.empty() && msg.back() == '.') msg.pop_back();
  auto said = [&msg](const std::string& what) { return msg.empty() ? what : what + " (" + msg + ")"; };
  if (status == 409 && code == "DUPLICATE_CONTACT") {
    r.accepted = r.duplicate = true;
    r.message = "already in the logbook";
    return r;
  }
  if (status == 429 || status >= 500) {
    r.retryLater = true;
    r.message = msg.empty() ? "HTTP " + std::to_string(status) : msg;
    if (status == 429 && !hint.empty()) r.message += " (" + trimmed(hint) + ")";   // "Retry after <when>"
    return r;
  }
  // The key (401), what the account may do (403), the logbook (404 none such, 409 locked,
  // 422 LOGBOOK_REQUIRED: several and no default): the next QSO would be answered the same.
  r.setupProblem = status == 401 || status == 403 || status == 404 || status == 409 || code == "LOGBOOK_REQUIRED";
  if (status == 401) r.message = said("the API key was not accepted");
  else if (code == "LOGBOOK_REQUIRED") r.message = said("name the logbook under Preferences → Online logs");
  else if (msg.empty()) r.message = "HTTP " + std::to_string(status) + (code.empty() ? "" : " " + code);
  else r.message = field.empty() || msg.find(field) != std::string::npos ? msg : msg + " (" + field + ")";
  return r;
}

HttpRequest wrlLogbooksRequest(const UploadConfig& cfg, const std::string& cursor) {
  HttpRequest req;
  req.url = wrlBase(cfg.wrlUrl) + "/v1/logbooks?limit=100" + (cursor.empty() ? "" : "&cursor=" + percentEncode(cursor));
  req.headers = wrlHeaders(cfg);
  return req;
}

bool parseWrlLogbooks(const std::string& body, std::vector<WrlLogbook>& out, std::string& nextCursor) {
  // {"data":[{"id":"<uuid>","name":"Home","description":null,...},...],"meta":{"count":2,"limit":100,"nextCursor":null},"error":null}
  nextCursor.clear();
  size_t at = jsonValue(body, "data");
  if (at == std::string::npos || body[at] != '[') return false;
  auto space = [&] { while (at < body.size() && std::isspace(static_cast<unsigned char>(body[at]))) ++at; };
  for (++at;;) {
    space();
    if (at >= body.size()) return false;
    if (body[at] == ']') { ++at; break; }
    if (body[at] == ',') { ++at; continue; }
    if (body[at] != '{') {
      const size_t before = at;
      jsonSkip(body, at);
      if (at == before) return false;
      continue;
    }
    WrlLogbook lb;
    for (++at;;) {
      space();
      if (at >= body.size()) return false;
      if (body[at] == '}') { ++at; break; }
      if (body[at] == ',') { ++at; continue; }
      if (body[at] != '"') return false;
      const std::string key = jsonStringAt(body, at);
      space();
      if (at >= body.size() || body[at] != ':') return false;
      ++at;
      space();
      if (at < body.size() && body[at] == '"' && (key == "id" || key == "name")) (key == "id" ? lb.id : lb.name) = jsonStringAt(body, at);
      else jsonSkip(body, at);
    }
    if (!lb.id.empty()) out.push_back(lb);
  }
  nextCursor = jsonString(body.substr(at), "nextCursor");
  return true;
}

bool wrlFindLogbook(const std::vector<WrlLogbook>& all, const std::string& name, std::string& id, std::string& err) {
  const std::string want = lower(trimmed(name));
  int found = 0;
  std::string names;
  for (const WrlLogbook& lb : all) {
    if (lower(trimmed(lb.name)) == want) { id = lb.id; ++found; }
    names += (names.empty() ? "" : ", ") + trimmed(lb.name);
  }
  if (found == 1) return true;
  id.clear();
  if (found > 1) err = "more than one logbook is called \"" + trimmed(name) + "\": give its ID instead";
  else err = "no logbook called \"" + trimmed(name) + "\"" + (names.empty() ? " (the account has none)" : " (there are: " + clipped(names, 200) + ")");
  return false;
}

// ---------------------------------------------------------------- LoTW

std::vector<std::string> tqslCommand(const UploadConfig& cfg, const std::string& adifPath) {
  // -d no date-range dialog, -u upload, -a compliant: sign what can be signed and leave
  // out duplicates and QSOs outside the certificate's dates without asking, -x exit when done.
  std::vector<std::string> argv = {cfg.tqslPath.empty() ? "tqsl" : cfg.tqslPath, "-d", "-u", "-a", "compliant", "-x"};
  if (!trimmed(cfg.lotwLocation).empty()) { argv.push_back("-l"); argv.push_back(trimmed(cfg.lotwLocation)); }
  argv.push_back(adifPath);
  return argv;
}

UploadResult tqslResult(int exitStatus, const std::string& output) {
  UploadResult r;
  const std::string said = lastLines(output);
  auto with = [&](const std::string& what) { return said.empty() ? what : what + ": " + said; };
  switch (exitStatus) {
    case 0: r.accepted = true; r.message = "signed and uploaded"; break;
    case 8:   // nothing signed: all were duplicates or outside the certificate's dates. Trying again changes nothing.
      r.accepted = r.duplicate = true;
      r.message = "nothing new for LoTW (uploaded before, or outside the certificate's dates)";
      break;
    case 9:
      r.accepted = true;
      r.message = "uploaded; some were left out (uploaded before, or outside the certificate's dates)";
      break;
    case 1: r.message = "cancelled in TQSL"; break;
    case 2: r.message = with("rejected by LoTW"); break;
    case 3: r.message = with("unexpected answer from LoTW"); r.retryLater = true; break;
    case 4: r.message = with("TQSL error"); break;
    case 5: r.message = with("TQSL library error"); break;
    case 6: r.message = with("TQSL could not open the log file"); break;
    case 7: r.message = with("TQSL could not write its output"); break;
    case 10: r.message = with("TQSL did not take the command (is the Station Location's name right?)"); break;
    case 11: r.message = "LoTW could not be reached"; r.retryLater = true; break;
    default: r.message = with("TQSL ended with status " + std::to_string(exitStatus)); break;
  }
  return r;
}

std::string adifFile(const std::vector<Qso>& qsos, const std::string& myCall, const std::string& myGrid) {
  std::string out = "gtty\n<ADIF_VER:5>3.1.4\n<PROGRAMID:4>gtty\n<EOH>\n";
  for (const Qso& q : qsos) out += adifRecord(q, myCall, myGrid, AdifStyle::Wsjtx) + "\n";
  return out;
}

// ---------------------------------------------------------------- running things

#ifndef _WIN32   // Windows: run_program_win.cpp
bool runProgram(const std::vector<std::string>& argv, int timeoutSec, int& exitStatus, std::string& output, std::string& err,
                const std::atomic<bool>* cancel) {
  output.clear();
  if (argv.empty()) { err = "no program"; return false; }
  int out[2], fail[2];
  if (pipe(out) != 0) { err = strerror(errno); return false; }
  if (pipe(fail) != 0) { err = strerror(errno); close(out[0]); close(out[1]); return false; }
  fcntl(fail[1], F_SETFD, FD_CLOEXEC);   // closes by itself when the program starts
  std::vector<char*> args;
  for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
  args.push_back(nullptr);
  pid_t pid = fork();
  if (pid < 0) {
    err = strerror(errno);
    for (int fd : {out[0], out[1], fail[0], fail[1]}) close(fd);
    return false;
  }
  if (pid == 0) {
    close(out[0]);
    close(fail[0]);
    int null = open("/dev/null", O_RDONLY);
    if (null >= 0) dup2(null, 0);
    dup2(out[1], 1);
    dup2(out[1], 2);
    execvp(args[0], args.data());
    int e = errno;
    ssize_t ignored = write(fail[1], &e, sizeof e);
    (void)ignored;
    _exit(127);
  }
  close(out[1]);
  close(fail[1]);
  int startErr = 0;
  const bool started = read(fail[0], &startErr, sizeof startErr) != static_cast<ssize_t>(sizeof startErr);
  close(fail[0]);
  bool timedOut = false, cancelled = false;
  if (started) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(timeoutSec);
    for (;;) {
      auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count();
      if (left <= 0) { timedOut = true; break; }
      if (cancel && cancel->load()) { cancelled = true; break; }
      pollfd p{out[0], POLLIN, 0};
      int n = poll(&p, 1, static_cast<int>(std::min<long long>(left, 200)));
      if (n < 0 && errno != EINTR) break;
      if (n <= 0) continue;
      char buf[4096];
      ssize_t got = read(out[0], buf, sizeof buf);
      if (got <= 0) break;                       // the program has closed its output: it is done
      if (output.size() < (1u << 20)) output.append(buf, static_cast<size_t>(got));
    }
  }
  close(out[0]);
  if (timedOut) kill(pid, SIGKILL);
  if (cancelled) kill(pid, SIGTERM);
  int st = 0;
  while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
  if (!started) { err = argv[0] + ": " + strerror(startErr); return false; }
  if (cancelled) { err = argv[0] + " was stopped"; return false; }
  if (timedOut) { err = argv[0] + " did not finish in " + std::to_string(timeoutSec) + " s"; return false; }
  if (WIFSIGNALED(st)) { err = argv[0] + " was ended by signal " + std::to_string(WTERMSIG(st)); return false; }
  exitStatus = WEXITSTATUS(st);
  return true;
}
#endif

bool httpAvailable() {
#ifdef GTTY_HAVE_CURL
  return true;
#else
  return false;
#endif
}

namespace {

bool httpDo(bool post, const HttpRequest& req, const std::string& userAgent, long& status, std::string& response, std::string& err,
            long* retryAfterSec) {
  if (retryAfterSec) *retryAfterSec = 0;
#ifdef GTTY_HAVE_CURL
  CURL* c = curl_easy_init();
  if (!c) { err = "curl init failed"; return false; }
  response.clear();
  curl_slist* headers = nullptr;
  for (const auto& h : req.headers) headers = curl_slist_append(headers, h.c_str());
  curl_easy_setopt(c, CURLOPT_URL, req.url.c_str());
#ifdef _WIN32
  // The certificate authorities Windows trusts: this libcurl's own list is a file that
  // is not on the machine.
  curl_easy_setopt(c, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_NATIVE_CA));
#endif
  if (post) {
    curl_easy_setopt(c, CURLOPT_POST, 1L);
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, req.body.data());
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(req.body.size()));
  } else {
    curl_easy_setopt(c, CURLOPT_HTTPGET, 1L);
  }
  if (headers) curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
  curl_easy_setopt(c, CURLOPT_TIMEOUT, 30L);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  // No redirects: a POST that is redirected arrives as a GET, and the key would go with it wherever it leads.
  curl_easy_setopt(c, CURLOPT_USERAGENT, userAgent.c_str());
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, +[](char* p, size_t sz, size_t n, void* ud) -> size_t {
    auto* s = static_cast<std::string*>(ud);
    if (s->size() < (1u << 20)) s->append(p, sz * n);
    return sz * n;
  });
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &response);
  CURLcode rc = curl_easy_perform(c);
  status = 0;
  curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
#if LIBCURL_VERSION_NUM >= 0x074200   // 7.66
  curl_off_t wait = 0;
  if (retryAfterSec && curl_easy_getinfo(c, CURLINFO_RETRY_AFTER, &wait) == CURLE_OK) *retryAfterSec = static_cast<long>(wait);
#endif
  curl_slist_free_all(headers);
  curl_easy_cleanup(c);
  if (rc != CURLE_OK) { err = curl_easy_strerror(rc); return false; }
  return true;
#else
  (void)post; (void)req; (void)userAgent; (void)status; (void)response;
  err = "built without libcurl";
  return false;
#endif
}

}  // namespace

bool httpPost(const HttpRequest& req, const std::string& userAgent, long& status, std::string& response, std::string& err,
              long* retryAfterSec) {
  return httpDo(true, req, userAgent, status, response, err, retryAfterSec);
}

bool httpGet(const HttpRequest& req, const std::string& userAgent, long& status, std::string& response, std::string& err,
             long* retryAfterSec) {
  return httpDo(false, req, userAgent, status, response, err, retryAfterSec);
}

namespace {

UploadResult unreachable(const std::string& err) {
  UploadResult r;
  r.retryLater = true;
  r.message = err;
  return r;
}

#ifdef _WIN32
UploadResult uploadLotw(const UploadConfig& cfg, const std::vector<Qso>& qsos, const std::atomic<bool>* cancel) {
  UploadResult r;
  std::string path, err;
  if (!writeTempFile("gtty-lotw-", ".adi", adifFile(qsos, cfg.myCall, cfg.myGrid), path, err)) { r.message = "no temporary file: " + err; return r; }
  int status = 0;
  std::string output;
  if (runProgram(tqslCommand(cfg, path), cfg.tqslTimeoutSec, status, output, err, cancel)) r = tqslResult(status, output);
  else r.message = err + " (TQSL is ARRL's program for LoTW: install it, or give its path under Preferences → Online logs)";
  std::remove(path.c_str());
  return r;
}
#else
UploadResult uploadLotw(const UploadConfig& cfg, const std::vector<Qso>& qsos, const std::atomic<bool>* cancel) {
  const char* tmp = std::getenv("TMPDIR");
  std::string path = std::string(tmp && *tmp ? tmp : "/tmp") + "/gtty-lotw-XXXXXX.adi";
  int fd = mkstemps(path.data(), 4);
  if (fd < 0) { UploadResult r; r.message = std::string("no temporary file: ") + strerror(errno); return r; }
  const std::string adif = adifFile(qsos, cfg.myCall, cfg.myGrid);
  const bool written = write(fd, adif.data(), adif.size()) == static_cast<ssize_t>(adif.size());
  close(fd);
  UploadResult r;
  if (!written) r.message = "could not write " + path;
  else {
    int status = 0;
    std::string output, err;
    if (runProgram(tqslCommand(cfg, path), cfg.tqslTimeoutSec, status, output, err, cancel)) r = tqslResult(status, output);
    else r.message = err + " (TQSL is ARRL's program for LoTW: install it, or give its path under Preferences → Online logs)";
  }
  unlink(path.c_str());
  return r;
}
#endif

// World Radio League: the id of the logbook named in the settings, asked for by its name.
// True with `id` blank: the account's default logbook. False: `problem` says what is wrong.
bool wrlLogbookId(const UploadConfig& cfg, std::string& id, UploadResult& problem) {
  const std::string want = trimmed(cfg.wrlLogbook);
  id.clear();
  if (want.empty()) return true;
  if (wrlIsLogbookId(want)) { id = lower(want); return true; }
  std::vector<WrlLogbook> all;
  std::string cursor;
  for (int page = 0; page < 20; ++page) {
    long status = 0;
    std::string body, err;
    if (!httpGet(wrlLogbooksRequest(cfg, cursor), cfg.userAgent, status, body, err)) { problem = unreachable(err); return false; }
    if (status != 200) { problem = parseWrlResponse(status, body); return false; }
    if (!parseWrlLogbooks(body, all, cursor)) { problem.message = "the list of logbooks was not understood"; return false; }
    if (cursor.empty()) break;
  }
  std::string err;
  if (wrlFindLogbook(all, want, id, err)) return true;
  problem.setupProblem = true;
  problem.message = err;
  return false;
}

// False when `cancel` became true before the time was up.
bool waitFor(long seconds, const std::atomic<bool>* cancel) {
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
  while (std::chrono::steady_clock::now() < until) {
    if (cancel && cancel->load()) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  return true;
}

void uploadWrl(const UploadConfig& cfg, const std::vector<Qso>& qsos,
               const std::function<void(const std::vector<int64_t>&, const UploadResult&)>& each, const std::atomic<bool>* cancel) {
  UploadResult r;
  std::string logbookId;
  if (trimmed(cfg.wrlKey).empty()) { r.setupProblem = true; r.message = "no API key (Preferences → Online logs)"; }
  else if (wrlLogbookId(cfg, logbookId, r)) r = UploadResult{};
  if (cancel && cancel->load()) return;
  if (!r.message.empty()) { each({qsos.front().id}, r); return; }
  // 60 contacts a minute are taken, and the answer to one too many says how long to wait:
  // waited for, twice at most for one QSO, so that a long run from the menu goes through.
  int waits = 0;
  for (size_t i = 0; i < qsos.size();) {
    if (cancel && cancel->load()) return;
    long status = 0, retryAfter = 0;
    std::string body, err;
    if (!httpPost(wrlContactRequest(cfg, qsos[i], logbookId), cfg.userAgent, status, body, err, &retryAfter)) r = unreachable(err);
    else if (status == 429 && retryAfter > 0 && retryAfter <= kWrlMaxWaitSec && waits < 2) {
      ++waits;
      if (!waitFor(retryAfter, cancel)) return;
      continue;
    }
    else r = parseWrlResponse(status, body);
    waits = 0;
    each({qsos[i].id}, r);
    if (r.retryLater || r.setupProblem) break;
    ++i;
  }
}

}  // namespace

void uploadQsos(UploadService service, const UploadConfig& cfg, const std::vector<Qso>& qsos,
                const std::function<void(const std::vector<int64_t>&, const UploadResult&)>& each,
                const std::atomic<bool>* cancel) {
  auto stopped = [cancel] { return cancel && cancel->load(); };
  if (qsos.empty()) return;
  if (service == UploadService::Lotw) {
    std::vector<int64_t> ids;
    for (const Qso& q : qsos) ids.push_back(q.id);
    const UploadResult r = uploadLotw(cfg, qsos, cancel);
    if (!stopped()) each(ids, r);
    return;
  }
  if (service == UploadService::Wrl) { uploadWrl(cfg, qsos, each, cancel); return; }
  for (const Qso& q : qsos) {
    if (stopped()) return;
    const std::string record = adifRecord(q, cfg.myCall, cfg.myGrid, AdifStyle::Wsjtx);
    UploadResult r;
    long status = 0;
    std::string body, err;
    if (service == UploadService::Qrz) {
      HttpRequest req{cfg.qrzUrl, {"Content-Type: application/x-www-form-urlencoded"}, qrzInsertBody(cfg.qrzKey, record)};
      if (cfg.qrzKey.empty()) { r.setupProblem = true; r.message = "no API key (Preferences → Online logs)"; }
      else if (!httpPost(req, cfg.userAgent, status, body, err)) r = unreachable(err);
      else if (status == 429 || status >= 500) r = unreachable("HTTP " + std::to_string(status));
      else r = parseQrzResponse(body);
    } else {
      HttpRequest req = wavelogRequest(cfg, record);
      if (req.url.empty()) { r.setupProblem = true; r.message = "no address (Preferences → Online logs)"; }
      else if (cfg.wavelogKey.empty()) { r.setupProblem = true; r.message = "no API key (Preferences → Online logs)"; }
      else if (!httpPost(req, cfg.userAgent, status, body, err)) r = unreachable(err);
      else r = parseWavelogResponse(wavelogIsV2(cfg.wavelogKey), status, body);
    }
    each({q.id}, r);
    if (r.retryLater || r.setupProblem) break;   // the rest would fare the same
  }
}

// ---------------------------------------------------------------- the queue

LogUploader::~LogUploader() { stop(); }

void LogUploader::configure(const UploadConfig& cfg) {
  std::lock_guard<std::mutex> lk(mu_);
  cfg_ = cfg;
}

size_t LogUploader::queued() const {
  std::lock_guard<std::mutex> lk(mu_);
  return jobs_.size();
}

void LogUploader::add(UploadService service, std::vector<Qso> qsos) {
  if (qsos.empty()) return;
  std::lock_guard<std::mutex> lk(mu_);
  jobs_.push_back(Job{service, cfg_, std::move(qsos)});
  if (!run_) {
    if (thread_.joinable()) thread_.join();
    cancel_ = false;
    run_ = true;
    thread_ = std::thread([this] { loop(); });
  }
  cv_.notify_one();
}

void LogUploader::stop() {
  {
    std::lock_guard<std::mutex> lk(mu_);
    run_ = false;
    cancel_ = true;
    jobs_.clear();
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
}

void LogUploader::loop() {
  for (;;) {
    Job job;
    {
      std::unique_lock<std::mutex> lk(mu_);
      if (run_ && jobs_.empty()) {
        lk.unlock();
        if (onIdle) onIdle();
        lk.lock();
      }
      cv_.wait(lk, [this] { return !run_ || !jobs_.empty(); });
      if (!run_) return;
      job = std::move(jobs_.front());
      jobs_.pop_front();
    }
    uploadQsos(job.service, job.cfg, job.qsos, [&](const std::vector<int64_t>& ids, const UploadResult& r) {
      if (onResult) onResult(job.service, ids, r);
    }, &cancel_);
  }
}

}  // namespace gtty
