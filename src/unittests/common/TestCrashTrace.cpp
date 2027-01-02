/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

// Test infrastructure only: a hard fault in a test prints the faulting thread's stack, resolved to
// function and source line when the image has symbols, to stderr and to DESKFLOW_TEST_CRASH_DIR
// (or the folder of the suite's private settings file).
// The handler never allocates and is the first to see the fault; it then lets the fault carry on.

#ifdef _WIN32

#include <filesystem>

#include <windows.h>
#include <dbghelp.h>

namespace {

constexpr size_t kTextMax = 512;
constexpr DWORD kMaxFrames = 64;

void append(char *buffer, size_t capacity, size_t &length, const char *text)
{
  while (*text != '\0' && length + 1 < capacity) {
    buffer[length++] = *text++;
  }
  buffer[length] = '\0';
}

void appendHex(char *buffer, size_t capacity, size_t &length, DWORD64 value, DWORD digits)
{
  static const char *kDigits = "0123456789abcdef";
  append(buffer, capacity, length, "0x");
  for (int shift = (digits - 1) * 4; shift >= 0; shift -= 4) {
    char cell[2] = {kDigits[(value >> shift) & 0xf], '\0'};
    append(buffer, capacity, length, cell);
  }
}

void appendDec(char *buffer, size_t capacity, size_t &length, DWORD value)
{
  char cells[12] = {};
  int used = 0;
  do {
    cells[used++] = static_cast<char>('0' + value % 10);
    value /= 10;
  } while (value != 0);
  while (used > 0) {
    char cell[2] = {cells[--used], '\0'};
    append(buffer, capacity, length, cell);
  }
}

class Sink
{
public:
  Sink()
  {
    wchar_t override[MAX_PATH] = {};
    auto length = GetEnvironmentVariableW(L"DESKFLOW_TEST_CRASH_DIR", override, MAX_PATH);
    std::filesystem::path directory;
    if (length > 0 && length < MAX_PATH) {
      directory = override;
    } else {
      // the suite's private settings file sits in its own test-env folder
      wchar_t settings[MAX_PATH] = {};
      length = GetEnvironmentVariableW(L"DESKFLOW_SETTINGS_FILE", settings, MAX_PATH);
      if (length == 0 || length >= MAX_PATH) {
        return;
      }
      directory = std::filesystem::path(settings).parent_path();
    }
    if (directory.empty()) {
      return;
    }
    const auto name = (directory / ("crash-trace-" + std::to_string(GetCurrentProcessId()) + ".txt")).wstring();
    m_file = CreateFileW(name.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
  }

  //! close releases the file; the handler closes it on every way out
  void close()
  {
    if (m_file != INVALID_HANDLE_VALUE) {
      CloseHandle(m_file);
      m_file = INVALID_HANDLE_VALUE;
    }
  }
  Sink(const Sink &) = delete;
  Sink &operator=(const Sink &) = delete;

  void line(const char *head, const char *tail = "")
  {
    char buffer[kTextMax] = {};
    size_t length = 0;
    append(buffer, sizeof(buffer), length, head);
    append(buffer, sizeof(buffer), length, tail);
    append(buffer, sizeof(buffer), length, "\r\n");
    const auto *bytes = reinterpret_cast<const BYTE *>(buffer);
    const auto size = static_cast<DWORD>(length);
    if (m_file != INVALID_HANDLE_VALUE) {
      DWORD written = 0;
      WriteFile(m_file, bytes, size, &written, nullptr);
      FlushFileBuffers(m_file);
    }
    const auto err = GetStdHandle(STD_ERROR_HANDLE);
    if (err != nullptr && err != INVALID_HANDLE_VALUE) {
      DWORD written = 0;
      WriteFile(err, bytes, size, &written, nullptr);
    }
  }

  void hex(const char *head, DWORD64 value)
  {
    char buffer[kTextMax] = {};
    size_t length = 0;
    append(buffer, sizeof(buffer), length, head);
    appendHex(buffer, sizeof(buffer), length, value, sizeof(DWORD64) * 2);
    line(buffer);
  }

  void dec(const char *head, DWORD value)
  {
    char buffer[kTextMax] = {};
    size_t length = 0;
    append(buffer, sizeof(buffer), length, head);
    appendDec(buffer, sizeof(buffer), length, value);
    line(buffer);
  }

private:
  HANDLE m_file = INVALID_HANDLE_VALUE;
};

bool isHardFault(DWORD code)
{
  switch (code) {
  case EXCEPTION_ACCESS_VIOLATION:
  case EXCEPTION_ILLEGAL_INSTRUCTION:
  case EXCEPTION_IN_PAGE_ERROR:
  case EXCEPTION_INVALID_HANDLE:
  case EXCEPTION_PRIV_INSTRUCTION:
  case EXCEPTION_INT_DIVIDE_BY_ZERO:
  case 0xc0000374: // heap corruption
  case 0xc0000409: // fail fast
    return true;
  default:
    return false;
  }
}

void logFault(Sink &sink, LPEXCEPTION_POINTERS info)
{
  const auto *record = info->ExceptionRecord;
  sink.hex("code: ", record->ExceptionCode);
  sink.hex("address: ", reinterpret_cast<DWORD64>(record->ExceptionAddress));
  if (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2) {
    const auto kind = record->ExceptionInformation[0];
    sink.line("kind: ", kind == 1 ? "read" : (kind == 0 ? "write" : "execute"));
    sink.hex("target: ", record->ExceptionInformation[1]);
  }
  sink.dec("pid: ", GetCurrentProcessId());
  sink.dec("tid: ", GetCurrentThreadId());
#if defined(_M_X64)
  const auto *context = info->ContextRecord;
  sink.hex("rcx: ", context->Rcx);
  sink.hex("rdx: ", context->Rdx);
  sink.hex("r8: ", context->R8);
  sink.hex("r9: ", context->R9);
  sink.hex("rax: ", context->Rax);
  sink.hex("rbx: ", context->Rbx);
  sink.hex("rsi: ", context->Rsi);
  sink.hex("rdi: ", context->Rdi);
  sink.hex("rbp: ", context->Rbp);
  sink.hex("rsp: ", context->Rsp);
  sink.hex("r12: ", context->R12);
  sink.hex("r13: ", context->R13);
  sink.hex("r14: ", context->R14);
  sink.hex("r15: ", context->R15);
#endif
}

void logFrame(Sink &sink, HANDLE process, DWORD index, DWORD64 pc)
{
  char head[kTextMax] = {};
  size_t length = 0;
  appendDec(head, sizeof(head), length, index);
  append(head, sizeof(head), length, ": ");
  appendHex(head, sizeof(head), length, pc, 2 * sizeof(void *));

  IMAGEHLP_MODULE64 module = {};
  module.SizeOfStruct = sizeof(module);
  if (SymGetModuleInfo64(process, pc, &module)) {
    append(head, sizeof(head), length, " ");
    append(head, sizeof(head), length, module.ModuleName);
    append(head, sizeof(head), length, "+");
    char cells[17] = {};
    size_t used = 0;
    appendHex(cells, sizeof(cells), used, pc - module.BaseOfImage, 1);
    append(head, sizeof(head), length, cells);
  }
  sink.line(head);

  alignas(SYMBOL_INFO) BYTE storage[sizeof(SYMBOL_INFO) + MAX_SYM_NAME] = {};
  auto *symbol = reinterpret_cast<SYMBOL_INFO *>(storage);
  symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
  symbol->MaxNameLen = MAX_SYM_NAME;
  DWORD64 displacement = 0;
  if (SymFromAddr(process, pc, &displacement, symbol)) {
    IMAGEHLP_LINE64 source = {};
    source.SizeOfStruct = sizeof(source);
    DWORD lineDisplacement = 0;
    if (SymGetLineFromAddr64(process, pc, &lineDisplacement, &source)) {
      char tail[kTextMax] = {};
      size_t tailLength = 0;
      append(tail, sizeof(tail), tailLength, "    ");
      append(tail, sizeof(tail), tailLength, source.FileName);
      append(tail, sizeof(tail), tailLength, ":");
      appendDec(tail, sizeof(tail), tailLength, source.LineNumber);
      sink.line(" ", tail);
    }
    sink.line("    ", symbol->Name);
  } else {
    sink.line("    (no symbol)");
  }
}

void logStack(Sink &sink, HANDLE process, LPEXCEPTION_POINTERS info)
{
#if defined(_M_X64)
  CONTEXT context = *info->ContextRecord;
  STACKFRAME64 frame = {};
  frame.AddrPC.Offset = context.Rip;
  frame.AddrPC.Mode = AddrModeFlat;
  frame.AddrFrame.Offset = context.Rbp;
  frame.AddrFrame.Mode = AddrModeFlat;
  frame.AddrStack.Offset = context.Rsp;
  frame.AddrStack.Mode = AddrModeFlat;
  for (DWORD index = 1; index <= kMaxFrames; index++) {
    const auto ok = StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context,
                                nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr);
    if (!ok || frame.AddrPC.Offset == 0) {
      break;
    }
    logFrame(sink, process, index, frame.AddrPC.Offset);
  }
#else
  (void)sink;
  (void)process;
  (void)info;
#endif
}

//! s_stage tells which step of the handler was running if that step itself faults
volatile LONG s_stage = 0;

//! traceFault writes the report; every pointer it follows is that of the fault
void traceFault(Sink &sink, HANDLE process, LPEXCEPTION_POINTERS info)
{
  SymRefreshModuleList(process);
  sink.line("== test crash trace ==");
  s_stage = 1;
  logFault(sink, info);
  s_stage = 2;
  logStack(sink, process, info);
  s_stage = 0;
  sink.line("== end ==");
}

LONG CALLBACK onFault(PEXCEPTION_POINTERS info)
{
  if (!isHardFault(info->ExceptionRecord->ExceptionCode)) {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  static SRWLOCK lock = SRWLOCK_INIT;
  if (!TryAcquireSRWLockExclusive(&lock)) {
    return EXCEPTION_CONTINUE_SEARCH; // a fault inside this handler: the report stays as written
  }
  HANDLE process = GetCurrentProcess();
  Sink sink;
  __try {
    traceFault(sink, process, info);
  }
  __except (EXCEPTION_EXECUTE_HANDLER) {
    // the walk itself faulted: say where it stopped, with what was written so far
    char text[64] = {};
    size_t length = 0;
    append(text, sizeof(text), length, "== trace stopped in step ");
    appendDec(text, sizeof(text), length, static_cast<DWORD>(s_stage));
    append(text, sizeof(text), length, " ==");
    sink.line(text);
  }
  sink.close();
  ReleaseSRWLockExclusive(&lock);
  return EXCEPTION_CONTINUE_SEARCH;
}

struct Installer
{
  Installer()
  {
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS);
    if (SymInitialize(GetCurrentProcess(), nullptr, TRUE)) {
      AddVectoredExceptionHandler(1, onFault);
    }
  }
};

const Installer s_installer;

} // namespace

#endif // _WIN32
