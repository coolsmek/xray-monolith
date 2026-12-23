@echo off
setlocal

REM ============================================================
REM  combine_and_compress_gamedata_to_db.bat
REM  Compresses gamedata_vk\ into compressor_output\000_modded_exes_gamedata.db0
REM  gamedata_vk = upstream gamedata + VK files; rebuild it first with
REM  dev-ref\sync_gamedata_to_monolith_vk.bat (no merging happens here).
REM ============================================================

set "ROOT=%~dp0"
set "SRC_DIR=%ROOT%gamedata_vk"
set "COMPRESSOR_DIR=%ROOT%compressor"
set "OUTPUT_DIR=%ROOT%compressor_output"
REM build_patch.ltx uses entry_point $fs_root$\gamedata\, so the stage folder must be named "gamedata"
set "STAGE_DIR=%COMPRESSOR_DIR%\gamedata"
set "OUTPUT_NAME=000_modded_exes_gamedata.db0"
set "RC=0"

echo ========================================================
echo  Gamedata Compress Tool (gamedata_vk only)
echo ========================================================
echo Source : %SRC_DIR%
echo Output : %OUTPUT_DIR%\%OUTPUT_NAME%
echo.

if not exist "%SRC_DIR%\" (
    echo [ERROR] gamedata_vk folder not found: %SRC_DIR%
    echo         Run dev-ref\sync_gamedata_to_monolith_vk.bat first.
    set "RC=1" & goto :END
)
dir /b /s /a-d "%SRC_DIR%" 2>nul | findstr . >nul || (
    echo [ERROR] gamedata_vk is empty: %SRC_DIR%
    set "RC=1" & goto :END
)
if not exist "%COMPRESSOR_DIR%\xrCompress.exe" (
    echo [ERROR] xrCompress.exe not found in: %COMPRESSOR_DIR%
    set "RC=1" & goto :END
)
if not exist "%COMPRESSOR_DIR%\build_patch.ltx" (
    echo [ERROR] build_patch.ltx not found in: %COMPRESSOR_DIR%
    set "RC=1" & goto :END
)
if not exist "%OUTPUT_DIR%" mkdir "%OUTPUT_DIR%"

echo --------------------------------------------------------
echo Step 1: Staging gamedata_vk ...
echo --------------------------------------------------------
if exist "%STAGE_DIR%" rmdir /s /q "%STAGE_DIR%"
if exist "%COMPRESSOR_DIR%\gamedata.db0" del /q "%COMPRESSOR_DIR%\gamedata.db0"
robocopy "%SRC_DIR%" "%STAGE_DIR%" /E /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 (
    echo [ERROR] Failed to stage gamedata_vk.
    set "RC=1" & goto :CLEANUP
)

echo --------------------------------------------------------
echo Step 2: Compressing to %OUTPUT_NAME% ...
echo --------------------------------------------------------
pushd "%COMPRESSOR_DIR%"
xrCompress.exe gamedata -ltx build_patch.ltx -pack -strong -1024 -db
set "XRC_RC=%ERRORLEVEL%"
popd

if not exist "%COMPRESSOR_DIR%\gamedata.db0" (
    echo [ERROR] xrCompress did not produce gamedata.db0 ^(exit code %XRC_RC%^).
    set "RC=1" & goto :CLEANUP
)
if not "%XRC_RC%"=="0" echo [WARN] xrCompress returned exit code %XRC_RC%; output was produced, verify it.

if exist "%OUTPUT_DIR%\%OUTPUT_NAME%" del /q "%OUTPUT_DIR%\%OUTPUT_NAME%"
move /Y "%COMPRESSOR_DIR%\gamedata.db0" "%OUTPUT_DIR%\%OUTPUT_NAME%" >nul
if errorlevel 1 (
    echo [ERROR] Could not move output to %OUTPUT_DIR%\%OUTPUT_NAME%
    set "RC=1" & goto :CLEANUP
)
echo [OK] Created: %OUTPUT_DIR%\%OUTPUT_NAME%

:CLEANUP
echo.
echo [INFO] Cleaning up staging folder ...
if exist "%STAGE_DIR%" rmdir /s /q "%STAGE_DIR%"

:END
echo.
if "%RC%"=="0" (echo  Done.) else (echo  FAILED.)
pause
exit /b %RC%
