@echo off
rem Drag one or more .html files onto this file: each one becomes <Name>.swf/.xml/.lua/.png next to the HTML.
rem To also install into a CRYENGINE project, write the .cryproject path on the first line of HtmlToSwf_Project.txt
rem (next to this file) or set the HTMLTOSWF_PROJECT environment variable.
setlocal
set "EXE=%~dp0Bin\HtmlToSwf.exe"
if not exist "%EXE%" (echo HtmlToSwf.exe not found. Run Build.bat first. & pause & exit /b 2)
if exist "%~dp0HtmlToSwf_Project.txt" set /p HTMLTOSWF_PROJECT=<"%~dp0HtmlToSwf_Project.txt"
if "%~1"=="" (echo Drag .html files onto this .bat. & pause & exit /b 2)
set "FAILED=0"
:next
if "%~1"=="" goto done
echo.
echo === %~nx1
"%EXE%" convert "%~1"
if errorlevel 1 set "FAILED=1"
shift
goto next
:done
echo.
if "%FAILED%"=="1" (echo Some files failed. & pause & exit /b 1)
echo Done.
timeout /t 5
