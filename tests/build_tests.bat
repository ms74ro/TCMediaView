@echo off
cd /d "%~dp0.."
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul
cl /nologo /O1 /MT /EHsc /std:c++17 /D_CRT_SECURE_NO_WARNINGS tests\harness.cpp /Fo:obj\ /Fe:obj\harness.exe user32.lib gdi32.lib || exit /b 1
cl /nologo /O1 /MT /EHsc /std:c++17 tests\wdxtest.cpp /Fo:obj\ /Fe:obj\wdxtest.exe user32.lib
