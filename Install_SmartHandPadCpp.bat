@echo off
chcp 65001 >nul
setlocal EnableExtensions

echo ==================================================
echo   智慧手寫板 C++17 原生版 安裝工具
echo ==================================================
echo.

set "SRC_DIR=%~dp0"
if "%SRC_DIR:~-1%"=="\" set "SRC_DIR=%SRC_DIR:~0,-1%"
set "DEST_DIR=%LocalAppData%\SmartHandPadCpp"

if not exist "%SRC_DIR%\SmartHandPadCpp.exe" goto :missing_exe

echo [1/5] 關閉執行中的手寫板程式...
taskkill /f /im SmartHandPad.exe >nul 2>&1
taskkill /f /im SmartHandPadCpp.exe >nul 2>&1

echo [2/5] 安裝程式至 "%DEST_DIR%"（免系統管理員權限）...
if not exist "%DEST_DIR%" mkdir "%DEST_DIR%"
copy /y "%SRC_DIR%\SmartHandPadCpp.exe" "%DEST_DIR%\SmartHandPadCpp.exe" >nul
if errorlevel 1 goto :copy_fail
if exist "%SRC_DIR%\phrases_zh_tw.txt" copy /y "%SRC_DIR%\phrases_zh_tw.txt" "%DEST_DIR%\phrases_zh_tw.txt" >nul
if exist "%SRC_DIR%\Uninstall_SmartHandPadCpp.bat" copy /y "%SRC_DIR%\Uninstall_SmartHandPadCpp.bat" "%DEST_DIR%\Uninstall_SmartHandPadCpp.bat" >nul

echo [3/5] 檢查 Windows 繁體中文手寫辨識器...
"%DEST_DIR%\SmartHandPadCpp.exe" --check-zhtw
if %errorlevel%==0 (
    echo [完成] 系統已安裝 Microsoft 中文^(繁體^)手寫辨識器。
    goto :after_zhtw
)

echo [提示] 系統尚未安裝 Microsoft 中文^(繁體^)手寫辨識器。
echo 是否立即透過系統管理員權限從 Windows 官方下載並安裝？ (Y/N)
choice /c YN /n
if errorlevel 2 (
    echo [略過] 稍後亦可從右下角圖示右鍵「辨識語言 - 安裝繁體中文手寫辨識器」自動安裝。
    goto :after_zhtw
)

echo 正在申請系統管理員權限並安裝 Language.Handwriting~~~zh-TW~0.0.1.0...
powershell -NoProfile -ExecutionPolicy Bypass -Command "Start-Process powershell -Verb RunAs -Wait -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-Command','dism /Online /Add-Capability /CapabilityName:Language.Basic~~~zh-TW~0.0.1.0; dism /Online /Add-Capability /CapabilityName:Language.Handwriting~~~zh-TW~0.0.1.0; exit $LASTEXITCODE'"
"%DEST_DIR%\SmartHandPadCpp.exe" --check-zhtw
if %errorlevel%==0 (
    echo [完成] Microsoft 中文^(繁體^)手寫辨識器安裝成功！
) else (
    echo [警告] 自動安裝未完成，請確認網路連線或至 Windows「設定 - 時間與語言 - 語言與地區 - 中文^(繁體^) - 手寫」安裝。
)

:after_zhtw
echo [4/5] 建立桌面與開始功能表捷徑...
powershell -NoProfile -ExecutionPolicy Bypass -Command "$name = -join ([char]0x667A,[char]0x6167,[char]0x624B,[char]0x5BEB,[char]0x677F,'_C++'); $ws = New-Object -ComObject WScript.Shell; $exe = Join-Path $env:DEST_DIR 'SmartHandPadCpp.exe'; $dirs = @([Environment]::GetFolderPath('Desktop'), [Environment]::GetFolderPath('Programs')); foreach ($d in $dirs) { if ($d -and (Test-Path -LiteralPath $d)) { $s = $ws.CreateShortcut((Join-Path $d ($name + '.lnk'))); $s.TargetPath = $exe; $s.WorkingDirectory = $env:DEST_DIR; $s.IconLocation = $exe + ',0'; $s.Save() } }"

echo [5/5] 是否設定「開機自動啟動」常駐在右下角系統匣？ (Y/N)
choice /c YN /n
if errorlevel 2 goto :skip_autostart
reg add "HKCU\SOFTWARE\Microsoft\Windows\CurrentVersion\Run" /v "SmartHandPadCpp" /t REG_SZ /d "\"%DEST_DIR%\SmartHandPadCpp.exe\" --minimized" /f >nul
echo 已設定開機自動常駐右下角。
goto :skip_autostart

:missing_exe
echo [錯誤] 找不到 "%SRC_DIR%\SmartHandPadCpp.exe"。
pause
exit /b 1

:copy_fail
echo [錯誤] 複製 SmartHandPadCpp.exe 失敗。
pause
exit /b 1

:skip_autostart
echo.
echo ==================================================
echo   安裝完成！即將在右下角系統匣啟動智慧手寫板 C++ 版...
echo   - 僅在偵測到「可輸入文字的游標」時才會下筆彈出
echo   - 寫好的字直接出現在游標旁，可用 1~9 或 ↑↓←→ 鍵選取其他待選字
echo   - 面板同時提供「相關字詞」一鍵聯想接續輸入
echo   - 移除請執行："%DEST_DIR%\Uninstall_SmartHandPadCpp.bat"
echo ==================================================
start "" "%DEST_DIR%\SmartHandPadCpp.exe"
echo.
pause
exit /b 0
