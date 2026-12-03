# SPDX-License-Identifier: BSD-3-Clause
# Verify the packaged installer workers and TSF registration on a disposable runner.
param(
  [Parameter(Mandatory)][string]$Installer,
  [Parameter(Mandatory)][string]$Report,
  [switch]$Upgrade,
  [ValidateSet('0.1.6','0.2.0','0.2.1-preview','0.2.1')][string]$UpgradeVersion='0.2.0'
)
$ErrorActionPreference = 'Stop'
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted') {
  throw 'This system installation test must run on a disposable GitHub-hosted Windows runner.'
}
$principal = [Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
if (!$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
  throw 'The machine phase requires an already elevated test runner.'
}

$uninstallKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\YANVY'
$legacyUninstallKey = "$uninstallKey-dev"
$machine = Join-Path $env:ProgramFiles 'YANVY'
if (Test-Path -LiteralPath $machine) { throw 'Expected a clean runner without YANVY files' }
if ((Test-Path -LiteralPath $uninstallKey) -or (Test-Path -LiteralPath $legacyUninstallKey)) { throw 'Expected a clean runner without a YANVY registration' }

$installerFile = Get-Item -LiteralPath $Installer
$version = $installerFile.VersionInfo.FileVersion
if ($version -notmatch '^\d+\.\d+\.\d+(-rc\.\d+)?$') { throw 'The release test expects a release or release-candidate installer' }
$release = Get-Content -LiteralPath (Join-Path $PSScriptRoot '../version.json') -Raw | ConvertFrom-Json
if ($release.version -ne $version) { throw 'The installer and source release versions differ' }
$currentRuntime = Join-Path $machine "$version-build.$($release.windows_version)"
$reportPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Report)
if (Test-Path -LiteralPath $reportPath) { throw 'The report must use a new path' }

$work = Join-Path $env:RUNNER_TEMP ("yanvy-installed-" + [guid]::NewGuid().ToString('N'))
$writable = Join-Path $work 'user'
New-Item -ItemType Directory -Path $work,$writable | Out-Null
$setup = Join-Path $work 'setup.exe'
Copy-Item -LiteralPath $installerFile.FullName -Destination $setup
$ids = Get-Content -LiteralPath (Join-Path $PSScriptRoot '../platforms/windows/src/ids.hpp') -Raw
$currentId = [regex]::Match($ids, '\bkClsid\[\]\s*=\s*L"(\{[^"]+\})"').Groups[1].Value
$oldId = [regex]::Match($ids, '\bkPreviousPrivacyClsid\[\]\s*=\s*L"(\{[^"]+\})"').Groups[1].Value
if (!$currentId -or !$oldId) { throw 'Could not identify the known text services' }

function Grant-QAAccess([string]$Path, [Security.Principal.SecurityIdentifier]$Sid, [string]$Rights) {
  $acl = Get-Acl -LiteralPath $Path
  $rule = [Security.AccessControl.FileSystemAccessRule]::new(
    $Sid, $Rights, 'ContainerInherit,ObjectInherit', 'None', 'Allow')
  $acl.AddAccessRule($rule)
  Set-Acl -LiteralPath $Path -AclObject $acl
}

$steps = [ordered]@{}
function Invoke-Checked {
  param(
    [string]$Name, [string]$File, [string[]]$Arguments,
    [int[]]$Allowed = @(0), [pscredential]$User, [switch]$UseProfileEnvironment
  )
  $output = Join-Path $work "$Name.out"
  $errors = Join-Path $work "$Name.err"
  $processArguments = @{
    FilePath = $File
    ArgumentList = $Arguments
    WorkingDirectory = $work
    WindowStyle = 'Hidden'
    RedirectStandardOutput = $output
    RedirectStandardError = $errors
    PassThru = $true
  }
  if ($User) {
    $processArguments.Credential = $User
    $processArguments.LoadUserProfile = $true
    if ($UseProfileEnvironment) {
      # With alternate credentials this leaves the environment to Windows.
      # Otherwise Start-Process passes the elevated runner's profile paths.
      $processArguments.UseNewEnvironment = $true
    }
  }
  $process = Start-Process @processArguments
  if (!$process.WaitForExit(90000)) {
    $process.Kill($true)
    throw "$Name timed out"
  }
  $result = $process.ExitCode
  $steps[$Name] = $result
  if ($result -notin $Allowed) {
    Get-Content -LiteralPath $output,$errors | Write-Host
    throw "$Name returned $result"
  }
  Write-Host "$Name passed (exit $result)"
}

