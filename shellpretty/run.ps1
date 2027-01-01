param([ValidateSet('linux','windows')][string]$Target='windows',[Parameter(ValueFromRemainingArguments=$true)][string[]]$Rest)
$root=$PSScriptRoot; if($Target -eq 'windows'){ & (Join-Path $root 'shellpretty.exe') @Rest } else { $wsl=(& wsl.exe wslpath -a -u $root).Trim(); & wsl.exe -d Ubuntu -- bash -c "cd '$wsl' && exec ./shellpretty $($Rest -join ' ')" }
