# Build TimeLens Omega host C11 DLL (`build/tl_omega.dll`) and unit test binary (`build/test_omega_core.exe`) on Windows with MSVC.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $root

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = $null
if (Test-Path $vswhere) {
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
}
if (-not $vsPath) {
    throw "MSVC BuildTools not found via vswhere."
}
$vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $vcvars)) {
    throw "vcvars64.bat not found at $vcvars"
}

New-Item -ItemType Directory -Force -Path (Join-Path $root "build") | Out-Null

$sources = "src\timelens.c primitives\primitive_library.c src\tl_evidence.c src\tl_verify.c src\tl_execute.c src\tl_admission.c"
$cmd = "call `"$vcvars`" >nul && " +
       "cl /nologo /std:c11 /utf-8 /W4 /WX /Od /RTC1 /Iinclude $sources tests\test_omega_core.c /Fo:build\ /Fe:build\test_omega_core.exe && " +
       "cl /nologo /std:c11 /utf-8 /W4 /WX /O2 /LD /Iinclude $sources /Fo:build\ /Fe:build\tl_omega.dll /link /DEF:src\tl_omega.def /IMPLIB:build\tl_omega.lib"

cmd.exe /c $cmd
if ($LASTEXITCODE -ne 0) {
    throw "MSVC build failed with exit code $LASTEXITCODE"
}

Write-Host "Running build\test_omega_core.exe..."
& (Join-Path $root "build\test_omega_core.exe")
if ($LASTEXITCODE -ne 0) {
    throw "test_omega_core.exe failed"
}
$hash = (Get-FileHash (Join-Path $root "build\tl_omega.dll") -Algorithm SHA256).Hash
Write-Host "build\tl_omega.dll SHA256 = $hash"
