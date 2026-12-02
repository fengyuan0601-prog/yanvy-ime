# SPDX-License-Identifier: BSD-3-Clause
param(
  [Parameter(Mandatory)][string]$Upstream,
  [Parameter(Mandatory)][string]$WorkDirectory,
  [string]$CMake = 'cmake',
  [int]$Jobs = 6
)
$ErrorActionPreference = 'Stop'
$upstreamRoot = (Resolve-Path -LiteralPath $Upstream).Path
$work = [IO.Path]::GetFullPath($WorkDirectory)
$prefix = Join-Path $work 'dependencies'
[void][IO.Directory]::CreateDirectory($work)
$manifest = Join-Path $work 'engine-build.json'
if (Test-Path -LiteralPath $manifest) { Remove-Item -LiteralPath $manifest }
function Invoke-CMake {
  & $CMake @args
  if ($LASTEXITCODE -ne 0) { throw "CMake failed with exit code $LASTEXITCODE" }
}
$common = @('-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_POLICY_VERSION_MINIMUM=3.10',
    '-DBUILD_SHARED_LIBS=OFF', "-DCMAKE_INSTALL_PREFIX=$prefix")
$dependencies = [ordered]@{
  'yaml-cpp' = @('-DYAML_CPP_BUILD_TESTS=OFF', '-DYAML_CPP_BUILD_TOOLS=OFF', '-DYAML_CPP_BUILD_CONTRIB=OFF', '-DCMAKE_CXX_FLAGS=-include cstdint')
  'leveldb' = @('-DLEVELDB_BUILD_TESTS=OFF', '-DLEVELDB_BUILD_BENCHMARKS=OFF')
  'marisa-trie' = @()
  # GCC 16 diagnoses an unused RapidJSON 1.1 template body before instantiation.
  'opencc' = @('-DENABLE_GTEST=OFF', '-DENABLE_BENCHMARK=OFF', '-DCMAKE_CXX_FLAGS=-include cstdint -Wno-template-body')
}
$pins = [ordered]@{
  '.' = '295cb2ab68f89ee9d3237c7d4b8033bda3f3b635'
  'deps/yaml-cpp' = 'f7320141120f720aecc4c32be25586e7da9eb978'
  'deps/leveldb' = '99b3c03b3284f5886f9ef9a4ef703d57373e61be'
  'deps/marisa-trie' = '0d4e8ab58eec355facf8f65ff11ef811b330e373'
  'deps/opencc' = 'e5d6c5f1b78e28a5797e7ad3ede3513314e544b7'
}
foreach ($entry in $pins.GetEnumerator()) {
  $source = Join-Path $upstreamRoot $entry.Key
  $commit = git -C $source rev-parse HEAD
  if ($LASTEXITCODE -ne 0 -or $commit -ne $entry.Value) { throw "Unexpected source commit: $source" }
  $changes = git -C $source status --porcelain --untracked-files=no --ignore-submodules=all
  if ($LASTEXITCODE -ne 0 -or $changes) { throw "Modified upstream source: $source" }
}
foreach ($entry in $dependencies.GetEnumerator()) {
  $source = Join-Path $upstreamRoot "deps\$($entry.Key)"
  $build = Join-Path $work "$($entry.Key)-build"
  $options = $entry.Value
  Invoke-CMake -S $source -B $build @common @options
  Invoke-CMake --build $build --target install -j $Jobs
}
$build = Join-Path $work 'rime-build'
$dist = Join-Path $work 'dist'
$flags=@('-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_POLICY_VERSION_MINIMUM=3.10',
  '-DBUILD_SHARED_LIBS=ON','-DBUILD_SEPARATE_LIBS=OFF','-DBUILD_TEST=OFF',
  '-DENABLE_LOGGING=OFF','-DENABLE_EXTERNAL_PLUGINS=OFF','-DBUILD_STATIC=ON',
  "-DCMAKE_PREFIX_PATH=$prefix","-DCMAKE_INSTALL_PREFIX=$dist",
  '-DCMAKE_SHARED_LINKER_FLAGS=-static -static-libgcc -static-libstdc++ -s -Wl,--no-insert-timestamp')
Invoke-CMake -E env 'RIME_PLUGINS=' $CMake -S $upstreamRoot -B $build @flags
Invoke-CMake --build $build --target install -j $Jobs
Write-Output $dist
$dll = @(Get-ChildItem -LiteralPath "$dist/lib","$dist/bin" -Filter '*rime.dll' -File -ErrorAction SilentlyContinue)
if ($dll.Count -ne 1) { throw 'Expected one engine DLL' }
Copy-Item -LiteralPath $dll[0].FullName -Destination (Join-Path $work 'rime.dll')
$cache = Get-Content -LiteralPath (Join-Path $build 'CMakeCache.txt')
$compiler = [string](($cache -match '^CMAKE_CXX_COMPILER:FILEPATH=') -replace '^.*?=', '')
$boostConfig = [string](($cache -match '^Boost_DIR:PATH=') -replace '^.*[/\\]Boost-', '')
if (!$compiler -or $boostConfig -notmatch '^\d+\.\d+\.\d+$') { throw 'Engine toolchain metadata missing' }
$compilerDescription = & $compiler --version | Select-Object -First 1
@{
  version = '1.10.0'
  modules = @('default')
  external_plugins = @()
  compiler = $compilerDescription
  boost_headers = $boostConfig
  sources = $pins
  sha256 = (Get-FileHash -LiteralPath (Join-Path $work 'rime.dll') -Algorithm SHA256).Hash.ToLowerInvariant()
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $manifest -Encoding utf8
