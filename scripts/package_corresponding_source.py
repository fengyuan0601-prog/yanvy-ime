#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Bundle committed YANVY and pinned upstream sources alongside the Windows test binary."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
import shutil
from pathlib import Path
import subprocess
import tempfile
import zipfile
from release_version import VERSION

ROOT=Path(__file__).resolve().parents[1]
PINS={".":"295cb2ab68f89ee9d3237c7d4b8033bda3f3b635",
      "deps/glog":"b33e3bad4c46c8a6345525fd822af355e5ef9446",
      "deps/leveldb":"99b3c03b3284f5886f9ef9a4ef703d57373e61be",
      "deps/marisa-trie":"0d4e8ab58eec355facf8f65ff11ef811b330e373",
      "deps/opencc":"e5d6c5f1b78e28a5797e7ad3ede3513314e544b7",
      "deps/yaml-cpp":"f7320141120f720aecc4c32be25586e7da9eb978",
      "plugins/lua":"7f3eca2ce659fc2401b8acb52bd2182b433e12b1",
      "plugins/lua/thirdparty":"9c53b362229766a97b83683b9541c46679118a90",
      "plugins/octagram":"bd12863f45fbbd5c7db06d5ec8be8987b10253bf",
      "plugins/predict":"72e4d717e56c6542569c88b317700b3471164c42"}
MINIMAL_SOURCES={path:revision for path,revision in PINS.items()
                 if path!="deps/glog" and not path.startswith("plugins/")}
BOOST_192_SHA256="57f2ded2390068a44d88748425067e01a8c285257a4d9611d04ade9d8ec68615"

def head(repo):
    return subprocess.check_output(["git","rev-parse","HEAD"],cwd=repo,text=True).strip()

def fixed_entry(name,epoch,compress_type=zipfile.ZIP_DEFLATED):
    """Archive member stamped with the source time (SOURCE_DATE_EPOCH or commit)."""
    stamp=datetime.fromtimestamp(max(epoch,315532800),timezone.utc)
    info=zipfile.ZipInfo(name,date_time=stamp.timetuple()[:6])
    info.compress_type=compress_type
    info.external_attr=0o644<<16
    return info

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--librime-root",type=Path,required=True)
    p.add_argument("--boost-archive",type=Path,required=True)
    p.add_argument("--rime-build",type=Path,help="Use the matching engine-build.json for a minimal DLL")
    p.add_argument("--temp-dir",type=Path,required=True)
    p.add_argument("--output",type=Path,required=True)
    a=p.parse_args()
    if a.output.exists():raise SystemExit("Source output already exists; choose a new file.")
    if subprocess.check_output(["git","status","--porcelain"],cwd=ROOT,text=True):
        raise SystemExit("Commit the reviewed project source first.")
    manifest=json.loads((ROOT/"third_party/windows-runtime/manifest.json").read_text(encoding="utf-8"))
    pins=PINS
    if a.rime_build:
        engine=json.loads((a.rime_build/"engine-build.json").read_text(encoding="utf-8-sig"))
        if engine["sources"]!=MINIMAL_SOURCES or engine["external_plugins"]!=[] or engine["boost_headers"]!="1.92.0":
            raise SystemExit("Source archive inputs do not match the supported minimal Windows engine build.")
        if hashlib.sha256((a.rime_build/"rime.dll").read_bytes()).hexdigest()!=engine["sha256"]:
            raise SystemExit("Engine DLL digest differs from its build record.")
        pins=MINIMAL_SOURCES
        manifest={"engine_build":engine,"boost_source_sha256":BOOST_192_SHA256}
    if hashlib.sha256(a.boost_archive.read_bytes()).hexdigest()!=manifest["boost_source_sha256"]:
        raise SystemExit("Boost source archive digest mismatch.")
    commit=head(ROOT)
    epoch=int(os.environ.get("SOURCE_DATE_EPOCH") or
              subprocess.check_output(["git","log","-1","--format=%ct",commit],cwd=ROOT,text=True).strip())
    components=[(ROOT,"yanvy-ime/",commit)]
    for relative,expected in pins.items():
        repo=a.librime_root/relative
        assert head(repo)==expected,(relative,"source revision mismatch")
        prefix="librime/"+(relative.strip("./")+"/" if relative!="." else "")
        components.append((repo,prefix,expected))
    a.output.parent.mkdir(parents=True,exist_ok=True)
    a.temp_dir.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=a.temp_dir,prefix="yanvy-source-") as temporary:
        with zipfile.ZipFile(a.output,"w",compression=zipfile.ZIP_DEFLATED,compresslevel=6) as out:
            for index,(repo,prefix,revision) in enumerate(components):
                archive=Path(temporary)/f"component-{index}.zip"
                subprocess.run(["git","archive","--format=zip",f"--output={archive}",revision],cwd=repo,check=True)
                with zipfile.ZipFile(archive) as src:
                    for info in src.infolist():
                        if info.is_dir():continue
                        name=info.filename
                        if ".git" in Path(name).parts or ".." in Path(name).parts or name.startswith("/"):
                            raise ValueError("Unexpected archive path")
                        info.filename=prefix+name
                        out.writestr(info,src.read(name))
            with a.boost_archive.open("rb") as source,out.open(fixed_entry("dependencies/"+a.boost_archive.name,epoch,zipfile.ZIP_STORED),"w",force_zip64=True) as target:
                shutil.copyfileobj(source,target,1<<20)
            records={"version":VERSION,"yanvy_commit":commit,"rime_sdk":manifest,
                     "components":[{"path":prefix,"commit":revision} for _,prefix,revision in components]}
            out.writestr(fixed_entry("SOURCE-MANIFEST.json",epoch),json.dumps(records,indent=2)+"\n")
            rebuild=(
                "librime/ contains Rime 1.10.0 and the four pinned dependencies built into the DLL.\n"
                "dependencies/ contains the Boost 1.92.0 source archive for the recorded UCRT64 build.\n"
                "See yanvy-ime/scripts/build_windows_rime.ps1 for the checked-out build recipe.\n"
                "Use the source revisions and compiler in SOURCE-MANIFEST.json.\n"
                if a.rime_build else
                "librime/ contains Rime 1.10.0, the SDK's optional plugins, Lua and pinned dependencies.\n"
                "dependencies/ contains Boost 1.84.0. Use the upstream build.bat and the recorded plugins.\n")
            out.writestr(fixed_entry("README-CORRESPONDING-SOURCE.txt",epoch),
                f"YANVY {VERSION} Windows corresponding sources\n\n"
                "Keep this source archive with the installer when redistributing.\n"
                "yanvy-ime/ contains all committed platform, engine adapter, installer scripts,\n"
                "data sources and original licenses. Its platform README gives build steps.\n"
                +rebuild+
                "Compiler and SDK versions may change binary bytes.\n"
                "All components retain their own notices and licenses.\n")
    with zipfile.ZipFile(a.output) as archive:
        assert archive.testzip() is None
        assert not any("/.git/" in name or name.endswith("/.git") for name in archive.namelist())
    if head(ROOT)!=commit or subprocess.check_output(["git","status","--porcelain"],cwd=ROOT,text=True):
        raise SystemExit("Source changed during packaging; discard this intermediate archive and rerun from clean source.")
    print(a.output.resolve())

if __name__=="__main__":main()
