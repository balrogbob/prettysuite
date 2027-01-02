# SPDX-License-Identifier: Apache-2.0
param([switch]$Clean,[ValidateSet('windows','linux')][string]$Target='windows',[switch]$Console,[string]$Andoc='',[string]$Sysroot='')
$ErrorActionPreference='Stop'; $root=$PSScriptRoot; $src=Join-Path $root 'src'; $search=Join-Path $root '..\searchpretty\src'; $pc=Join-Path $root '..\shared\prettycore\src'; $build=Join-Path $root 'build'
if(-not $Andoc){ foreach($n in @('PRETTY_ANDOC','ANDOC','SHELLPRETTY_ANDOC')){ $v=[Environment]::GetEnvironmentVariable($n); if($v -and (Test-Path -LiteralPath $v)){ $Andoc=$v; break } } }
if(-not $Andoc){ foreach($c in @((Join-Path $root '..\vendor\andoc\andoc.exe'),(Join-Path $root 'andoc.exe'))){ if(Test-Path -LiteralPath $c){ $Andoc=$c; break } } }
if(-not $Andoc){ $cmd=Get-Command andoc.exe -ErrorAction SilentlyContinue; if($cmd){ $Andoc=$cmd.Source } }
if(-not $Andoc -or -not (Test-Path -LiteralPath $Andoc)){ Write-Host 'error: AndoC not found (-Andoc PATH)' -ForegroundColor Red; exit 1 }
$Andoc=(Resolve-Path -LiteralPath $Andoc).Path; $ad=Split-Path -Parent $Andoc
if(-not $env:ANDOC_RESOURCE_DIR -and (Test-Path (Join-Path $ad 'include')) -and (Test-Path (Join-Path $ad 'lib'))){ $env:ANDOC_RESOURCE_DIR=$ad }
$sources=@((Join-Path $src 'shell.c'),(Join-Path $src 'exec.c'),(Join-Path $search 'search.c'),(Join-Path $pc 'pc.c'))
if($Target -eq 'windows'){
  if($Clean){ if(Test-Path $build){ Remove-Item $build -Recurse -Force }; if(Test-Path (Join-Path $root 'shellpretty.exe')){ Remove-Item (Join-Path $root 'shellpretty.exe') -Force } }
  $out=Join-Path $root 'shellpretty.exe'; $a=@('--target=x86_64-windows-posix','-O2','-std=c11','-I',$src,'-I',$search,'-I',$pc) + $sources + @('-o',$out,'-lm','-Wl,--stack,67108864')
  & $Andoc @a; if($LASTEXITCODE -ne 0){ exit 1 }; Write-Host ("[ok] {0} ({1:N0} bytes)" -f $out,(Get-Item $out).Length); exit 0
}
if(-not $Sysroot){ $shared=Join-Path $root '..\.sysroot'; if(Test-Path (Join-Path $shared 'usr\include\stdio.h')){ $Sysroot=(Resolve-Path $shared).Path } else { $Sysroot=Join-Path $root '.sysroot' } }
$libdir=Join-Path $Sysroot 'usr\lib\x86_64-linux-gnu'
if($Clean){ if(Test-Path $build){ Remove-Item $build -Recurse -Force }; if(Test-Path (Join-Path $root 'shellpretty')){ Remove-Item (Join-Path $root 'shellpretty') -Force } }
New-Item -ItemType Directory -Force -Path $build | Out-Null
$objs=@(); foreach($u in @(@{n='shell';f=(Join-Path $src 'shell.c')},@{n='exec';f=(Join-Path $src 'exec.c')},@{n='search';f=(Join-Path $search 'search.c')},@{n='pc';f=(Join-Path $pc 'pc.c')})){ $o=Join-Path $build ($u.n+'.o'); & $Andoc --target=x86_64-linux-gnu -O2 -std=c11 -I $src -I $search -I $pc "--sysroot=$Sysroot" -c $u.f -o $o; if($LASTEXITCODE -ne 0){ exit 1 }; $objs+=$o }
$out=Join-Path $root 'shellpretty'; & $Andoc --target=x86_64-linux-gnu -nostdlib -o $out (Join-Path $libdir 'crt1.o') (Join-Path $libdir 'crti.o') @objs (Join-Path $libdir 'libc.so.6') (Join-Path $libdir 'libm.so.6') (Join-Path $libdir 'crtn.o'); if($LASTEXITCODE -ne 0){ exit 1 }; Write-Host ("[ok] {0} ({1:N0} bytes)" -f $out,(Get-Item $out).Length)
