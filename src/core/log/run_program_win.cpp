// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// runProgram() on Windows: see log_upload.cpp for the other systems.
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwchar>

#include "core/log/log_upload.h"

namespace gtty {

namespace {

std::wstring wide(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

std::string narrow(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

std::string errorText(DWORD code) {
  wchar_t buf[256] = L"";
  DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0, buf, 256, nullptr);
  std::string s = narrow(std::wstring(buf, n));
  while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '.')) s.pop_back();
  return s.empty() ? "error " + std::to_string(code) : s;
}

// One argument as the program's C runtime will take it apart again: in quotes when it
// has a space or is empty, a quote inside written \" and the backslashes before a quote
// doubled.
void appendArg(std::wstring& line, const std::wstring& arg) {
  if (!line.empty()) line += L' ';
  if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) { line += arg; return; }
  line += L'"';
  size_t slashes = 0;
  for (wchar_t c : arg) {
    if (c == L'\\') { ++slashes; continue; }
    if (c == L'"') { line.append(slashes * 2 + 1, L'\\'); line += L'"'; }
    else { line.append(slashes, L'\\'); line += c; }
    slashes = 0;
  }
  line.append(slashes * 2, L'\\');
  line += L'"';
}

// Where TQSL's installer puts it, which is not on the PATH.
std::wstring installedTqsl() {
  for (const wchar_t* var : {L"ProgramFiles(x86)", L"ProgramFiles"}) {
    wchar_t dir[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(var, dir, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) continue;
    std::wstring path = std::wstring(dir) + L"\\TrustedQSL\\tqsl.exe";
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return path;
  }
  return {};
}

}  // namespace

bool runProgram(const std::vector<std::string>& argv, int timeoutSec, int& exitStatus, std::string& output, std::string& err,
                const std::atomic<bool>* cancel) {
  output.clear();
  if (argv.empty()) { err = "no program"; return false; }

  SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE readEnd = nullptr, writeEnd = nullptr;
  if (!CreatePipe(&readEnd, &writeEnd, &inherit, 0)) { err = errorText(GetLastError()); return false; }
  SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);   // ours alone
  // Nothing to read: it cannot wait for the keyboard.
  HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);

  STARTUPINFOW si{};
  si.cb = sizeof si;
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = nul != INVALID_HANDLE_VALUE ? nul : nullptr;
  si.hStdOutput = writeEnd;
  si.hStdError = writeEnd;
  PROCESS_INFORMATION pi{};
  auto start = [&](const std::wstring& program) {
    std::wstring line;
    appendArg(line, program);
    for (size_t i = 1; i < argv.size(); ++i) appendArg(line, wide(argv[i]));
    return CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &si, &pi) != 0;
  };
  bool started = start(wide(argv[0]));
  DWORD startErr = started ? 0 : GetLastError();
  if (!started && argv[0] == "tqsl") {
    const std::wstring tqsl = installedTqsl();
    if (!tqsl.empty()) {
      started = start(tqsl);
      if (!started) startErr = GetLastError();
    }
  }
  CloseHandle(writeEnd);
  if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
  if (!started) {
    CloseHandle(readEnd);
    err = argv[0] + ": " + errorText(startErr);
    return false;
  }

  // In a job, so that ending the program ends what it started too (a script's own
  // programs would otherwise run on). It starts suspended to be in the job before it
  // can start anything.
  HANDLE job = CreateJobObjectW(nullptr, nullptr);
  if (job) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
    AssignProcessToJobObject(job, pi.hProcess);
  }
  ResumeThread(pi.hThread);

  bool timedOut = false, cancelled = false;
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(timeoutSec);
  for (;;) {
    if (std::chrono::steady_clock::now() >= until) { timedOut = true; break; }
    if (cancel && cancel->load()) { cancelled = true; break; }
    DWORD waiting = 0;
    if (!PeekNamedPipe(readEnd, nullptr, 0, nullptr, &waiting, nullptr)) break;   // the program has closed its output: it is done
    if (waiting == 0) {
      // Done without closing it, when something it started still holds the pipe.
      if (WaitForSingleObject(pi.hProcess, 50) == WAIT_OBJECT_0 &&
          (!PeekNamedPipe(readEnd, nullptr, 0, nullptr, &waiting, nullptr) || waiting == 0)) break;
      continue;
    }
    char buf[4096];
    DWORD got = 0;
    if (!ReadFile(readEnd, buf, std::min<DWORD>(waiting, sizeof buf), &got, nullptr) || got == 0) break;
    if (output.size() < (1u << 20)) output.append(buf, got);
  }
  CloseHandle(readEnd);
  if (timedOut || cancelled) {
    if (job) TerminateJobObject(job, 1);
    TerminateProcess(pi.hProcess, 1);
  }
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 0;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  if (job) CloseHandle(job);
  if (cancelled) { err = argv[0] + " was stopped"; return false; }
  if (timedOut) { err = argv[0] + " did not finish in " + std::to_string(timeoutSec) + " s"; return false; }
  exitStatus = static_cast<int>(code);
  return true;
}

bool writeTempFile(const std::string& prefix, const std::string& suffix, const std::string& content, std::string& path, std::string& err) {
  wchar_t dir[MAX_PATH + 1];
  DWORD n = GetTempPathW(MAX_PATH + 1, dir);
  if (n == 0 || n > MAX_PATH) { err = errorText(GetLastError()); return false; }
  // A name nobody else has: CREATE_NEW fails when the file is there.
  for (int attempt = 0; attempt < 100; ++attempt) {
    wchar_t tag[32];
    std::swprintf(tag, 32, L"%08lx%04x", static_cast<unsigned long>(GetCurrentProcessId()),
                  static_cast<unsigned>((GetTickCount() + static_cast<DWORD>(attempt) * 7919u) & 0xffff));
    const std::wstring wpath = std::wstring(dir, n) + wide(prefix) + tag + wide(suffix);
    HANDLE h = CreateFileW(wpath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
      if (GetLastError() == ERROR_FILE_EXISTS) continue;
      err = errorText(GetLastError());
      return false;
    }
    DWORD wrote = 0;
    const bool ok = WriteFile(h, content.data(), static_cast<DWORD>(content.size()), &wrote, nullptr) && wrote == content.size();
    if (!ok) err = errorText(GetLastError());
    CloseHandle(h);
    path = narrow(wpath);
    if (!ok) DeleteFileW(wpath.c_str());
    return ok;
  }
  err = "no free name";
  return false;
}

}  // namespace gtty
