@echo off
rem CC NAME : compile NAME.C and link NAME.EXE
if "%1"=="" goto usage
if not exist %1.C goto none
if not "%INCLUDE%"=="" goto ready
set INCLUDE=C:\ODC\
set PATH=C:\ODC;%PATH%
:ready
if exist %1.EXE del %1.EXE
if exist %1.O del %1.O
C88 %1
if not exist %1.O goto failed
BIND %1
if exist %1.O del %1.O
goto end
:failed
echo.
if exist CTEMP1 del CTEMP1
if exist CTEMP2 del CTEMP2
goto end
:none
echo %1.C not found
goto end
:usage
echo CC NAME     compile NAME.C to NAME.EXE
echo TRY NAME    edit, compile and run NAME.C
:end
