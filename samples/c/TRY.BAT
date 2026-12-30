@echo off
rem TRY NAME : edit NAME.C, compile it and run it
if "%1"=="" goto usage
EDIT %1.C
cls
call CC %1
if not exist %1.EXE goto end
echo.
%1
goto end
:usage
call CC
:end
