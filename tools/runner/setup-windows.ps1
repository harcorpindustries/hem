# Set up the Windows GPU runner for harcorpindustries/hem (docs/gpu-runner.md).
#
# Run in an elevated PowerShell on the GPU machine:
#   powershell -ExecutionPolicy Bypass -File setup-windows.ps1 -Token <registration token>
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

Write-Host "1/5 Build tools (Git, CMake, Ninja, Python, Visual Studio 2022 Build Tools with C++)"
$pkgs = @("Git.Git", "Kitware.CMake", "Ninja-build.Ninja", "Python.Python.3.12")
foreach ($p in $pkgs) {
    winget install --id $p -e --silent --accept-package-agreements --accept-source-agreements --scope machine
}
winget install --id Microsoft.VisualStudio.2022.BuildTools -e --silent `
    --accept-package-agreements --accept-source-agreements `
    --override "--quiet --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"

Write-Host "2/5 The runner user (no admin rights)"
$pwPlain = -join ((48..57) + (65..90) + (97..122) | Get-Random -Count 32 | ForEach-Object { [char]$_ })
$pw = ConvertTo-SecureString $pwPlain -AsPlainText -Force
if (Get-LocalUser -Name "hem-runner" -ErrorAction SilentlyContinue) {
    Set-LocalUser -Name "hem-runner" -Password $pw
} else {
    New-LocalUser -Name "hem-runner" -Password $pw -PasswordNeverExpires `
        -Description "GitHub Actions runner for hem (GPU tests)" | Out-Null
}
# the service needs "log on as a service"; the runner's own configuration grants it

Write-Host "3/5 The runner, checked against its SHA-256"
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

Write-Host "4/5 Permissions: only Administrators and hem-runner may change C:\hem-runner"
icacls $Root /inheritance:r /grant:r "Administrators:(OI)(CI)F" "SYSTEM:(OI)(CI)F" "hem-runner:(OI)(CI)M" | Out-Null

Write-Host "5/5 Register as a service running as hem-runner"
Push-Location $Root
if (Test-Path ".runner") { .\config.cmd remove --token $Token }
.\config.cmd --unattended --url "https://github.com/harcorpindustries/hem" --token $Token `
    --name $Name --labels "gpu-4090" --runnergroup $Group --work "_work" --replace `
    --runasservice --windowslogonaccount ".\hem-runner" --windowslogonpassword $pwPlain
Pop-Location
$pwPlain = $null

Write-Host ""
Write-Host "Done. In GitHub > Settings > Actions > Runners, $Name should show as Idle."
Write-Host "Keep the machine from sleeping while it should take jobs (Settings > System > Power)."
