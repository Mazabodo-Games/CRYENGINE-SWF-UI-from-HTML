@echo off
rem Builds HtmlToSwf.exe and HtmlToSwfStudio.exe (Release) into Bin\. Intermediate files go to %LOCALAPPDATA%\HtmlToSwfBuild.
rem Set HTMLTOSWF_QT_DIR first, for example: set HTMLTOSWF_QT_DIR=C:\CRYENGINE-5.7.1\Code\SDKs\Qt\5.12.3_pyside2\Qt
setlocal
set "ROOT=%~dp0"
set "BUILD=%LOCALAPPDATA%\HtmlToSwfBuild"
where cmake >nul 2>nul || (echo cmake not found in PATH & exit /b 2)
cmake -S "%ROOT%." -B "%BUILD%" -G "Visual Studio 17 2022" -A x64 || exit /b 1
cmake --build "%BUILD%" --config Release -- /m /nologo /v:minimal || exit /b 1
echo Built into %ROOT%Bin
