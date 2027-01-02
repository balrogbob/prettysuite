#requires -Version 5.1
# Run prettysuite's shared headless tests (fixtures use Python 3 stdlib only).
param([Parameter(ValueFromRemainingArguments = $true)][string[]]$Tests)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$runner = Join-Path $repo 'tests\run_all.py'
$python = $env:PRETTY_TEST_PYTHON
if (-not $python) {
    foreach ($name in @('python3', 'python')) {
        $cmd = Get-Command $name -ErrorAction SilentlyContinue
        if ($cmd) { $python = $cmd.Source; break }
    }
}
if (-not $python) { throw 'Python 3 is required only for the test runner (no shipped app depends on it).' }
& $python $runner @Tests
exit $LASTEXITCODE
