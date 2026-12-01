@echo off
rem StrFind launcher. Keep this file PURE ASCII: cmd.exe parses .bat files with the
rem system OEM codepage (GBK/936 on zh-CN Windows), so non-ASCII bytes here get read
rem as garbage commands (e.g. "'?' is not recognized as an internal or external command").
rem The program UI is Chinese; only this launcher must stay ASCII.
setlocal EnableExtensions
cd /d "%~dp0"

set "PYCMD="
set "REASON="
for %%C in ("py -3" "python" "python3") do (
    if not defined PYCMD call :probe "%%~C"
)

if defined PYCMD goto :run

echo [StrFind] No usable Python interpreter found.
if defined REASON echo            %REASON%
echo            StrFind needs Python 3.10+ that includes the "tcl/tk" component.
echo            Download: https://www.python.org/downloads/
echo            Console mode instead of GUI:  python -m strfind --cli --root . --query TODO
goto :fail

:run
%PYCMD% -m strfind %*
if errorlevel 1 (
    echo.
    echo [StrFind] exited with an error. Reproduce it in the console for details:
    echo     %PYCMD% -m strfind --cli --root . --query TODO
    pause
)
endlocal
exit /b 0

rem ---- validate one interpreter candidate ----
:probe
set "CAND=%~1"
%CAND% --version >nul 2>nul || goto :eof
%CAND% -c "import sys; sys.exit(0 if sys.version_info>=(3,10) else 1)" >nul 2>nul
if errorlevel 1 (
    set "REASON=%CAND% is older than 3.10"
    goto :eof
)
%CAND% -c "import tkinter" >nul 2>nul
if errorlevel 1 (
    set "REASON=%CAND% has no tkinter - reinstall Python and tick 'tcl/tk and IDLE'"
    goto :eof
)
%CAND% -c "import strfind" >nul 2>nul
if errorlevel 1 (
    set "REASON=cannot import the strfind package from %CD%"
    goto :eof
)
set "PYCMD=%CAND%"
goto :eof

:fail
echo.
pause
endlocal
exit /b 1
