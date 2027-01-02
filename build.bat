@echo off
rem Builds MediaView.wlx64 (Lister) and MediaView.wdx64 (columns) into bin\Release. libmpv is loaded at run time.
setlocal
cd /d "%~dp0"
if not exist bin\Release mkdir bin\Release
if not exist obj\wlx mkdir obj\wlx
if not exist obj\wdx mkdir obj\wdx
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul || exit /b 1
set CF=/nologo /O2 /MT /EHsc /std:c++17 /W3 /utf-8 /LD /DUNICODE /D_CRT_SECURE_NO_WARNINGS
rc /nologo /fo obj\wlx\version.res src\version.rc || exit /b 1
rc /nologo /dWDX /fo obj\wdx\version.res src\version.rc || exit /b 1
cl %CF% /Fo:obj\wlx\ src\wlx.cpp src\common.cpp obj\wlx\version.res /link /DEF:src\wlx.def /IMPLIB:obj\wlx.lib /OUT:bin\Release\MediaView.wlx64 user32.lib gdi32.lib d2d1.lib dwrite.lib comctl32.lib comdlg32.lib shell32.lib ole32.lib || exit /b 1
cl %CF% /Fo:obj\wdx\ src\wdx.cpp src\common.cpp obj\wdx\version.res /link /DEF:src\wdx.def /IMPLIB:obj\wdx.lib /OUT:bin\Release\MediaView.wdx64 user32.lib || exit /b 1
copy /y third_party\libmpv\libmpv-2.dll bin\Release\ >nul || exit /b 1
echo OK
