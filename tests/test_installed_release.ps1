# SPDX-License-Identifier: BSD-3-Clause
# Verify the packaged installer workers and TSF registration on a disposable runner.
param(
  [Parameter(Mandatory)][string]$Installer,
  [Parameter(Mandatory)][string]$Report,
  [switch]$Upgrade
)
$ErrorActionPreference = 'Stop'
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted') {
  throw 'This system installation test must run on a disposable GitHub-hosted Windows runner.'
}
$principal = [Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
if (!$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
  throw 'The machine phase requires an already elevated test runner.'
}

$uninstallKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\YANVY-dev'
$machine = Join-Path $env:ProgramFiles 'YANVY'
if (Test-Path -LiteralPath $machine) { throw 'Expected a clean runner without YANVY files' }
if (Test-Path -LiteralPath $uninstallKey) { throw 'Expected a clean runner without a YANVY registration' }

$installerFile = Get-Item -LiteralPath $Installer
$version = $installerFile.VersionInfo.FileVersion
if ($version -notmatch '^\d+\.\d+\.\d+$') { throw 'The release test expects an installer with a stable version' }
$reportPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Report)
if (Test-Path -LiteralPath $reportPath) { throw 'The report must use a new path' }

$work = Join-Path $env:RUNNER_TEMP ("yanvy-installed-" + [guid]::NewGuid().ToString('N'))
$writable = Join-Path $work 'user'
New-Item -ItemType Directory -Path $work,$writable | Out-Null
$setup = Join-Path $work 'setup.exe'
Copy-Item -LiteralPath $installerFile.FullName -Destination $setup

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
    [int[]]$Allowed = @(0), [pscredential]$User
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

