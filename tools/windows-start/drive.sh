#!/bin/bash
# drive.sh BloodLX.exe SETTINGS PICTURES STEPS: runs drive.ps1 from WSL, its paths given as WSL has them. They have to lie on a Windows disk.
set -e
exe=$(wslpath -w "$1") app=$(wslpath -w "$2") out=$(wslpath -w "$(dirname "$3")")\\$(basename "$3")
# PowerShell 5.1 takes a script without a byte order mark for the code page of the computer.
here=$(dirname "$3")/drive-$$.ps1
trap 'rm -f "$here"' EXIT
iconv -f utf8 -t utf16 "$(dirname "$0")/drive.ps1" > "$here"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$(wslpath -w "$here")" -Exe "$exe" -App "$app" -Out "$out" -Steps "$4" < /dev/null | tr -d '\r'
