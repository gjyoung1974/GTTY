// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// MainWindow: logged QSOs sent on to the online logbooks: LoTW through the operator's
// TQSL, the QRZ.com logbook, Wavelog and World Radio League (core/log/log_upload.h). Each QSO as it is logged,
// or what is still to go on request; what has gone is noted in the logbook file.
#include "main_window_impl.h"

#include "core/version.h"

namespace gtty {

namespace {
constexpr int kUploadBatch = 200;   // QSOs per service in one run asked for from the menu

int serviceIndex(UploadService s) { return static_cast<int>(s); }

std::string plural(int n, const char* one) { return std::to_string(n) + ' ' + one + (n == 1 ? "" : "s"); }
}  // namespace

UploadConfig MainWindow::uploadConfig() const {
  UploadConfig c;
  c.myCall = upper(settings_.myCall);
  c.myGrid = settings_.myGrid;
  // QRZ.com asks programs to name themselves and their operator.
  c.userAgent = std::string("gtty/") + gtty::version() + (c.myCall.empty() ? "" : " (" + c.myCall + ")");
  if (!settings_.tqslPath.empty()) c.tqslPath = settings_.tqslPath;
  c.lotwLocation = settings_.lotwLocation;
  c.qrzKey = settings_.qrzLogKey;
  if (!settings_.qrzLogUrl.empty()) c.qrzUrl = settings_.qrzLogUrl;
  c.wavelogUrl = settings_.wavelogUrl;
  c.wavelogKey = settings_.wavelogKey;
  c.wavelogStationId = settings_.wavelogStationId;
  c.wrlKey = settings_.wrlKey;
  c.wrlLogbook = settings_.wrlLogbook;
  if (!settings_.wrlUrl.empty()) c.wrlUrl = settings_.wrlUrl;
  return c;
}

int MainWindow::uploadMode(UploadService s) const {
  switch (s) {
    case UploadService::Lotw: return settings_.lotwUpload;
    case UploadService::Qrz: return settings_.qrzLogUpload;
    case UploadService::Wavelog: return settings_.wavelogUpload;
    case UploadService::Wrl: return settings_.wrlUpload;
  }
  return 0;
}

std::string MainWindow::uploadNotReady(UploadService s) const {
  if (settings_.myCall.empty()) return "set your callsign under Preferences → Station";
  if (s == UploadService::Lotw) return "";
  if (!httpAvailable()) return "this build has no libcurl";
  if (s == UploadService::Wrl) return settings_.wrlKey.empty() ? "no API key (Preferences → Online logs)" : "";
  if (s == UploadService::Qrz) return settings_.qrzLogKey.empty() ? "no API key (Preferences → Online logs)" : "";
  if (settings_.wavelogUrl.empty()) return "no address (Preferences → Online logs)";
  return settings_.wavelogKey.empty() ? "no API key (Preferences → Online logs)" : "";
}

void MainWindow::openUploads() {
  uploader_.onResult = [this](UploadService s, const std::vector<int64_t>& ids, const UploadResult& r) {
    events_.push(LogUploadEvent{s, ids, r});
  };
  uploader_.onIdle = [this] { events_.push(LogUploadIdleEvent{}); };
  uploader_.configure(uploadConfig());
  uploadWarned_ = 0;

  SecretSpec qrz;
  qrz.value = &Settings::qrzLogKey;
  qrz.inKeyring = &Settings::qrzLogKeyInKeyring;
  qrz.key = [this] { return secrets::Key{"qrz-logbook", upper(settings_.myCall)}; };
  qrz.what = "QRZ.com logbook key";
  qrz.where = "Online logs";
  qrz.fetched = [this] { uploader_.configure(uploadConfig()); };
  syncSecret(qrzLogSecret_, qrz);

  SecretSpec wl = qrz;
  wl.value = &Settings::wavelogKey;
  wl.inKeyring = &Settings::wavelogKeyInKeyring;
  wl.key = [this] { return secrets::Key{"wavelog", settings_.wavelogUrl}; };
  wl.what = "Wavelog key";
  syncSecret(wavelogSecret_, wl);

  // One key for the whole World Radio League account: kept by callsign, as QRZ.com's.
  SecretSpec wrl = qrz;
  wrl.value = &Settings::wrlKey;
  wrl.inKeyring = &Settings::wrlKeyInKeyring;
  wrl.key = [this] { return secrets::Key{"wrl", upper(settings_.myCall)}; };
  wrl.what = "World Radio League key";
  syncSecret(wrlSecret_, wrl);
}

void MainWindow::uploadLogged(const Qso& q) {
  for (UploadService s : kUploadServices) {
    if (uploadMode(s) != 1) continue;
    const std::string missing = uploadNotReady(s);
    if (missing.empty()) {
      uploadsOut_.insert({serviceIndex(s), q.id});
      uploader_.add(s, {q});
      continue;
    }
    const unsigned bit = 1u << serviceIndex(s);
    if (!(uploadWarned_ & bit)) toast(std::string(uploadServiceName(s)) + ": not uploaded, " + missing);
    uploadWarned_ |= bit;   // said once; the QSO stays to be uploaded from the menu
  }
}

// Upload QSOs in the menu: says how many QSOs each logbook has not had yet and asks before
// anything is sent. A log that was kept before the logbook was set up here has all its
// QSOs "not uploaded": they can be marked as there already instead.
void MainWindow::uploadPending() {
  if (uploadBusy_) { toast("An upload is still running"); return; }
  std::vector<UploadService> services;
  std::string body, problems;
  bool more = false;
  for (UploadService s : kUploadServices) {
    if (uploadMode(s) == 0) continue;
    const int n = log_.countNotUploaded(uploadServiceId(s));
    if (n == 0) continue;
    const std::string missing = uploadNotReady(s);
    if (!missing.empty()) { problems += std::string(uploadServiceName(s)) + ": " + missing + "\n"; continue; }
    services.push_back(s);
    body += std::string(uploadServiceName(s)) + ": " + plural(n, "QSO") + "\n";
    more = more || n > kUploadBatch;
  }
  if (services.empty()) {
    bool any = false;
    for (UploadService s : kUploadServices) any = any || uploadMode(s) != 0;
    if (!problems.empty()) {
      problems.pop_back();
      for (char& ch : problems) if (ch == '\n') ch = ';';
      toast(problems);
    }
    else toast(any ? "Every logged QSO has been uploaded" : "No online logbook is set up (Preferences → Online logs)");
    return;
  }
  body = "Not uploaded yet:\n" + body + problems;
  if (more) body += "\nUpload sends the oldest " + std::to_string(kUploadBatch) + " for each logbook; ask again for the next.";
  body += "\nMark as uploaded sends nothing: for QSOs the logbook already has from elsewhere.";

  AdwDialog* dlg = adw_alert_dialog_new("Upload QSOs?", body.c_str());
  adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dlg), "cancel", "_Cancel", "mark", "_Mark as uploaded", "upload", "_Upload", nullptr);
  adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dlg), "upload", ADW_RESPONSE_SUGGESTED);
  adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dlg), "upload");
  adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dlg), "cancel");
  struct Ctx { MainWindow* self; std::vector<UploadService> services; };
  auto* ctx = new Ctx{this, std::move(services)};
  g_signal_connect_data(dlg, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer p) {
    auto* c = static_cast<Ctx*>(p);
    MainWindow* self = c->self;
    if (g_strcmp0(response, "mark") == 0) {
      for (UploadService s : c->services) self->log_.markAllUploaded(uploadServiceId(s));
      self->toast("Marked as uploaded");
    } else if (g_strcmp0(response, "upload") == 0) {
      if (self->uploadBusy_) return;
      self->uploader_.configure(self->uploadConfig());
      for (UploadService s : c->services) {
        std::vector<Qso> qsos = self->log_.notUploaded(uploadServiceId(s), kUploadBatch);
        if (qsos.empty()) continue;
        self->uploadBusy_ = true;
        for (const Qso& q : qsos) self->uploadsOut_.insert({serviceIndex(s), q.id});
        self->uploader_.add(s, std::move(qsos));
      }
      if (self->uploadBusy_) self->toast("Uploading…");
    }
  }), ctx, [](gpointer p, GClosure*) { delete static_cast<Ctx*>(p); }, static_cast<GConnectFlags>(0));
  adw_dialog_present(dlg, window_);
}

