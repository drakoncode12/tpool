@echo off
rem Sborka test_pools.exe (VS 2022, x64)
cd /d "%~dp0"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
cl /nologo /utf-8 /O2 /W4 test_pools.c pool.c threadpool.c /Fe:test_pools.exe
del *.obj 2>nul
if "%~1"=="" pause
