<#
.SYNOPSIS
  Installs nbase (nbased.exe, nbase-cli.exe, nbase-mcp.exe, libnbase.dll) for the current Windows user.
.PARAMETER InstallDir
  Target installation directory. Defaults to %LOCALAPPDATA%\nbase.
#>
param(
  [string]$InstallDir = (Join-Path $env:LOCALAPPDATA "nbase")
)

$ErrorActionPreference = "Stop"
$SourceDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$BinSrc = Join-Path $SourceDir "bin"

if (-not (Test-Path (Join-Path $BinSrc "nbased.exe"))) {
  throw "Could not find bin\nbased.exe next to install.ps1. Extract the entire ZIP archive first."
}

New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null
foreach ($sub in @("bin", "include", "lib", "share")) {
  $src = Join-Path $SourceDir $sub
  if (Test-Path $src) {
    $dst = Join-Path $InstallDir $sub
    if (Test-Path $dst) {
      Remove-Item -Recurse -Force $dst
    }
    Copy-Item -Recurse -Force $src $dst
  }
}

$BinDst = Join-Path $InstallDir "bin"
$UserPath = [Environment]::GetEnvironmentVariable("Path", "User")
$Parts = @()
if ($UserPath) {
  $Parts = $UserPath -split ";" | Where-Object { $_ -ne "" }
}
if ($Parts -notcontains $BinDst) {
  $NewPath = (($Parts + $BinDst) -join ";")
  [Environment]::SetEnvironmentVariable("Path", $NewPath, "User")
  Write-Host "Added $BinDst to user PATH. Open a new terminal to use nbased and nbase-cli."
} else {
  Write-Host "$BinDst is already in user PATH."
}

Write-Host ""
Write-Host "nbase installed successfully to $InstallDir"

$DataDir = Join-Path $env:LOCALAPPDATA "nbase\data"
$StudioDir = Join-Path $InstallDir "share\nbase\studio"
$ExePath = Join-Path $BinDst "nbased.exe"
$Args = "--host 127.0.0.1 --port 1307 --data-dir `"$DataDir`" --studio-dir `"$StudioDir`""
New-Item -ItemType Directory -Force -Path $DataDir | Out-Null

Set-ItemProperty -Path "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run" -Name "nbase" -Value "`"$ExePath`" $Args"
Start-Process -FilePath $ExePath -ArgumentList $Args -WindowStyle Minimized

Write-Host "nbase service auto-start enabled (HKCU Run) and started at http://127.0.0.1:1307"
Write-Host "Studio UI: http://127.0.0.1:1307"

$McpExe = Join-Path $BinDst "nbase-mcp.exe"
$McpJsonPath = Join-Path $InstallDir "mcp.json"
if ((Test-Path $McpExe) -and (-not (Test-Path $McpJsonPath))) {
  $McpExeEsc = $McpExe.Replace("\", "\\")
  $McpJson = @"
{
  "mcpServers": {
    "nbase": {
      "command": "$McpExeEsc",
      "args": ["--url", "http://127.0.0.1:1307"]
    }
  }
}
"@
  Set-Content -Path $McpJsonPath -Value $McpJson -Encoding UTF8
  Write-Host "MCP config generated: $McpJsonPath"
}

Write-Host "Verify with: nbase-cli version && nbase-mcp --version"
