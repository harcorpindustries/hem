# Set up the Windows GPU runner for harcorpindustries/hem (docs/gpu-runner.md).
#
# Run in an elevated PowerShell (5.1 or 7) on the GPU machine, with an organization
# registration token (docs/gpu-runner.md):
#   Set-ExecutionPolicy -Scope Process Bypass -Force
#   .\setup-windows.ps1 -Token <registration token>
#
# It installs the build tools with winget, creates a separate local user `hem-runner` with no
# admin rights, installs the GitHub Actions runner in C:\hem-runner (download checked against
# its published SHA-256) and registers it as a service running as that user, with the labels
# `gpu-4090` and the runner group `gpu-4090`. Running it again replaces the registration.
param(
    [Parameter(Mandatory = $true)][string]$Token,
    [string]$Name = "hem-4090-win",
    [string]$Group = "gpu-4090",
    [string]$Root = "C:\hem-runner"
)
$ErrorActionPreference = "Stop"

if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
        ).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw "Run this in an elevated (Administrator) PowerShell."
}

Write-Host "1/6 Build tools (Git, CMake, Ninja, Python, Inno Setup, 7-Zip, PowerShell 7, Visual Studio 2026 Build Tools with C++)"
# Inno Setup: release.yml builds the installer with it; 7-Zip: the ccache action unpacks with it
# (CI_RUNNERS=self, docs/self-hosted-ci.md)
$pkgs = @("Git.Git", "Kitware.CMake", "Ninja-build.Ninja", "Python.Python.3.12", "JRSoftware.InnoSetup", "7zip.7zip", "Microsoft.PowerShell")
foreach ($p in $pkgs) {
    winget install --id $p -e --silent --accept-package-agreements --accept-source-agreements --scope machine
}
winget install --id Microsoft.VisualStudio.BuildTools -e --silent `  # 2026, as on windows-latest
    --accept-package-agreements --accept-source-agreements `
    --override "--quiet --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"

Write-Host "2/6 The runner user (no admin rights)"
$pwPlain = -join ((48..57) + (65..90) + (97..122) | Get-Random -Count 32 | ForEach-Object { [char]$_ })
# ADSI rather than Get-LocalUser: the LocalAccounts module is missing on some installations
# (and fails to load in Windows PowerShell started from PowerShell 7)
$acct = "WinNT://$env:COMPUTERNAME/hem-runner,user"
$exists = $false
try { $exists = [ADSI]::Exists($acct) } catch { $exists = $false } # throws when it is absent
if ($exists) {
    $u = [ADSI]$acct
} else {
    $u = ([ADSI]"WinNT://$env:COMPUTERNAME,computer").Create("user", "hem-runner")
}
$u.SetPassword($pwPlain)
$u.SetInfo()
$u.Put("Description", "GitHub Actions runner for hem (GPU tests)")
$u.Put("UserFlags", 0x10001) # script, password never expires
$u.SetInfo()
# the service needs "log on as a service"; the runner's own configuration grants it

Write-Host "3/6 The clock, kept in sync (the runner's sign-in tokens are time-stamped)"
Set-Service w32time -StartupType Automatic
Start-Service w32time -ErrorAction SilentlyContinue
w32tm /config /manualpeerlist:"time.windows.com,0x9" /syncfromflags:manual /update | Out-Null
w32tm /resync /force | Out-Null

Write-Host "4/6 The runner, checked against its SHA-256"
New-Item -ItemType Directory -Force -Path $Root | Out-Null
$rel = Invoke-RestMethod -Uri "https://api.github.com/repos/actions/runner/releases/latest" `
    -Headers @{ "User-Agent" = "hem-runner-setup" }
$ver = $rel.tag_name.TrimStart("v")
$zip = "actions-runner-win-x64-$ver.zip"
$asset = $rel.assets | Where-Object { $_.name -eq $zip }
if (-not $asset) { throw "No $zip in the runner release $ver." }
$m = [regex]::Match($rel.body, "<!-- BEGIN SHA win-x64 -->([0-9a-f]{64})<!-- END SHA win-x64 -->")
if (-not $m.Success) { throw "No published SHA-256 for $zip." }
$zipPath = Join-Path $Root $zip
Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $zipPath
$got = (Get-FileHash $zipPath -Algorithm SHA256).Hash.ToLower()
if ($got -ne $m.Groups[1].Value) { throw "SHA-256 mismatch for $zip ($got)." }
Expand-Archive -Path $zipPath -DestinationPath $Root -Force
Remove-Item $zipPath

Write-Host "5/6 Permissions: only Administrators and hem-runner may change C:\hem-runner"
icacls $Root /inheritance:r /grant:r "Administrators:(OI)(CI)F" "SYSTEM:(OI)(CI)F" "hem-runner:(OI)(CI)M" | Out-Null

Write-Host "6/6 Register as a service running as hem-runner"
Push-Location $Root
if (Test-Path ".runner") { .\config.cmd remove --token $Token }
.\config.cmd --unattended --url "https://github.com/harcorpindustries" --token $Token `
    --name $Name --labels "gpu-4090" --runnergroup $Group --work "_work" --replace `
    --runasservice --windowslogonaccount ".\hem-runner" --windowslogonpassword $pwPlain
Pop-Location
$pwPlain = $null

# Job PATH: Git's bash first. Without it "shell: bash" finds System32\bash.exe, the WSL
# launcher, which fails under the runner account ("no installed distributions").
$machinePath = [Environment]::GetEnvironmentVariable("Path", "Machine")
$jobPath = "C:\Program Files\Git\bin;C:\Program Files\7-Zip;$machinePath"
Set-Content -Path (Join-Path $Root ".env") -Value "PATH=$jobPath" -Encoding ascii
Get-Service "actions.runner.*" | Restart-Service

Write-Host ""
Write-Host "Done. In GitHub > Settings > Actions > Runners, $Name should show as Idle."
Write-Host "Keep the machine from sleeping while it should take jobs (Settings > System > Power)."
