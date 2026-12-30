// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Passwords and keys (the callbook password, the QRZ.com logbook key, the Wavelog token, the
// World Radio League key) in
// the system's keyring: the Secret Service (GNOME Keyring,
// KWallet) through libsecret on Linux, the Keychain on macOS. A build without either
// reports available() false and the password stays in the configuration file.
#pragma once
#include <functional>
#include <string>

#include <gio/gio.h>

namespace gtty::secrets {

struct Key {
  std::string service;   // "qrz", "hamqth", "qrz-logbook", "wavelog", "wrl"
  std::string user;      // the account: username, callsign, or the site's address
};

// This build has a keyring to talk to. Whether one answers is known only by asking.
bool available();
const char* backendName();   // for messages: "the system keyring", "the Keychain"

// The answers arrive on the GTK main loop. Nothing is called once `cancel` is cancelled:
// the window cancels it when it goes away.
// found false and err empty: the keyring answered and has no such password.
void lookup(const Key& key, GCancellable* cancel,
            std::function<void(bool found, const std::string& password, const std::string& err)> done);
void store(const Key& key, const std::string& password, GCancellable* cancel,
           std::function<void(bool ok, const std::string& err)> done);
void clear(const Key& key);

}  // namespace gtty::secrets
