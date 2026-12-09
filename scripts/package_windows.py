#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Stage a clean offline developer installer tree. No runtime/profile data copied."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
from stage_data import stage
from release_version import VERSION, WINDOWS_VERSION, CHANNEL
from windows_file_version import version_value

ROOT=Path(__file__).resolve().parents[1]

def source_epoch(commit):
    """Reproducible build time: SOURCE_DATE_EPOCH, else the commit time."""
    value=os.environ.get("SOURCE_DATE_EPOCH")
    if value is None:
        value=subprocess.check_output(["git","log","-1","--format=%ct",commit],cwd=ROOT,text=True).strip()
    if not value.isdigit():
        raise SystemExit("SOURCE_DATE_EPOCH must be a non-negative integer.")
    return int(value)

def normalize_times(root,epoch):
    """NSIS stores each file's modification time; fix them for identical output."""
    for path in sorted(root.rglob("*"),key=lambda item:len(item.parts),reverse=True):
        os.utime(path,(epoch,epoch))
    os.utime(root,(epoch,epoch))

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--build",type=Path,required=True)
    p.add_argument("--build-x86",type=Path,required=True)
    engine=p.add_mutually_exclusive_group(required=True)
    engine.add_argument("--rime-build",type=Path,help="Minimal engine output from build_windows_rime.ps1")
    engine.add_argument("--rime-sdk",type=Path,help="Official 1.10.0 SDK for development or historical rebuilds")
    p.add_argument("--stage",type=Path,required=True)
    p.add_argument("--makensis",type=Path)
    a=p.parse_args()
    commit=subprocess.check_output(["git","rev-parse","HEAD"],cwd=ROOT,text=True).strip()
    if subprocess.check_output(["git","status","--porcelain"],cwd=ROOT,text=True):
        raise SystemExit("Commit reviewed source before staging a distributable package.")
    if a.stage.exists() and any(a.stage.iterdir()):
        raise SystemExit("Use a new empty package staging directory.")
    subprocess.run([__import__('sys').executable,str(ROOT/"scripts/generate_policy.py")],check=True)
    if a.rime_build:
        dll=a.rime_build/"rime.dll"
        rime_build=json.loads((a.rime_build/"engine-build.json").read_text(encoding="utf-8-sig"))
        binary=dll.read_bytes()
        if (rime_build["modules"]!=["default"] or rime_build["external_plugins"]!=[] or
                hashlib.sha256(binary).hexdigest()!=rime_build["sha256"] or
                any(marker in binary for marker in (b"luaL_newstate",b"Lua 5.4",b"lua_translator",b"octagram",b"predict_translator"))):
            raise SystemExit("Rebuilt engine does not match its plugin-free build record.")
    else:
        dll=a.rime_sdk/"dist/lib/rime.dll"
        from fetch_windows_sdk import DLL_SHA256
        if hashlib.sha256(dll.read_bytes()).hexdigest()!=DLL_SHA256:
            raise SystemExit("Official SDK DLL checksum mismatch.")
        rime_build={"kind":"upstream-sdk","sha256":DLL_SHA256}
    a.stage.mkdir(parents=True,exist_ok=True)
    for file in ("YANVY-TSF.dll","YANVY-Server.exe","YANVY-Setup.exe","YANVY-Settings.exe","Uninstall.exe"):
        if version_value(a.build/file,'SourceCommit')!=commit or version_value(a.build/file,'FileVersion')!=VERSION:
            raise SystemExit(f"Reconfigure and rebuild {file}: its source commit or version differs from HEAD.")
        shutil.copy2(a.build/file,a.stage/file)
    x86=a.build_x86/"YANVY-TSF.dll"
    if version_value(x86,'SourceCommit')!=commit or version_value(x86,'FileVersion')!=VERSION:
        raise SystemExit("Reconfigure and rebuild the x86 TSF DLL from the current commit.")
    pe=x86.read_bytes();offset=struct.unpack_from('<I',pe,0x3c)[0]
    if pe[offset:offset+4]!=b'PE\0\0' or struct.unpack_from('<H',pe,offset+4)[0]!=0x014c:
        raise SystemExit("The x86 TSF DLL is not a 32-bit Windows binary.")
    shutil.copy2(x86,a.stage/"YANVY-TSF-x86.dll")
    x86_probe=a.build_x86/"YANVY-COM-Architecture-Fixture.exe"
    if version_value(x86_probe,'SourceCommit')!=commit or version_value(x86_probe,'FileVersion')!=VERSION:
        raise SystemExit("Reconfigure and rebuild the x86 COM check from the current commit.")
    pe=x86_probe.read_bytes();offset=struct.unpack_from('<I',pe,0x3c)[0]
    if pe[offset:offset+4]!=b'PE\0\0' or struct.unpack_from('<H',pe,offset+4)[0]!=0x014c:
        raise SystemExit("The x86 COM check is not a 32-bit Windows binary.")
    shutil.copy2(x86_probe,a.stage/"YANVY-Check-x86.exe")
    shutil.copy2(dll,a.stage/"rime.dll")
    stage(a.stage/"data",a.stage/"profile")
    licenses=a.stage/"licenses"
    licenses.mkdir()
    shutil.copy2(ROOT/"LICENSE",licenses/"YANVY-BSD-3-Clause.txt")
    shutil.copy2(ROOT/"LICENSING.md",licenses/"INDEX.md")
    for directory in (ROOT/"third_party").iterdir():
        if directory.is_dir():
            for file in directory.iterdir():
                if file.is_file() and (file.name.startswith(("LICENSE","COPYING","AUTHORS","GCC-")) or file.suffix in (".txt",".json",".md")):
                    target=licenses/directory.name/file.name
                    target.parent.mkdir(exist_ok=True)
                    shutil.copy2(file,target)
    shutil.copy2(ROOT/"third_party/GPL-3.0.txt",licenses/"GPL-3.0.txt")
    shutil.copy2(ROOT/"platforms/windows/TESTING.txt",a.stage/"TESTING.txt")
    dirty=bool(subprocess.check_output(["git","status","--porcelain"],cwd=ROOT,text=True))
    if dirty or subprocess.check_output(["git","rev-parse","HEAD"],cwd=ROOT,text=True).strip()!=commit:
        raise SystemExit("Commit the reviewed sources before creating a distributable package.")
    records={str(f.relative_to(a.stage)).replace("\\","/"):hashlib.sha256(f.read_bytes()).hexdigest()
             for f in a.stage.rglob("*") if f.is_file()}
    epoch=source_epoch(commit)
    github_source=os.environ.get("GITHUB_SHA")==commit and os.environ.get("GITHUB_REPOSITORY")
    info={"version":VERSION,"windows_version":WINDOWS_VERSION,"channel":CHANNEL,"architecture":"x64","unsigned":True,
          "source_commit":commit,
          "source_url":f"https://github.com/{github_source}/tree/{commit}" if github_source else None,
          "source_archive":f"YANVY-{VERSION}-corresponding-source-{commit[:7]}.zip",
          "created_at_utc":datetime.fromtimestamp(epoch,timezone.utc).isoformat(),"created_at_source":"source-commit","rime":"1.10.0",
          "files_sha256":records,"rime_build":rime_build,
          "toolchain":{
              "compiler":version_value(a.build/"YANVY-Server.exe","Compiler"),
              "windows_sdk":version_value(a.build/"YANVY-Server.exe","WindowsSDK") or None,
              "runner_image":os.environ.get("ImageVersion"),
              "nsis":subprocess.check_output([str(a.makensis.resolve()),"/VERSION"],text=True).strip() if a.makensis else None,
          },
          "verification_scope":{
              "audit":"docs/AUDIT-0.2.1.md",
              "evidence":"Refer to verification reports produced for this exact installer."
          }}
    (a.stage/"BUILD-INFO.json").write_text(json.dumps(info,ensure_ascii=False,indent=2)+"\n",encoding="utf-8")
    (a.stage/"YANVY-INSTALL-MARKER.txt").write_text("YANVY "+VERSION+"\n"+commit+"\n",encoding="utf-8")
    (a.stage.parent/(a.stage.name+"-version.nsh")).write_text(
        f'!define YANVY_VERSION "{VERSION}"\n!define YANVY_WINDOWS_VERSION "{WINDOWS_VERSION}"\n',encoding='utf-8')
    files=sorted((f for f in a.stage.rglob("*") if f.is_file()),key=lambda f:str(f))
    lines=['; Generated exact-file removal list. Never recursively delete a user-selected directory.']
    lines += ['!insertmacro RemovePackageFile "$INSTDIR\\'+str(f.relative_to(a.stage)).replace('/','\\')+'"' for f in files]
    directories=sorted((d for d in a.stage.rglob("*") if d.is_dir()),key=lambda d:len(d.parts),reverse=True)
    lines += ['RMDir "$INSTDIR\\'+str(d.relative_to(a.stage)).replace('/','\\')+'"' for d in directories]
    (a.stage.parent/(a.stage.name+"-uninstall.nsh")).write_text("\n".join(lines)+"\n",encoding="utf-8")
    # This list runs exclusively under the original user's token. Never mix
    # executable/runtime files into the freely selected dictionary location.
    denied={'.exe','.dll','.com','.bat','.cmd','.ps1','.vbs','.js'}
    def in_user_payload(f):
        relative=f.relative_to(a.stage)
        return ((relative.parts[0] in ('data','profile') and len(relative.parts)==2 and f.suffix.lower()=='.yaml')
                or (relative.parts[0]=='licenses' and f.suffix.lower() not in denied)
                or (len(relative.parts)==1 and f.name in ('TESTING.txt','BUILD-INFO.json')))
    data_files=[f for f in files if in_user_payload(f)]
    # Embed this independent allowlist in the public installer. Never trust an
    # existing destination's BUILD-INFO.json to authorize privileged reuse.
    data_set=set(data_files)|{a.stage/"YANVY-INSTALL-MARKER.txt"}
    manifest_lines=['YANVY-PACKAGE-MANIFEST 1']
    manifest_lines += [('D' if f in data_set else 'R')+'\t'+hashlib.sha256(f.read_bytes()).hexdigest()+'\t'+
                       f.relative_to(a.stage).as_posix() for f in files]
    with (a.stage.parent/(a.stage.name+"-package-manifest.txt")).open('w',encoding='utf-8',newline='\n') as manifest_file:
        manifest_file.write("\n".join(manifest_lines)+"\n")
    data_lines=['; Exact user-data cleanup; marker is checked and removed by user_data.nsi.']
    data_lines += ['Delete "$INSTDIR\\'+str(f.relative_to(a.stage)).replace('/','\\')+'"' for f in data_files]
    data_lines += ['IfErrors 0 +2','StrCpy $CleanupFileError 1','ClearErrors']
    data_dirs={parent for f in data_files for parent in f.parents if parent!=a.stage and a.stage in parent.parents}
    data_lines += ['RMDir "$INSTDIR\\'+str(d.relative_to(a.stage)).replace('/','\\')+'"'
                   for d in sorted(data_dirs,key=lambda d:len(d.parts),reverse=True)]
    data_lines += ['ClearErrors']
    (a.stage.parent/(a.stage.name+"-data-uninstall.nsh")).write_text("\n".join(data_lines)+"\n",encoding="utf-8")
    normalize_times(a.stage,epoch)
    print(a.stage.resolve())

if __name__=="__main__":main()
