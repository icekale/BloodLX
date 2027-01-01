# Builds out\BloodLX.exe on Windows x64. Needs Blood 0.0.30, LLVM (clang, lld-link) and Visual Studio Build Tools with the Windows SDK.
$ErrorActionPreference = 'Stop'
Set-Location (Join-Path $PSScriptRoot '..\..')
New-Item -ItemType Directory -Force out | Out-Null
blood build --release bloodlx.main -o out\BloodLX.exe
if ($LASTEXITCODE -ne 0) { throw "blood build failed ($LASTEXITCODE)" }
# Copy only BloodLX's own .mjs scripts and README, never `security/` or official .js/.html assets.
$signerDest = 'out\qishui-signer'
New-Item -ItemType Directory -Force $signerDest | Out-Null
Get-ChildItem tools\qishui-signer -Filter *.mjs -File | Copy-Item -Destination $signerDest -Force
Copy-Item tools\qishui-signer\README.md $signerDest -Force
if (Test-Path (Join-Path $signerDest 'security')) { throw 'refusing to package qishui-signer/security' }
# A fresh Windows has no VCRUNTIME140.dll, and the app would not open there (see `libvcruntime` in package.blood).
if ([Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes((Resolve-Path out\BloodLX.exe).Path)) -match 'VCRUNTIME\d') { throw 'BloodLX.exe needs the VC++ runtime' }

# The icon goes in after the link: a Blood package cannot pass a .res file to the linker. An .ico file is a table of contents and its
# images; each image becomes a resource of type 3 (RT_ICON), and the table one of type 14 (RT_GROUP_ICON), id 1, which names them by id.
$k = Add-Type -PassThru -Name Resources -Namespace BloodLX -MemberDefinition @'
[DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] public static extern IntPtr BeginUpdateResource(string file, bool delete);
[DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] public static extern bool UpdateResource(IntPtr h, IntPtr type, IntPtr name, ushort lang, byte[] data, int size);
[DllImport("kernel32", SetLastError = true)] public static extern bool EndUpdateResource(IntPtr h, bool discard);
'@
$ico = [IO.File]::ReadAllBytes((Join-Path $PSScriptRoot 'icon\logo.ico'))
$h = $k::BeginUpdateResource((Resolve-Path out\BloodLX.exe).Path, $false)
$ok = $h -ne [IntPtr]::Zero
[byte[]]$group = $ico[0..5]
for ($i = 1; $i -le [BitConverter]::ToUInt16($ico, 4); $i++) {
    $entry = 16 * $i - 10
    $size = [BitConverter]::ToInt32($ico, $entry + 8)
    $at = [BitConverter]::ToInt32($ico, $entry + 12)
    [byte[]]$image = $ico[$at..($at + $size - 1)]
    $ok = $ok -and $k::UpdateResource($h, [IntPtr]3, [IntPtr]$i, 0, $image, $size)
    $group += $ico[$entry..($entry + 11)] + [BitConverter]::GetBytes([uint16]$i)
}
$ok = $ok -and $k::UpdateResource($h, [IntPtr]14, [IntPtr]1, 0, $group, $group.Length)
if (-not ($ok -and $k::EndUpdateResource($h, $false))) { throw 'the icon could not be put into BloodLX.exe' }