function Test-Installed([string]$Prefix, [string]$ExpectedVersion, [string]$DataRoot, [pscredential]$User) {
  $runtime = Join-Path $machine $ExpectedVersion
  $registration = Get-ItemProperty -LiteralPath $uninstallKey
  if ($registration.DisplayVersion -ne $ExpectedVersion -or $registration.InstallLocation -ne $runtime) {
    throw "$Prefix registered the wrong runtime"
  }
  $dataLine = 'data_root=' + $DataRoot
  if ($dataLine -notin @(Get-Content -LiteralPath (Join-Path $runtime 'installation.ini'))) {
    throw "$Prefix did not preserve the selected dictionary directory"
  }
  $installedSetup = Join-Path $runtime 'YANVY-Setup.exe'
  Invoke-Checked -Name "$Prefix-x64-com" -File $installedSetup -Arguments @('--com-smoke')
  $dll32 = '"' + (Join-Path $runtime 'YANVY-TSF-x86.dll') + '"'
  Invoke-Checked -Name "$Prefix-x86-com" -File (Join-Path $runtime 'YANVY-Check-x86.exe') -Arguments @($dll32)
  Invoke-Checked -Name "$Prefix-enable-user" -File $installedSetup -Arguments @('--enable-user') -User $User
  $status = Join-Path $writable "$Prefix-profile.txt"
  Invoke-Checked -Name "$Prefix-profile" -File $powershell -User $User -Arguments @(
    '-NoProfile','-NonInteractive','-File',('"' + $profileProbe + '"'),('"' + $installedSetup + '"'),('"' + $status + '"'))
  $lines = @(Get-Content -LiteralPath $status)
  if ('profile_registered=true' -notin $lines -or 'profile_enabled=true' -notin $lines) {
    $lines | Write-Host
    throw "$Prefix registered TSF profile is unavailable to the fixture user"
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
  $powershell = Join-Path $env:SystemRoot 'System32/WindowsPowerShell/v1.0/powershell.exe'
  $languageSetup = Join-Path $work 'set-language.ps1'
  @'
$ErrorActionPreference = 'Stop'
$languages = New-WinUserLanguageList -Language 'zh-CN'
$languages.Add('en-US')
Set-WinUserLanguageList -LanguageList $languages -Force
if ('zh-CN' -notin (Get-WinUserLanguageList).LanguageTag) { exit 1 }
'@ | Set-Content -LiteralPath $languageSetup -Encoding utf8BOM
  Invoke-Checked -Name 'fixture-user-language' -File $powershell -User $credential -Arguments @(
    '-NoProfile','-NonInteractive','-File',('"' + $languageSetup + '"'))

  $profileProbe = Join-Path $work 'read-profile.ps1'
  @'
param([string]$Setup, [string]$Status)
$ErrorActionPreference = 'Stop'
& $Setup --status | Set-Content -LiteralPath $Status -Encoding UTF8
exit $LASTEXITCODE
'@ | Set-Content -LiteralPath $profileProbe -Encoding utf8BOM

  if ($Upgrade) {
    $oldSetup = Join-Path $work 'setup-0.1.6.exe'
    Invoke-WebRequest -Uri 'https://github.com/fengyuan0601-prog/yanvy-ime/releases/download/v0.1.6/YANVY-0.1.6-windows-x64-setup.exe' -OutFile $oldSetup
    if ((Get-FileHash -LiteralPath $oldSetup).Hash -ne 'ad443461d702ffa066ed35ce39ff2925304b819524b4e13aa3a19fbbb3b01df1') {
      throw 'Prior installer does not match the published digest'
    }
    $previousData = Join-Path $writable 'old dictionary\0.1.6'
    $oldArgument = '"' + $previousData + '"'
    Invoke-Checked -Name 'old-prepare' -File $oldSetup -Arguments @('--worker-prepare-data',$oldArgument) -User $credential
    Invoke-Checked -Name 'old-install' -File $oldSetup -Arguments @('--worker-install',$oldArgument,'1')
    Test-Installed 'old' '0.1.6' $previousData $credential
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
  if ($Upgrade -and (!(Test-Path -LiteralPath $marker) -or (Test-Path -LiteralPath (Join-Path $machine '0.1.6\YANVY-TSF.dll')))) {
    throw 'Upgrade did not retire the unlocked old runtime or preserve the unrelated file'
  }

  $moved = Join-Path $writable "更换 位置\$version"
  $movedArgument = '"' + $moved + '"'
  Invoke-Checked -Name 'relocated-prepare' -File $setup -Arguments @('--worker-prepare-data',$movedArgument) -User $credential
  Invoke-Checked -Name 'same-version-repair' -File $setup -Arguments @('--worker-install',$movedArgument,'2')
  Test-Installed 'repair' $version $moved $credential
  Invoke-Checked -Name 'clean-unused-data' -File $setup -Arguments @('--worker-cleanup-data',$quoted) -User $credential
  if (Test-Path -LiteralPath $chosen) { throw 'Unused prepared data remains after cleanup' }
  $runtime = Join-Path $machine $version
  Invoke-Checked -Name 'disable-user' -File (Join-Path $runtime 'YANVY-Setup.exe') -Arguments @('--disable-user') -User $credential
  Invoke-Checked -Name 'uninstall' -File (Join-Path $runtime 'Uninstall.exe') -Arguments @('--worker-uninstall',('"' + $runtime + '"')) -Allowed @(0,3010)
  if ((Test-Path -LiteralPath $uninstallKey) -or (Test-Path -LiteralPath (Join-Path $runtime 'YANVY-TSF.dll'))) {
    throw 'Machine registration or the input component remains after uninstall'
  }
  Invoke-Checked -Name 'clean-owned-data' -File $setup -Arguments @('--worker-cleanup-data',$movedArgument) -User $credential
  if (Test-Path -LiteralPath $moved) { throw 'Owned data remains after uninstall cleanup' }

  $commit = (git rev-parse HEAD).Trim()
  if ($LASTEXITCODE -ne 0) { throw 'Cannot record source commit' }
  [ordered]@{
    version = $version
    commit = $commit
    scenario = $(if ($Upgrade) { 'upgrade-from-0.1.6' } else { 'fresh' })
    windows = (Get-CimInstance Win32_OperatingSystem).Caption
    build = (Get-CimInstance Win32_OperatingSystem).BuildNumber
    installer_sha256 = (Get-FileHash -LiteralPath $setup).Hash.ToLowerInvariant()
    steps = $steps
  } | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $reportPath -Encoding utf8
} finally {
  $env:TEMP = $oldTemp
  $env:TMP = $oldTmp
  Remove-LocalUser -SID $account.SID
}
