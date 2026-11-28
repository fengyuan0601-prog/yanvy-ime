// SPDX-License-Identifier: BSD-3-Clause
// Same native dialog, isolated synthetic data; no installed settings access.
#include <windows.h>
namespace yanvy{int PhrasePreview(HINSTANCE);}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){return yanvy::PhrasePreview(instance);}