function Test-MachineRegistration([string]$Id, [string]$Runtime) {
  $profile = "HKLM:\SOFTWARE\Microsoft\CTF\TIP\$Id\LanguageProfile\0x00000804"
  $registered = (Test-Path -LiteralPath $profile) -and @(Get-ChildItem -LiteralPath $profile).Count -gt 0
  if ($registered -ne [bool]$Runtime) { throw 'Unexpected machine TSF profile state' }
  foreach ($view in 'Registry64','Registry32') {
    $hive = [Microsoft.Win32.RegistryKey]::OpenBaseKey('LocalMachine',$view)
    $server = $hive.OpenSubKey("SOFTWARE\Classes\CLSID\$Id\InprocServer32")
    try {
      if (!$Runtime) {
        if ($server) { throw "$view retains a removed COM server" }
      } else {
        $filename = if ($view -eq 'Registry64') { 'YANVY-TSF.dll' } else { 'YANVY-TSF-x86.dll' }
        if (!$server -or $server.GetValue('') -ne (Join-Path $Runtime $filename)) {
          throw "$view registered the wrong COM server"
        }
      }
    } finally {
      if ($server) { $server.Dispose() }
      $hive.Dispose()
    }
  }
}

function Test-Installed([string]$Prefix, [string]$ExpectedVersion, [string]$DataRoot, [pscredential]$User) {
  $runtime = if ($Prefix -eq 'old') { $previousRuntime } else { $currentRuntime }
  $key = if ($Prefix -eq 'old' -and $UpgradeVersion -in '0.1.6','0.2.0') { $legacyUninstallKey } else { $uninstallKey }
  $registration = Get-ItemProperty -LiteralPath $key
  if ($registration.DisplayVersion -ne $ExpectedVersion -or $registration.InstallLocation -ne $runtime) {
    throw "$Prefix registered the wrong runtime"
  }
  $dataLine = 'data_root=' + $DataRoot
  if ($dataLine -notin @(Get-Content -LiteralPath (Join-Path $runtime 'installation.ini'))) {
    throw "$Prefix did not preserve the selected dictionary directory"
  }
  $id = if ($ExpectedVersion -eq '0.1.6') { $oldId } else { $currentId }
  Test-MachineRegistration $id $runtime
  $installedSetup = Join-Path $runtime 'YANVY-Setup.exe'
  Invoke-Checked -Name "$Prefix-x64-com" -File $installedSetup -Arguments @('--com-smoke')
  $dll32 = '"' + (Join-Path $runtime 'YANVY-TSF-x86.dll') + '"'
  Invoke-Checked -Name "$Prefix-x86-com" -File (Join-Path $runtime 'YANVY-Check-x86.exe') -Arguments @($dll32)
  Invoke-Checked -Name "$Prefix-enable-user" -File $installedSetup -Arguments @('--enable-user') -User $User
  if ($Prefix -ne 'old') {
    Invoke-Checked -Name "$Prefix-apply-user-scheme" -File (Join-Path $runtime 'YANVY-Settings.exe') -Arguments @('--apply-schema','1') -User $User -UseProfileEnvironment
    Invoke-Checked -Name "$Prefix-verify-user" -File $installedSetup -Arguments @('--verify-user-configuration') -User $User
  }
}

