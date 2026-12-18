# Check the installer's .hem file association (hem.iss, docs/hem-format.md): a silent per-user
# install into a scratch folder registers the ProgID HEM.Project for .hem with its icon and an
# Open verb that passes the file to hem.exe; a silent uninstall removes all of it again.
# Used by the release workflow on its Windows runner.
#
# usage: pwsh -File check_assoc.ps1 <hem-...-setup.exe>
param([Parameter(Mandatory = $true)][string]$Setup)
$ErrorActionPreference = "Stop"

function Fail($what) {
    Write-Host "FAIL $what"
    exit 1
}

$dir = Join-Path ([IO.Path]::GetTempPath()) ("hem-assoc-" + [Guid]::NewGuid().ToString("N"))
$p = Start-Process -FilePath $Setup -Wait -PassThru -ArgumentList @(
    "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/CURRENTUSER", "/DIR=`"$dir`"")
if ($p.ExitCode -ne 0) { Fail "the installer exited with $($p.ExitCode)" }

$classes = "HKCU:\Software\Classes"
$ext = Get-ItemProperty "$classes\.hem" -ErrorAction SilentlyContinue
if (-not $ext -or $ext.'(default)' -ne "HEM.Project") { Fail ".hem is not linked to HEM.Project" }
if ($ext.'Content Type' -ne "application/vnd.harcorp.hem") { Fail ".hem has no content type" }
$cmd = (Get-ItemProperty "$classes\HEM.Project\shell\open\command").'(default)'
$want = "`"$dir\hem.exe`" `"%1`""
if ($cmd -ne $want) { Fail "Open runs '$cmd', not '$want'" }
$icon = (Get-ItemProperty "$classes\HEM.Project\DefaultIcon").'(default)'
if (-not (Test-Path $icon)) { Fail "the document icon $icon is not installed" }
if (-not (Get-ItemProperty "$classes\.hem\OpenWithProgids" -Name "HEM.Project" -ErrorAction SilentlyContinue)) {
    Fail "HEM is not in Open With for .hem"
}
Write-Host "ok   installed: .hem -> HEM.Project, Open: $cmd, icon: $icon"

$u = Start-Process -FilePath (Join-Path $dir "unins000.exe") -Wait -PassThru -ArgumentList @(
    "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART")
if ($u.ExitCode -ne 0) { Fail "the uninstaller exited with $($u.ExitCode)" }
# the uninstaller runs on from a copy of itself: wait for it to finish
for ($i = 0; $i -lt 120 -and (Test-Path "$classes\HEM.Project"); $i++) { Start-Sleep -Seconds 1 }
if (Test-Path "$classes\HEM.Project") { Fail "the ProgID HEM.Project is still there" }
if (Test-Path "$classes\.hem") { Fail "the .hem key is still there" }
if (Test-Path "$classes\Applications\hem.exe") { Fail "Applications\hem.exe is still there" }
Write-Host "ok   uninstalled: no HEM.Project, .hem or Applications\hem.exe left"
