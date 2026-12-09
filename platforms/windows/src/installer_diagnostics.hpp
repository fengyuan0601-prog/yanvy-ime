// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <windows.h>
#include <cstring>
#include <string>
#include "version.hpp"
#include "installer_startup.hpp"

namespace yanvy {
// A closed set of phases avoids passing command lines, paths, or exception
// messages into user-shareable diagnostics. The worker supplies the phase;
// an exit status alone cannot reliably identify which operation failed.
enum class InstallerPhase {
  unknown, startup, data_prepare, machine_install, user_configuration, destination, extraction, dependencies, engine_launch, engine_check,
  registration, rollback, cleanup, uninstall, user_profile, user_scheme, broker_readiness
};
inline const wchar_t* DiagnosticPhaseName(InstallerPhase phase) {
  switch (phase) {
    case InstallerPhase::startup: return L"startup";
    case InstallerPhase::data_prepare: return L"data-prepare";
    case InstallerPhase::machine_install: return L"machine-install";
    case InstallerPhase::user_configuration: return L"user-configuration";
    case InstallerPhase::user_profile: return L"user-profile";
    case InstallerPhase::user_scheme: return L"user-scheme";
    case InstallerPhase::broker_readiness: return L"broker-readiness";
    case InstallerPhase::destination: return L"destination";
    case InstallerPhase::extraction: return L"extraction";
    case InstallerPhase::dependencies: return L"dependencies";
    case InstallerPhase::engine_launch: return L"engine-launch";
    case InstallerPhase::engine_check: return L"engine-check";
    case InstallerPhase::registration: return L"registration";
    case InstallerPhase::rollback: return L"rollback";
    case InstallerPhase::cleanup: return L"cleanup";
    case InstallerPhase::uninstall: return L"uninstall";
    default: return L"unknown";
  }
}
inline const wchar_t* DiagnosticArchitecture(WORD architecture) {
  switch (architecture) {
    case PROCESSOR_ARCHITECTURE_AMD64: return L"x64";
    case PROCESSOR_ARCHITECTURE_INTEL: return L"x86";
    case PROCESSOR_ARCHITECTURE_ARM64: return L"arm64";
    case PROCESSOR_ARCHITECTURE_ARM: return L"arm";
    default: return L"unknown";
  }
}
enum class InstallerPrivilege { unknown,ordinary,elevated,restricted };
enum class InstallerUac { unknown,enabled,disabled };
struct InstallerEnvironment {
  bool windows_version_known = false;
  DWORD major = 0, minor = 0, build = 0;
  WORD native_architecture = PROCESSOR_ARCHITECTURE_UNKNOWN;
  WORD process_architecture = PROCESSOR_ARCHITECTURE_UNKNOWN;
  InstallerPrivilege process_token = InstallerPrivilege::unknown;
  InstallerPrivilege desktop_token = InstallerPrivilege::unknown;
  InstallerUac uac_setting = InstallerUac::unknown;
};
inline InstallerPrivilege InstallerTokenState(const InstallerToken& token){
  return token.elevated?InstallerPrivilege::elevated:OrdinaryInstallerToken(token)?InstallerPrivilege::ordinary:InstallerPrivilege::restricted;
}
inline const wchar_t* InstallerTokenName(InstallerPrivilege state){
  switch(state){case InstallerPrivilege::elevated:return L"elevated";case InstallerPrivilege::ordinary:return L"ordinary";case InstallerPrivilege::restricted:return L"restricted";default:return L"unknown";}
}
inline const wchar_t* InstallerUacName(InstallerUac state){
  switch(state){case InstallerUac::enabled:return L"enabled";case InstallerUac::disabled:return L"disabled";default:return L"unknown";}
}
inline InstallerEnvironment CollectInstallerEnvironment() {
  InstallerEnvironment result;
  SYSTEM_INFO system{}; GetNativeSystemInfo(&system);
  result.native_architecture = system.wProcessorArchitecture;
#if defined(_M_X64) || defined(__x86_64__)
  result.process_architecture = PROCESSOR_ARCHITECTURE_AMD64;
#elif defined(_M_IX86) || defined(__i386__)
  result.process_architecture = PROCESSOR_ARCHITECTURE_INTEL;
#elif defined(_M_ARM64) || defined(__aarch64__)
  result.process_architecture = PROCESSOR_ARCHITECTURE_ARM64;
#endif
  // Avoid GetVersionEx's manifest-dependent version lie. If this system API
  // is unavailable, report unknown rather than inventing a Windows version.
  using ReadVersion = LONG (WINAPI*)(OSVERSIONINFOW*);
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  FARPROC address = ntdll ? GetProcAddress(ntdll,"RtlGetVersion") : nullptr;
  ReadVersion read = nullptr;
  static_assert(sizeof(read)==sizeof(address));
  std::memcpy(&read,&address,sizeof(read));
  OSVERSIONINFOW version{}; version.dwOSVersionInfoSize = sizeof(version);
  if (read && read(&version) >= 0) {
    result.windows_version_known = true;
    result.major = version.dwMajorVersion; result.minor = version.dwMinorVersion;
    result.build = version.dwBuildNumber;
  }
  InstallerToken token;
  if(SUCCEEDED(ReadInstallerToken(GetCurrentProcess(),token)))result.process_token=InstallerTokenState(token);
  DWORD pid=0;GetWindowThreadProcessId(GetShellWindow(),&pid);
  HANDLE shell=pid?OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid):nullptr;
  if(shell){if(SUCCEEDED(ReadInstallerToken(shell,token)))result.desktop_token=InstallerTokenState(token);CloseHandle(shell);}
  DWORD enabled=0,bytes=sizeof(enabled);
  if(RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",L"EnableLUA",
      RRF_RT_REG_DWORD|RRF_SUBKEY_WOW6464KEY,nullptr,&enabled,&bytes)==ERROR_SUCCESS)result.uac_setting=enabled?InstallerUac::enabled:InstallerUac::disabled;
  return result;
}
inline std::wstring DiagnosticHex(DWORD code) {
  constexpr wchar_t digits[] = L"0123456789ABCDEF";
  std::wstring text = L"0x00000000";
  for (unsigned i=0;i<8;++i) text[9-i] = digits[(code >> (i*4)) & 15];
  return text;
}
inline const wchar_t* DiagnosticExitCategory(DWORD code) {
  switch (code) {
    case 0: return L"success";
    case ERROR_ELEVATION_REQUIRED: case 0x800702E4: return L"elevation-required";
    case ERROR_CANCELLED: case 0x800704C7: return L"authorization-cancelled";
    case ERROR_ACCESS_DENIED: case 0x80070005: return L"access-denied";
    case WAIT_TIMEOUT: case 0x80070102: return L"timeout";
    case 0xC000001D: return L"illegal-instruction";
    case 0xC0000005: return L"access-violation";
    case 0xC000007B: return L"invalid-image-format";
    case 0xC0000135: return L"dependency-not-found";
    case 0xC0000142: return L"dll-initialization-failed";
    case 0xC0000409: return L"fail-fast";
    default: return L"unclassified";
  }
}
inline std::wstring FormatInstallerDiagnostic(InstallerPhase phase, DWORD result,
    const InstallerEnvironment& environment) {
  // All strings come from compiled constants; the API accepts no paths,
  // messages, user text or other arbitrary strings.
  std::wstring text = L"YANVY diagnostic v1\r\nrelease=";
  text += kVersion;
  text += L"\r\nwindows=";
  text += environment.windows_version_known ? std::to_wstring(environment.major)+L"."+
      std::to_wstring(environment.minor)+L"."+std::to_wstring(environment.build) : L"unknown";
  text += L"\r\nnative_arch="; text += DiagnosticArchitecture(environment.native_architecture);
  text += L"\r\nprocess_arch="; text += DiagnosticArchitecture(environment.process_architecture);
  text += L"\r\nphase="; text += DiagnosticPhaseName(phase);
  text += L"\r\nresult=" + DiagnosticHex(result);
  // Existing installers wrap unexpected small engine exits to distinguish
  // them from their own result codes. Keep both values, not just the low word.
  const bool wrapped = (result & 0xFFFF0000u) == 0xA1260000u;
  const DWORD child = wrapped ? result & 0xFFFFu : result;
  if (wrapped) text += L"\r\nchild_exit=" + DiagnosticHex(child);
  text += L"\r\ncategory="; text += DiagnosticExitCategory(child);
  text += L"\r\nprocess_token="; text += InstallerTokenName(environment.process_token);
  text += L"\r\ndesktop_token="; text += InstallerTokenName(environment.desktop_token);
  text += L"\r\nuac_setting="; text += InstallerUacName(environment.uac_setting);
  if(phase==InstallerPhase::startup&&result==ERROR_ELEVATION_REQUIRED)text+=L"\r\nrequired_context=ordinary-user";
  if (phase == InstallerPhase::engine_check && result == 26)
    text += L"\r\nlegacy_detail=original-exit-unavailable";
  text += L"\r\n";
  return text;
}
// ---- Readable Chinese presentation ---------------------------------------
// Built only from the same closed set of values as the raw report; the raw
// report is appended unchanged so it can still be copied into an issue.
inline const wchar_t* DiagnosticPhaseLabel(InstallerPhase phase) {
  switch (phase) {
    case InstallerPhase::startup: return L"启动检查";
    case InstallerPhase::data_prepare: return L"准备离线词库";
    case InstallerPhase::machine_install: return L"安装系统组件";
    case InstallerPhase::user_configuration: return L"当前用户配置";
    case InstallerPhase::user_profile: return L"为当前用户启用输入法";
    case InstallerPhase::user_scheme: return L"保存默认输入方案";
    case InstallerPhase::broker_readiness: return L"确认新版引擎已启动";
    case InstallerPhase::destination: return L"检查词库位置";
    case InstallerPhase::extraction: return L"解压安装文件";
    case InstallerPhase::dependencies: return L"检查组件依赖";
    case InstallerPhase::engine_launch: return L"启动输入引擎";
    case InstallerPhase::engine_check: return L"校验词库与隐私策略";
    case InstallerPhase::registration: return L"注册系统输入法";
    case InstallerPhase::rollback: return L"安全回退";
    case InstallerPhase::cleanup: return L"清理旧版本文件";
    case InstallerPhase::uninstall: return L"卸载系统组件";
    default: return L"未能确定";
  }
}
inline const wchar_t* DiagnosticCategoryLabel(const wchar_t* category) {
  const std::wstring value = category;
  if (value == L"success") return L"成功";
  if (value == L"elevation-required") return L"当前权限环境不符合要求";
  if (value == L"authorization-cancelled") return L"已取消管理员授权";
  if (value == L"access-denied") return L"Windows 拒绝了访问";
  if (value == L"timeout") return L"等待超时";
  if (value == L"illegal-instruction") return L"处理器不支持所需指令";
  if (value == L"access-violation") return L"程序发生内存访问错误";
  if (value == L"invalid-image-format") return L"程序文件格式无效";
  if (value == L"dependency-not-found") return L"缺少系统依赖组件";
  if (value == L"dll-initialization-failed") return L"组件初始化失败";
  if (value == L"fail-fast") return L"程序主动终止以保护数据";
  return L"其他错误";
}
// Installer-defined result codes (see yanvy.nsi, launcher.cpp, install_registry.hpp).
inline const wchar_t* DiagnosticResultLabel(DWORD result) {
  switch (result) {
    case 0: return L"已完成";
    case 10: return L"位置无效，或目录中已有其他文件";
    case 11: return L"已有安装未通过同包完整性确认";
    case 12: return L"复用了已验证的词库";
    case 20: case 21: return L"文件处理失败（磁盘空间或权限）";
    case 23: return L"组件或系统依赖无法加载";
    case 24: case 25: case 26: case 29: case 32: return L"词库或隐私策略校验未通过";
    case 27: return L"无法访问词库目录";
    case 28: return L"路径包含链接或重解析点";
    case 30: return L"Windows 未完成输入法注册或注销";
    case 31: return L"安全回退未完成，文件已保留";
    case 33: return L"部分旧文件正在使用，已保留";
    case 40: return L"安装载荷无法启动";
    case 41: return L"系统组件目录未通过保护检查";
    case 42: return L"现有文件与本安装包不一致";
    case 43: return L"无法写入用户临时目录";
    case 44: return L"已安装更新的版本，拒绝降级";
    case 3010: return L"已完成，部分文件将在重启后清理";
    case ERROR_BUSY: return L"已有安装或卸载任务正在进行";
    default: return nullptr;
  }
}
inline const wchar_t* DiagnosticTokenLabel(InstallerPrivilege state) {
  switch (state) {
    case InstallerPrivilege::ordinary: return L"普通用户";
    case InstallerPrivilege::elevated: return L"管理员（已提升）";
    case InstallerPrivilege::restricted: return L"受限";
    default: return L"未知";
  }
}
inline std::wstring FormatInstallerDiagnosticReadable(InstallerPhase phase, DWORD result,
    const InstallerEnvironment& environment) {
  const bool wrapped = (result & 0xFFFF0000u) == 0xA1260000u;
  const DWORD child = wrapped ? result & 0xFFFFu : result;
  // Label, tab, value: the diagnostics window sets one tab stop.
  std::wstring text;
  const auto row = [&](const wchar_t* label, const std::wstring& value) { text += label; text += L"\t"; text += value; text += L"\r\n"; };
  row(L"出错阶段", DiagnosticPhaseLabel(phase));
  const wchar_t* own = wrapped ? nullptr : DiagnosticResultLabel(result);
  row(L"结果", std::wstring(own ? own : DiagnosticCategoryLabel(DiagnosticExitCategory(child))) + L"（" + DiagnosticHex(result) + L"）");
  if (wrapped) row(L"引擎退出码", DiagnosticHex(child));
  row(L"言舟版本", kVersion);
  row(L"Windows", (environment.windows_version_known ? std::to_wstring(environment.major) + L"." +
      std::to_wstring(environment.minor) + L"." + std::to_wstring(environment.build) : std::wstring(L"未知")) +
      L"（系统 " + DiagnosticArchitecture(environment.native_architecture) + L"，安装程序 " +
      DiagnosticArchitecture(environment.process_architecture) + L"）");
  row(L"当前进程", DiagnosticTokenLabel(environment.process_token));
  row(L"桌面进程", DiagnosticTokenLabel(environment.desktop_token));
  row(L"用户账户控制", environment.uac_setting == InstallerUac::enabled ? L"已开启" :
      environment.uac_setting == InstallerUac::disabled ? L"已关闭" : L"未知");
  if (phase == InstallerPhase::startup && result == ERROR_ELEVATION_REQUIRED)
    text += L"\r\n建议：请以普通用户身份直接双击安装包，不要使用“以管理员身份运行”。\r\n";
  else if (result == 44)
    text += L"\r\n建议：如需改用此版本，请先在 Windows 设置中卸载当前版本。\r\n";
  else if (result == 33 || result == 3010)
    text += L"\r\n建议：重启电脑后，被占用的旧文件会被自动清理。\r\n";
  text += L"\r\n—— 原始信息（可复制）——\r\n";
  text += FormatInstallerDiagnostic(phase, result, environment);
  return text;
}
}  // namespace yanvy
