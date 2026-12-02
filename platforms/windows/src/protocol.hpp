// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <windows.h>
#include <cstdint>

namespace yanvy {
constexpr uint32_t kMagic = 0x59564e59, kProtocol = 2;
constexpr unsigned kFirstCompatibleBroker = 2, kBrokerVersion = 10;
constexpr uint32_t kRimeModifiers = 0x400000ff;
// This attestation comes from the edit session that will apply the result.
constexpr uint32_t kLearningAllowed = 0x10000000, kManualPhrasesAllowed = 0x20000000;
enum class Op : uint32_t { Focus = 1, Key, Clear, State, OpenSettings, Input, Select, ConfirmCommit, ReplayCode };
// Input and Select use the lower 16 bits of key for a keycode or page index.
// The upper 16 bits carry an optional receipt, echoed by ConfirmCommit.
constexpr uint32_t kKeyCodeMask = 0xffff;
constexpr uint32_t kResponseOk = 1, kConfirmLearning = 2, kSelectAgain = 4, kBrokerRecovering = 8, kBrokerUnavailable = 16;
// Fixed-width, pointer-free local IPC; identical in 32- and 64-bit clients.
struct Request {
  uint32_t magic = kMagic, version = kProtocol;
  Op op = Op::State;
  uint32_t key = 0, modifiers = 0, schema = 0;
  GUID owner{};
};
struct Response {
  // OpenSettings uses handled for HRESULT and ok for a recognized reply.
  // Only Input and Select may carry additional status bits in ok.
  uint32_t magic = kMagic, version = kProtocol, ok = 0, handled = 0;
  uint32_t page = 0, highlighted = 0, count = 0, last_page = 1, cursor = 0;
  wchar_t input[1024]{}, preedit[1024]{}, commit[4096]{};
  wchar_t candidates[10][256]{};
};
static_assert(sizeof(Request) == 40);
static_assert(sizeof(Response) == 17444);
}
