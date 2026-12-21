# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$ArgsRest
)

# run.ps1 - run prettybox.exe with the given arguments. Examples:
#   .\run.ps1 --version
#   .\run.ps1 wc -l ..
#   .\run.ps1 base64 -w0 .\README.md
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$exe = Join-Path $root 'prettybox.exe'
if (-not (Test-Path -LiteralPath $exe)) {
    Write-Error "prettybox.exe is not built yet - run .\build.ps1 first (or use WSL: ./build.sh)."
    exit 1
}
& $exe @ArgsRest
exit $LASTEXITCODE
