@echo off
chcp 65001 >nul
setlocal EnableExtensions

cd /d "%~dp0"

set "ACTION=run"
set "PAUSE_ON_ERR=1"
if /I "%~1"=="build" (
    set "ACTION=build"
    set "PAUSE_ON_ERR=0"
) else if /I "%~1"=="-Build" (
    set "ACTION=build"
    set "PAUSE_ON_ERR=0"
) else if /I "%~1"=="test" (
    set "ACTION=test"
    set "PAUSE_ON_ERR=0"
) else if /I "%~1"=="-Test" (
    set "ACTION=test"
    set "PAUSE_ON_ERR=0"
) else if /I "%~1"=="run" (
    set "ACTION=run"
    set "PAUSE_ON_ERR=0"
) else if /I "%~1"=="-Run" (
    set "ACTION=run"
    set "PAUSE_ON_ERR=0"
) else if not "%~1"=="" (
    echo 用法：
    echo   build.bat        双击或无参数：编译并启动 FocusGuardLite.exe
    echo   build.bat build  仅编译生成 build\FocusGuardLite.exe
    echo   build.bat test   编译并运行 38 项内置 --self-test 自检
    echo   build.bat run    编译并启动 FocusGuardLite.exe
    exit /b 1
)

where g++ >nul 2>nul
if errorlevel 1 (
    if exist "C:\msys64\ucrt64\bin\g++.exe" (
        set "PATH=C:\msys64\ucrt64\bin;%PATH%"
    )
)

where g++ >nul 2>nul
if errorlevel 1 (
    echo [错误] 未检测到 g++ 编译器。
    echo 请先安装 MSYS2 UCRT64（https://www.msys2.org/），并在 MSYS2 UCRT64 终端执行：
    echo   pacman -S --needed mingw-w64-ucrt-x86_64-gcc
    echo 并将 C:\msys64\ucrt64\bin 添加到系统 PATH 环境变量。
    goto :fail
)

where windres >nul 2>nul
if errorlevel 1 (
    echo [错误] 未检测到 windres 资源编译器，请确认 MSYS2 UCRT64 GCC 工具链安装完整。
    goto :fail
)

set "PS_ARGS="
if /I "%ACTION%"=="test" set "PS_ARGS=-Test"
if /I "%ACTION%"=="run"  set "PS_ARGS=-Run"

powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0build.ps1" %PS_ARGS%
if errorlevel 1 goto :fail

exit /b 0

:fail
echo.
echo [失败] 编译或自检未通过（退出码 %errorlevel%）。
if "%PAUSE_ON_ERR%"=="1" pause
exit /b 1