void MainWindow::onLogUpload(const LogUploadEvent& e) {
  UploadTally& t = uploadTally_[serviceIndex(e.service)];
  const int n = static_cast<int>(e.ids.size());
  if (e.result.accepted) {
    for (int64_t id : e.ids)
      if (uploadsOut_.erase({serviceIndex(e.service), id})) log_.markUploaded(id, uploadServiceId(e.service));
    (e.result.duplicate ? t.had : t.sent) += n;
  } else {
    t.failed += n;
    if (t.problem.empty()) t.problem = e.result.message;
    g_message("%s upload: %s", uploadServiceName(e.service), e.result.message.c_str());
  }
}

// The queue has run empty: one line for all that happened since it last did.
void MainWindow::onLogUploadIdle() {
  uploadBusy_ = false;
  std::string msg;
  for (UploadService s : kUploadServices) {
    UploadTally& t = uploadTally_[serviceIndex(s)];
    if (t.sent + t.had + t.failed == 0) continue;
    if (!msg.empty()) msg += "; ";
    msg += std::string(uploadServiceName(s)) + ": ";
    std::string parts;
    auto part = [&parts](const std::string& p) { parts += (parts.empty() ? "" : ", ") + p; };
    if (t.sent) part(plural(t.sent, "QSO") + " uploaded");
    if (t.had) part(std::to_string(t.had) + " already there");
    if (t.failed) {
      // After a failure that stops a run the rest is not tried: "not uploaded" counts what was answered.
      const int left = log_.countNotUploaded(uploadServiceId(s));
      part(std::to_string(left) + " not uploaded" + (t.problem.empty() ? "" : " (" + t.problem + ")"));
    }
    msg += parts;
    t = UploadTally{};
  }
  if (!msg.empty()) toast(msg);
}

}  // namespace gtty
