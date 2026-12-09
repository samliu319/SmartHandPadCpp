@echo off
chcp 65001 >nul
setlocal EnableExtensions

echo ==================================================
echo   智慧手寫板 C++17 原生版 解除安裝工具
echo ==================================================
echo.

set "DEST_DIR=%LocalAppData%\SmartHandPadCpp"
set "SCRIPT_DIR=%~dp0"
if "%SCRIPT_DIR:~-1%"=="\" set "SCRIPT_DIR=%SCRIPT_DIR:~0,-1%"

echo [1/4] 關閉執行中的智慧手寫板...
taskkill /f /im SmartHandPadCpp.exe >nul 2>&1

echo [2/4] 移除開機自動啟動項目...
reg delete "HKCU\SOFTWARE\Microsoft\Windows\CurrentVersion\Run" /v "SmartHandPadCpp" /f >nul 2>&1

echo [3/4] 移除桌面與開始功能表捷徑...
powershell -NoProfile -ExecutionPolicy Bypass -Command "$name = -join ([char]0x667A,[char]0x6167,[char]0x624B,[char]0x5BEB,[char]0x677F,'_C++'); $dirs = @([Environment]::GetFolderPath('Desktop'), [Environment]::GetFolderPath('Programs')); foreach ($d in $dirs) { if ($d) { $lnk = Join-Path $d ($name + '.lnk'); if (Test-Path -LiteralPath $lnk) { Remove-Item -LiteralPath $lnk -Force } } }"

echo [4/4] 移除程式資料夾 "%DEST_DIR%"...
if not exist "%DEST_DIR%" goto :not_found
if /i not "%SCRIPT_DIR%"=="%DEST_DIR%" goto :remove_direct

:remove_self
echo.
echo 解除安裝即將完成，按任意鍵後將自動清除 "%DEST_DIR%"。
pause
cd /d "%TEMP%"
start "" /b powershell -NoProfile -WindowStyle Hidden -Command "Start-Sleep -Seconds 2; Remove-Item -LiteralPath $env:DEST_DIR -Recurse -Force -ErrorAction SilentlyContinue"
exit /b 0

:remove_direct
rd /s /q "%DEST_DIR%"
echo.
echo 解除安裝完成。
pause
exit /b 0

:not_found
echo 目錄不存在，無需刪除。
echo.
echo 解除安裝完成。
pause
exit /b 0
