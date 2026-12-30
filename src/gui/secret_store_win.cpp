// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// secret_store.h on Windows: the passwords are generic credentials in the user's
// Credential Manager ("Windows Credentials" in the Control Panel), named
// gtty:<service>:<user>. See secret_store.cpp for the other systems.
#include "secret_store.h"

#include <windows.h>
#include <wincred.h>

#include <memory>
#include <utility>

namespace gtty::secrets {

namespace {

std::wstring wide(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

std::wstring target(const Key& key) { return wide("gtty:" + key.service + ":" + key.user); }

std::string errorText(DWORD code) {
  char buf[256] = "";
  DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0, buf, sizeof buf, nullptr);
  std::string s(buf, n);
  while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '.')) s.pop_back();
  return s.empty() ? "error " + std::to_string(code) : s;
}

// The calls answer at once; the result is still delivered from the main loop, like
// libsecret's, so the caller is never called back from inside its own call.
void later(GCancellable* cancel, std::function<void()> fn) {
  struct Call { GCancellable* cancel; std::function<void()> fn; };
  auto* c = new Call{cancel ? G_CANCELLABLE(g_object_ref(cancel)) : nullptr, std::move(fn)};
  g_idle_add(+[](gpointer data) -> gboolean {
    std::unique_ptr<Call> call(static_cast<Call*>(data));
    if (!call->cancel || !g_cancellable_is_cancelled(call->cancel)) call->fn();
    if (call->cancel) g_object_unref(call->cancel);
    return G_SOURCE_REMOVE;
  }, c);
}

}  // namespace

bool available() { return true; }
const char* backendName() { return "the Windows Credential Manager"; }

void lookup(const Key& key, GCancellable* cancel,
            std::function<void(bool, const std::string&, const std::string&)> done) {
  std::string pw, err;
  bool found = false;
  PCREDENTIALW cred = nullptr;
  if (CredReadW(target(key).c_str(), CRED_TYPE_GENERIC, 0, &cred)) {
    pw.assign(reinterpret_cast<const char*>(cred->CredentialBlob), cred->CredentialBlobSize);
    found = true;
    CredFree(cred);
  } else if (GetLastError() != ERROR_NOT_FOUND) {
    err = errorText(GetLastError());
  }
  later(cancel, [done = std::move(done), found, pw, err] { done(found, pw, err); });
}

void store(const Key& key, const std::string& password, GCancellable* cancel,
           std::function<void(bool, const std::string&)> done) {
  std::wstring name = target(key), user = wide(key.user);
  std::wstring comment = wide("gtty: " + key.user + " at " + key.service);
  CREDENTIALW cred{};
  cred.Type = CRED_TYPE_GENERIC;
  cred.TargetName = name.data();
  cred.UserName = user.data();
  cred.Comment = comment.data();
  cred.CredentialBlobSize = static_cast<DWORD>(password.size());
  cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(password.data()));
  cred.Persist = CRED_PERSIST_LOCAL_MACHINE;   // kept over a restart, not sent to other machines
  const bool ok = CredWriteW(&cred, 0) != 0;
  const std::string err = ok ? "" : errorText(GetLastError());
  later(cancel, [done = std::move(done), ok, err] { done(ok, err); });
}

void clear(const Key& key) { CredDeleteW(target(key).c_str(), CRED_TYPE_GENERIC, 0); }

}  // namespace gtty::secrets