$qaName = 'YanvyQA' + [guid]::NewGuid().ToString('N').Substring(0,8)
$password = ConvertTo-SecureString ('qa!0A' + [guid]::NewGuid().ToString('N')) -AsPlainText -Force
$account = New-LocalUser -Name $qaName -Password $password -Description 'Disposable YANVY release acceptance'
$credential = [pscredential]::new("$env:COMPUTERNAME\$qaName", $password)
$oldTemp = $env:TEMP
$oldTmp = $env:TMP
try {
  $usersGroup = [Security.Principal.SecurityIdentifier]::new('S-1-5-32-545')
  if ($account.SID.Value -notin @(Get-LocalGroupMember -SID $usersGroup | ForEach-Object { $_.SID.Value })) {
    Add-LocalGroupMember -SID $usersGroup -Member $account
  }
  Grant-QAAccess $work $account.SID 'ReadAndExecute'
  Grant-QAAccess $writable $account.SID 'Modify'
  $env:TEMP = $env:TMP = $writable

  if (!$Upgrade) {
    # The hosted process is elevated. The data payload must instead be
    # exercised by the disposable standard account, as in desktop setup.
    $fixtures = Join-Path $work 'source-fixtures'
    $testFolder = Join-Path $fixtures 'tests'
    $nsisFolder = Join-Path $fixtures 'platforms/windows/installer'
    New-Item -ItemType Directory -Path $testFolder,$nsisFolder | Out-Null
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'test_user_data_installer.py') -Destination $testFolder
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot '../platforms/windows/installer/user_data.nsi') -Destination $nsisFolder
    $test = Join-Path $testFolder 'test_user_data_installer.py'
    $nsis = Join-Path ${env:ProgramFiles(x86)} 'NSIS/makensis.exe'
    Invoke-Checked -Name 'data-payload-boundaries' -File (Get-Command python).Source -Arguments @(('"' + $test + '"'),'--makensis',('"' + $nsis + '"'),'--temp-dir',('"' + $writable + '"')) -User $credential
  }

  if ($Upgrade) {
    $oldSetup = Join-Path $work "setup-$UpgradeVersion.exe"
    $oldVersion = $UpgradeVersion -replace '-preview$',''
    Invoke-WebRequest -Uri "https://github.com/fengyuan0601-prog/yanvy-ime/releases/download/v$UpgradeVersion/YANVY-$oldVersion-windows-x64-setup.exe" -OutFile $oldSetup
    $digest = switch ($UpgradeVersion) {
      '0.2.1-preview' { 'dab1a95a1402544622bd424890120c8d4e53a0b4a1a9595845101e6e5c521e79' }
      '0.2.1' { 'cdca9c6fa6d003b4359cb1b899ddc82ad63575ca22346b9455defe7ef48bf1a0' }
      '0.2.0' { '07226618622f6ff07df5c7dd50ea1c67a5904a2f8f7e35db81a2d495640ace9a' }
      '0.1.6' { 'ad443461d702ffa066ed35ce39ff2925304b819524b4e13aa3a19fbbb3b01df1' }
    }
    if ((Get-FileHash -LiteralPath $oldSetup).Hash -ne $digest) {
      throw 'Prior installer does not match the published digest'
    }
    $previousRuntime = Join-Path $machine $(if ($UpgradeVersion -eq '0.2.1') { '0.2.1-build.0.2.1.7' } else { $oldVersion })
    $previousData = Join-Path $writable "old dictionary\$UpgradeVersion"
    $oldArgument = '"' + $previousData + '"'
    Invoke-Checked -Name 'old-prepare' -File $oldSetup -Arguments @('--worker-prepare-data',$oldArgument) -User $credential
    Invoke-Checked -Name 'old-install' -File $oldSetup -Arguments @('--worker-install',$oldArgument,'1')
    Test-Installed 'old' $oldVersion $previousData $credential
    $marker = Join-Path $previousData 'unrelated.txt'
    Set-Content -LiteralPath $marker -Value 'Keep this unexpected acceptance fixture.'
  }

  $chosen = Join-Path $writable "词库 位置\$version"
  $quoted = '"' + $chosen + '"'
  Invoke-Checked -Name 'prepare' -File $setup -Arguments @('--worker-prepare-data',$quoted) -User $credential
  Invoke-Checked -Name 'reuse' -File $setup -Arguments @('--worker-prepare-data',$quoted) -User $credential -Allowed @(12)
  if (Get-ChildItem -LiteralPath $chosen -Recurse -File | Where-Object Extension -in '.exe','.dll') {
    throw 'The user dictionary directory contains executable code'
  }
  Invoke-Checked -Name 'machine-install' -File $setup -Arguments @('--worker-install',$quoted,'1')
  Test-Installed 'new' $version $chosen $credential
  if ($Upgrade) {
    if ($UpgradeVersion -eq '0.1.6') { Test-MachineRegistration $oldId '' }
    if (!(Test-Path -LiteralPath $marker) -or (Test-Path -LiteralPath (Join-Path $previousRuntime 'YANVY-TSF.dll'))) {
      throw 'Upgrade did not retire the unlocked old runtime or preserve the unrelated file'
    }
  }

  $moved = Join-Path $writable "更换 位置\$version"
  $movedArgument = '"' + $moved + '"'
  Invoke-Checked -Name 'relocated-prepare' -File $setup -Arguments @('--worker-prepare-data',$movedArgument) -User $credential
  Invoke-Checked -Name 'same-version-repair' -File $setup -Arguments @('--worker-install',$movedArgument,'2')
  Test-Installed 'repair' $version $moved $credential
  Invoke-Checked -Name 'clean-unused-data' -File $setup -Arguments @('--worker-cleanup-data',$quoted) -User $credential
  if (Test-Path -LiteralPath $chosen) { throw 'Unused prepared data remains after cleanup' }
  $runtime = $currentRuntime
  Invoke-Checked -Name 'disable-user' -File (Join-Path $runtime 'YANVY-Setup.exe') -Arguments @('--disable-user') -User $credential
  Invoke-Checked -Name 'uninstall' -File (Join-Path $runtime 'Uninstall.exe') -Arguments @('--worker-uninstall',('"' + $runtime + '"')) -Allowed @(0,3010)
  Test-MachineRegistration $currentId ''
  if ((Test-Path -LiteralPath $uninstallKey) -or (Test-Path -LiteralPath (Join-Path $runtime 'YANVY-TSF.dll'))) {
    throw 'Machine registration or the input component remains after uninstall'
  }
  Invoke-Checked -Name 'clean-owned-data' -File $setup -Arguments @('--worker-cleanup-data',$movedArgument) -User $credential
  if (Test-Path -LiteralPath $moved) { throw 'Owned data remains after uninstall cleanup' }

  Invoke-Checked -Name 'reinstall-prepare' -File $setup -Arguments @('--worker-prepare-data',$movedArgument) -User $credential
  Invoke-Checked -Name 'reinstall-without-reboot' -File $setup -Arguments @('--worker-install',$movedArgument,'1')
  Test-Installed 'reinstall' $version $moved $credential
  Invoke-Checked -Name 'reinstall-disable-user' -File (Join-Path $runtime 'YANVY-Setup.exe') -Arguments @('--disable-user') -User $credential
  Invoke-Checked -Name 'reinstall-uninstall' -File (Join-Path $runtime 'Uninstall.exe') -Arguments @('--worker-uninstall',('"' + $runtime + '"')) -Allowed @(0,3010)
  Test-MachineRegistration $currentId ''
  Invoke-Checked -Name 'reinstall-clean-data' -File $setup -Arguments @('--worker-cleanup-data',$movedArgument) -User $credential

  $commit = (git rev-parse HEAD).Trim()
  if ($LASTEXITCODE -ne 0) { throw 'Cannot record source commit' }
  [ordered]@{
    version = $version
    commit = $commit
    scenario = $(if ($Upgrade) { "upgrade-from-$UpgradeVersion" } else { 'fresh' })
    windows = (Get-CimInstance Win32_OperatingSystem).Caption
    build = (Get-CimInstance Win32_OperatingSystem).BuildNumber
    installer_sha256 = (Get-FileHash -LiteralPath $setup).Hash.ToLowerInvariant()
    machine_tsf_and_com_registration = 'verified installed and removed'
    desktop_uac_and_keyboard_selection = 'not exercised in this worker test'
    steps = $steps
  } | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $reportPath -Encoding utf8
} finally {
  $env:TEMP = $oldTemp
  $env:TMP = $oldTmp
  Remove-LocalUser -SID $account.SID
}
