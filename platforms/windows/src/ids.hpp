// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <windows.h>
namespace yanvy {
// New service identity allows an already-running host to instantiate this
// implementation even when it still holds the old service's COM instance.
inline constexpr GUID kService{0x8e3cd943,0x0c6d,0x4f53,{0x94,0x5d,0xa7,0x55,0x9a,0x92,0xc2,0x91}};
inline constexpr GUID kPreviousLearningService{0xa27f32c3,0x6e1f,0x40bf,{0xae,0x07,0x6b,0x38,0xaa,0xc3,0x52,0xf6}};
// 0.1.6 did not attest input scope; its loaded clients remain fixed-mode.
inline constexpr GUID kPreviousPrivacyService{0x84d3504b,0x6482,0x4c0b,{0xb9,0x41,0x3d,0x7d,0xa8,0x21,0xf6,0x19}};
inline constexpr GUID kPreviousDesignService{0x41bd1177,0x8136,0x44da,{0xb0,0x2a,0xc3,0x71,0xf9,0xe8,0x6f,0x23}};
// Keep the accepted 0.1.4 service usable until the new identity is enabled.
inline constexpr GUID kPreviousVisualService{0x56fb5b85,0x3902,0x49ed,{0x95,0xcd,0x03,0x64,0x26,0x34,0x4a,0x53}};
inline constexpr GUID kProfile{0x28059520,0x8c0b,0x44b5,{0x8a,0x81,0xb5,0x14,0x32,0xc3,0xf1,0x49}};
inline constexpr GUID kPreviousLearningProfile{0xc34711e3,0x3ef8,0x4f55,{0x83,0x8b,0x0d,0x4e,0x86,0x46,0x1b,0xa2}};
inline constexpr GUID kPreviousPrivacyProfile{0xd58d051b,0x07e7,0x410b,{0x91,0x90,0x75,0xd0,0x93,0xc9,0xed,0x3c}};
inline constexpr GUID kPreviousDesignProfile{0x54162702,0x7506,0x48b9,{0x8d,0x68,0xb8,0xb7,0x77,0x0e,0xa5,0xa2}};
inline constexpr GUID kPreviousVisualProfile{0x1501319b,0x8c28,0x4f57,{0x93,0xf0,0x4e,0xee,0xe2,0x45,0x04,0xf0}};
// 0.1.3 can remain loaded while its original settings entry is forwarded.
inline constexpr GUID kPreviousRepairService{0xa00b55ba,0x4d04,0x4d88,{0x9c,0x10,0x44,0xc1,0xf3,0xb1,0x18,0x9e}};
inline constexpr GUID kPreviousRepairProfile{0x56a565a4,0xa6de,0x4941,{0xb8,0x80,0x17,0xa6,0x93,0xd0,0xb0,0x74}};
// 0.1.2 omitted the native system-tray visibility flag.
inline constexpr GUID kPreviousNativeService{0xe14b5f1f,0xb302,0x4d99,{0xb9,0x57,0x6e,0x95,0x88,0xac,0xb7,0xcc}};
inline constexpr GUID kPreviousNativeProfile{0xbfc6e7bf,0x7e14,0x4696,{0x9a,0xca,0xec,0x5f,0xa8,0x7e,0xf2,0x58}};
// 0.1.0/0.1.1 hosts can still hold this class without the native mode button.
inline constexpr GUID kPreviousService{0x9877e941,0x5f7a,0x4f0a,{0x89,0x73,0xaf,0x5a,0x66,0x68,0x1d,0x15}};
inline constexpr GUID kPreviousProfile{0x35790895,0x59a7,0x4048,{0x85,0x64,0x8c,0x72,0x7f,0xf8,0xbe,0x5a}};
inline constexpr GUID kLegacyService{0xf0f81899,0x01e7,0x4f10,{0x9c,0x09,0x9c,0x8c,0x36,0x67,0x41,0x84}};
inline constexpr GUID kLegacyProfile{0xa95f02d3,0x1161,0x4b4b,{0x82,0x9a,0xe4,0xc9,0x0f,0x97,0x3b,0x8c}};
#if defined(YANVY_MODE_FIXTURE) || defined(YANVY_TSF_HOST_FIXTURE)
// Assigned random command identities by the fixture before activating TSF.
// Never dispatch SimulatePreservedKey to an installed product's command GUID.
inline GUID kToggleEnglish{},kToggleEnglishRelease{};
#else
inline constexpr GUID kToggleEnglish{0x98120b62,0x08ea,0x460a,{0xaf,0x87,0xc2,0x74,0x21,0x37,0xb3,0x19}};
inline constexpr GUID kToggleEnglishRelease{0xb5a56252,0x8224,0x4d56,{0x86,0x71,0x65,0x12,0xd2,0x2b,0x2c,0x45}};
#endif
inline constexpr wchar_t kClsid[] = L"{8E3CD943-0C6D-4F53-945D-A7559A92C291}";
inline constexpr wchar_t kPreviousLearningClsid[] = L"{A27F32C3-6E1F-40BF-AE07-6B38AAC352F6}";
inline constexpr wchar_t kPreviousPrivacyClsid[] = L"{84D3504B-6482-4C0B-B941-3D7DA821F619}";
inline constexpr wchar_t kPreviousDesignClsid[] = L"{41BD1177-8136-44DA-B02A-C371F9E86F23}";
inline constexpr wchar_t kPreviousVisualClsid[] = L"{56FB5B85-3902-49ED-95CD-036426344A53}";
inline constexpr wchar_t kPreviousRepairClsid[] = L"{A00B55BA-4D04-4D88-9C10-44C1F3B1189E}";
inline constexpr wchar_t kPreviousNativeClsid[] = L"{E14B5F1F-B302-4D99-B957-6E9588ACB7CC}";
inline constexpr wchar_t kPreviousClsid[] = L"{9877E941-5F7A-4F0A-8973-AF5A66681D15}";
inline constexpr wchar_t kLegacyClsid[] = L"{F0F81899-01E7-4F10-9C09-9C8C36674184}";
struct PreviousTextService { const GUID* service;const GUID* profile;const wchar_t* clsid; };
inline constexpr PreviousTextService kPreviousTextServices[] = {
  {&kPreviousLearningService,&kPreviousLearningProfile,kPreviousLearningClsid},
  {&kPreviousPrivacyService,&kPreviousPrivacyProfile,kPreviousPrivacyClsid},
  {&kPreviousDesignService,&kPreviousDesignProfile,kPreviousDesignClsid},
  {&kPreviousVisualService,&kPreviousVisualProfile,kPreviousVisualClsid},
  {&kPreviousRepairService,&kPreviousRepairProfile,kPreviousRepairClsid},
  {&kPreviousNativeService,&kPreviousNativeProfile,kPreviousNativeClsid},
  {&kPreviousService,&kPreviousProfile,kPreviousClsid},
  {&kLegacyService,&kLegacyProfile,kLegacyClsid}
};
// GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT (Windows SDK msctf.h). This capability is
// limited to the native TSF system-tray mode button; no immersive/UI-less claim.
inline constexpr GUID kCategorySystraySupport{0x25504fb4,0x7bab,0x4bc1,{0x9c,0x69,0xcf,0x81,0x89,0x0f,0x0e,0xf5}};
inline constexpr wchar_t kName[] = L"言舟 · YANVY";
inline constexpr LANGID kLanguage = 0x0804;
}
