// SPDX-License-Identifier: BSD-3-Clause
#include "../src/installer_diagnostics.hpp"
#include <iostream>

int wmain() {
  using namespace yanvy;
  InstallerEnvironment env{true,10,0,26100,PROCESSOR_ARCHITECTURE_AMD64,PROCESSOR_ARCHITECTURE_INTEL};
  auto report=FormatInstallerDiagnostic(InstallerPhase::engine_check,0xC000001D,env);
  const std::wstring expected=std::wstring(L"YANVY diagnostic v1\r\nrelease=")+kVersion+L"\r\nwindows=10.0.26100\r\nnative_arch=x64\r\nprocess_arch=x86\r\nphase=engine-check\r\nresult=0xC000001D\r\ncategory=illegal-instruction\r\nprocess_token=unknown\r\ndesktop_token=unknown\r\nuac_setting=unknown\r\n";
  if(report!=expected)return 1;
  report=FormatInstallerDiagnostic(InstallerPhase::engine_check,26,env);
  if(report.find(L"original-exit-unavailable")==std::wstring::npos)return 2;
  report=FormatInstallerDiagnostic(InstallerPhase::engine_check,0xA1260001,env);
  if(report.find(L"result=0xA1260001\r\nchild_exit=0x00000001")==std::wstring::npos)return 3;
  report=FormatInstallerDiagnostic(InstallerPhase::unknown,0xC0000135,{});
  if(report.find(L"windows=unknown\r\nnative_arch=unknown\r\nprocess_arch=unknown\r\nphase=unknown")==std::wstring::npos ||
     report.find(L"dependency-not-found")==std::wstring::npos)return 4;
  auto actual=CollectInstallerEnvironment();
  report=FormatInstallerDiagnostic(InstallerPhase::startup,ERROR_ELEVATION_REQUIRED,env);
  if(report.find(L"phase=startup\r\nresult=0x000002E4\r\ncategory=elevation-required")==std::wstring::npos)return 6;
  if(std::wstring(DiagnosticExitCategory(0x800702E4))!=L"elevation-required"||
      std::wstring(DiagnosticExitCategory(ERROR_CANCELLED))!=L"authorization-cancelled"||
      std::wstring(DiagnosticExitCategory(ERROR_ACCESS_DENIED))!=L"access-denied")return 7;
  if(actual.native_architecture==PROCESSOR_ARCHITECTURE_UNKNOWN || actual.process_architecture==PROCESSOR_ARCHITECTURE_UNKNOWN)return 5;
  report=FormatInstallerDiagnostic(InstallerPhase::broker_readiness,0x80070102,env);
  if(report.find(L"phase=broker-readiness\r\nresult=0x80070102\r\ncategory=timeout")==std::wstring::npos)return 8;
  // Readable Chinese view: summary first, then the unchanged raw report.
  const auto raw=FormatInstallerDiagnostic(InstallerPhase::engine_check,0xC000001D,env);
  auto readable=FormatInstallerDiagnosticReadable(InstallerPhase::engine_check,0xC000001D,env);
  const auto split=readable.find(L"—— 原始信息（可复制）——\r\n");
  if(split==std::wstring::npos||readable.substr(split+std::wstring(L"—— 原始信息（可复制）——\r\n").size())!=raw)return 9;
  if(readable.find(L"出错阶段\t校验词库与隐私策略\r\n")!=0||readable.find(L"处理器不支持所需指令")>=split||readable.find(L"Windows\t10.0.26100")>=split)return 10;
  readable=FormatInstallerDiagnosticReadable(InstallerPhase::startup,44,env);
  if(readable.find(L"拒绝降级")==std::wstring::npos||readable.find(L"先在 Windows 设置中卸载")==std::wstring::npos)return 11;
  readable=FormatInstallerDiagnosticReadable(InstallerPhase::engine_check,0xA1260001,env);
  if(readable.find(L"引擎退出码\t0x00000001")==std::wstring::npos)return 12;
  readable=FormatInstallerDiagnosticReadable(InstallerPhase::startup,ERROR_ELEVATION_REQUIRED,env);
  if(readable.find(L"以管理员身份运行")==std::wstring::npos)return 13;
  // No collected machine details are written by this fixture.
  std::cout << "Minimal installer diagnostics, readable Chinese view and privacy whitelist PASS\n";
  return 0;
}
