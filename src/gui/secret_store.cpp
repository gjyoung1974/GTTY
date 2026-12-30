// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "secret_store.h"

#include <memory>
#include <utility>

#if defined(GTTY_HAVE_LIBSECRET)
#include <libsecret/secret.h>
#elif defined(GTTY_HAVE_KEYCHAIN)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#endif

namespace gtty::secrets {

#if defined(GTTY_HAVE_LIBSECRET)

namespace {

const SecretSchema* schema() {
  static const SecretSchema s = [] {
    SecretSchema x{};
    x.name = "io.github.gtty.Callbook";
    x.flags = SECRET_SCHEMA_NONE;
    x.attributes[0] = {"service", SECRET_SCHEMA_ATTRIBUTE_STRING};
    x.attributes[1] = {"username", SECRET_SCHEMA_ATTRIBUTE_STRING};
    return x;
  }();
  return &s;
}

using LookupDone = std::function<void(bool, const std::string&, const std::string&)>;
using StoreDone = std::function<void(bool, const std::string&)>;

bool cancelled(GError* e) { return e && g_error_matches(e, G_IO_ERROR, G_IO_ERROR_CANCELLED); }

}  // namespace

bool available() { return true; }
const char* backendName() { return "the system keyring"; }

void lookup(const Key& key, GCancellable* cancel, LookupDone done) {
  secret_password_lookup(schema(), cancel, +[](GObject*, GAsyncResult* res, gpointer data) {
    std::unique_ptr<LookupDone> fn(static_cast<LookupDone*>(data));
    GError* e = nullptr;
    gchar* pw = secret_password_lookup_finish(res, &e);
    if (!cancelled(e)) (*fn)(pw != nullptr, pw ? pw : "", e ? e->message : "");
    if (pw) secret_password_free(pw);
    g_clear_error(&e);
  }, new LookupDone(std::move(done)), "service", key.service.c_str(), "username", key.user.c_str(), nullptr);
}

void store(const Key& key, const std::string& password, GCancellable* cancel, StoreDone done) {
  const std::string label = "gtty callbook: " + key.user + " at " + key.service;
  secret_password_store(schema(), SECRET_COLLECTION_DEFAULT, label.c_str(), password.c_str(), cancel,
                        +[](GObject*, GAsyncResult* res, gpointer data) {
    std::unique_ptr<StoreDone> fn(static_cast<StoreDone*>(data));
    GError* e = nullptr;
    const bool ok = secret_password_store_finish(res, &e);
    if (!cancelled(e)) (*fn)(ok, e ? e->message : "");
    g_clear_error(&e);
  }, new StoreDone(std::move(done)), "service", key.service.c_str(), "username", key.user.c_str(), nullptr);
}

void clear(const Key& key) {
  secret_password_clear(schema(), nullptr, +[](GObject*, GAsyncResult* res, gpointer) {
    GError* e = nullptr;
    secret_password_clear_finish(res, &e);
    g_clear_error(&e);
  }, nullptr, "service", key.service.c_str(), "username", key.user.c_str(), nullptr);
}

#elif defined(GTTY_HAVE_KEYCHAIN)

namespace {

struct Cf {   // releases what it holds
  CFTypeRef ref;
  explicit Cf(CFTypeRef r) : ref(r) {}
  ~Cf() { if (ref) CFRelease(ref); }
  Cf(const Cf&) = delete;
  Cf& operator=(const Cf&) = delete;
};

CFStringRef cfString(const std::string& s) { return CFStringCreateWithCString(kCFAllocatorDefault, s.c_str(), kCFStringEncodingUTF8); }

// The generic-password item of this key, without the password.
CFMutableDictionaryRef itemQuery(const Key& key) {
  CFMutableDictionaryRef q = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  Cf service(cfString("io.github.gtty.callbook." + key.service)), account(cfString(key.user));
  CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
  CFDictionarySetValue(q, kSecAttrService, service.ref);
  CFDictionarySetValue(q, kSecAttrAccount, account.ref);
  return q;
}

std::string statusText(OSStatus st) {
  std::string out = "Keychain error " + std::to_string(static_cast<long>(st));
  Cf msg(SecCopyErrorMessageString(st, nullptr));
  char buf[256];
  if (msg.ref && CFStringGetCString(static_cast<CFStringRef>(msg.ref), buf, sizeof buf, kCFStringEncodingUTF8)) out = buf;
  return out;
}

// The Keychain calls answer at once; the result is still delivered from the main loop,
// like libsecret's, so the caller is never called back from inside its own call.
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
const char* backendName() { return "the Keychain"; }

void lookup(const Key& key, GCancellable* cancel,
            std::function<void(bool, const std::string&, const std::string&)> done) {
  Cf query(itemQuery(key));
  auto q = static_cast<CFMutableDictionaryRef>(const_cast<void*>(query.ref));
  CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
  CFDictionarySetValue(q, kSecMatchLimit, kSecMatchLimitOne);
  CFTypeRef result = nullptr;
  const OSStatus st = SecItemCopyMatching(q, &result);
  Cf data(result);
  std::string pw, err;
  bool found = false;
  if (st == errSecSuccess && data.ref) {
    auto d = static_cast<CFDataRef>(data.ref);
    pw.assign(reinterpret_cast<const char*>(CFDataGetBytePtr(d)), static_cast<size_t>(CFDataGetLength(d)));
    found = true;
  } else if (st != errSecItemNotFound) {
    err = statusText(st);
  }
  later(cancel, [done = std::move(done), found, pw, err] { done(found, pw, err); });
}

void store(const Key& key, const std::string& password, GCancellable* cancel,
           std::function<void(bool, const std::string&)> done) {
  Cf query(itemQuery(key));
  auto q = static_cast<CFMutableDictionaryRef>(const_cast<void*>(query.ref));
  Cf data(CFDataCreate(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(password.data()), static_cast<CFIndex>(password.size())));
  // Change the item if it is there, add it if not.
  Cf change(CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
  CFDictionarySetValue(static_cast<CFMutableDictionaryRef>(const_cast<void*>(change.ref)), kSecValueData, data.ref);
  OSStatus st = SecItemUpdate(q, static_cast<CFDictionaryRef>(change.ref));
  if (st == errSecItemNotFound) {
    Cf label(cfString("gtty callbook: " + key.user + " at " + key.service));
    CFDictionarySetValue(q, kSecAttrLabel, label.ref);
    CFDictionarySetValue(q, kSecValueData, data.ref);
    st = SecItemAdd(q, nullptr);
  }
  const std::string err = st == errSecSuccess ? "" : statusText(st);
  later(cancel, [done = std::move(done), ok = st == errSecSuccess, err] { done(ok, err); });
}

void clear(const Key& key) {
  Cf query(itemQuery(key));
  SecItemDelete(static_cast<CFDictionaryRef>(query.ref));
}

#else

bool available() { return false; }
const char* backendName() { return "a keyring"; }
void lookup(const Key&, GCancellable*, std::function<void(bool, const std::string&, const std::string&)> done) {
  done(false, "", "this build has no keyring support");
}
void store(const Key&, const std::string&, GCancellable*, std::function<void(bool, const std::string&)> done) {
  done(false, "this build has no keyring support");
}
void clear(const Key&) {}

#endif

}  // namespace gtty::secrets
