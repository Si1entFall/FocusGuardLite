# FocusGuard Lite 一键构建脚本（MSYS2 UCRT64 g++ C++20，单 EXE 静态链接，third_party 单独隔离）
# 用法：
#   .\build.ps1          编译并统计 src/ 纯 C++ 源码行数
#   .\build.ps1 -Test    编译并运行内置 --self-test 自检
#   .\build.ps1 -Run     编译并启动 FocusGuardLite.exe
param(
    [switch]$Test,
    [switch]$Run
)

$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

if (-not (Test-Path "build")) {
    New-Item -ItemType Directory -Path "build" | Out-Null
}

Write-Host "[1/3] 编译 Windows 清单与版本资源 (src/app.rc)..." -ForegroundColor Cyan
& windres -i "src/app.rc" -o "build/app_res.o" -O coff --include-dir="src"
if ($LASTEXITCODE -ne 0) { throw "windres 编译资源失败！" }

$sources = Get-ChildItem -Path "src" -Filter "*.cpp" -Recurse | Sort-Object FullName | ForEach-Object { $_.FullName }
Write-Host "[2/3] 编译 C++20 源码（共 $($sources.Count) 个 .cpp 文件）：" -ForegroundColor Cyan
$sources | ForEach-Object { Write-Host "  - $(Resolve-Path -Relative $_)" }

$linkLibs = @(
    "-static",
    "-ladvapi32",
    "-luser32",
    "-lgdi32",
    "-lshell32",
    "-lole32",
    "-loleaut32",
    "-ldwmapi",
    "-luuid"
)

& g++ -std=c++20 -O2 -Wall -Wextra -Wshadow -Wunused -Wredundant-decls -Wduplicated-cond -Wduplicated-branches -Werror -ffunction-sections -fdata-sections -municode -mwindows -Isrc -isystem third_party @sources "build/app_res.o" @linkLibs "-Wl,--gc-sections" -s -o "build/FocusGuardLite.exe"
if ($LASTEXITCODE -ne 0) { throw "g++ 编译链接失败！" }

$cppFiles = Get-ChildItem -Path "src" -Include "*.h","*.cpp" -Recurse
$totalLines = 0
$nonEmptyLines = 0
foreach ($f in $cppFiles) {
    $lines = Get-Content -Path $f.FullName
    $totalLines += $lines.Count
    $nonEmptyLines += ($lines | Where-Object { $_.Trim().Length -gt 0 }).Count
}

Write-Host "`n[3/3] 编译成功：build\FocusGuardLite.exe" -ForegroundColor Green
Write-Host "  纯 C++ 源码（src/）：$($cppFiles.Count) 个文件，物理总行 $totalLines 行（非空行 $nonEmptyLines 行）" -ForegroundColor Green

if ($Test) {
    Write-Host "`n运行 FocusGuardLite.exe --self-test ...`n" -ForegroundColor Yellow
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = (Resolve-Path ".\build\FocusGuardLite.exe").Path
    $psi.Arguments = "--self-test"
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
    $proc = [System.Diagnostics.Process]::Start($psi)
    $out = $proc.StandardOutput.ReadToEnd()
    $proc.WaitForExit()
    Write-Host $out
    if ($proc.ExitCode -ne 0) { throw "自检未通过（退出码 $($proc.ExitCode)）！" }
}

if ($Run) {
    Start-Process -FilePath ".\build\FocusGuardLite.exe"
}
