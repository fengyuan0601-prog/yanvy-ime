// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <windows.h>
#include <filesystem>
#include <string>

namespace yanvy {
// Installer transactions are serialized by FileLease (file_lease.hpp): the
// per-user <user data>\setup.lock held by the UI, and the administrators-only
// machine marker (MachineTransactionLockPath) held by the elevated worker.
inline bool InstallationReferencesData(const std::filesystem::path& target,const std::filesystem::path& data){
  return !data.empty()&&_wcsicmp(target.c_str(),data.c_str())==0;
}
}
