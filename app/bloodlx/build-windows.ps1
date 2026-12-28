# Builds out\BloodLX.exe on Windows x64. Needs Blood 0.0.25, LLVM (clang, lld-link) and Visual Studio Build Tools with the Windows SDK.
$ErrorActionPreference = 'Stop'
Set-Location (Join-Path $PSScriptRoot '..\..')
New-Item -ItemType Directory -Force out | Out-Null
blood build --release bloodlx.main -o out\BloodLX.exe
if ($LASTEXITCODE -ne 0) { throw "blood build failed ($LASTEXITCODE)" }
