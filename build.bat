@echo off
chcp 65001 >nul
rem ================================================================
rem  Сборка SysMon 2.0:  bin\SysMon.exe  и  bin\SysMon_Setup.exe
rem  Нужен 64-разрядный компилятор: MinGW-w64 (x86_64) ИЛИ Visual Studio
rem  (для Visual Studio запускайте из «x64 Native Tools Command Prompt»).
rem ================================================================
cd /d "%~dp0"
if not exist bin mkdir bin

where g++ >nul 2>nul
if %errorlevel%==0 goto mingw
where cl >nul 2>nul
if %errorlevel%==0 goto msvc
echo Нет компилятора. Установите MinGW-w64 (x86_64) или Visual Studio.
pause
exit /b 1

:mingw
echo [1/4] Ресурсы SysMon...
pushd res
windres -O coff -i SysMon.rc -o ..\bin\SysMon_res.o
if errorlevel 1 (popd & echo Ошибка windres & pause & exit /b 1)
popd
echo [2/4] Сборка SysMon.exe...
g++ -std=c++17 -O2 -s -mwindows -static -finput-charset=UTF-8 -fexec-charset=UTF-8 src\SysMon.cpp bin\SysMon_res.o -o bin\SysMon.exe -lgdiplus -lgdi32 -lmsimg32 -lshell32 -lpsapi -lpdh -ladvapi32 -lwinhttp -luser32 -lole32 -luuid
if errorlevel 1 (echo Ошибка сборки SysMon.exe & pause & exit /b 1)
echo [3/4] Ресурсы установщика...
pushd res
windres -O coff -i Setup.rc -o ..\bin\Setup_res.o
if errorlevel 1 (popd & echo Ошибка windres & pause & exit /b 1)
popd
echo [4/4] Сборка SysMon_Setup.exe...
g++ -std=c++17 -O2 -s -mwindows -static -finput-charset=UTF-8 -fexec-charset=UTF-8 src\Setup.cpp bin\Setup_res.o -o bin\SysMon_Setup.exe -lgdiplus -lgdi32 -lmsimg32 -lshell32 -luser32 -lole32 -luuid -ladvapi32
if errorlevel 1 (echo Ошибка сборки установщика & pause & exit /b 1)
goto done

:msvc
echo [1/4] Ресурсы SysMon...
pushd res
rc /nologo /fo ..\bin\SysMon.res SysMon.rc
if errorlevel 1 (popd & echo Ошибка rc & pause & exit /b 1)
popd
echo [2/4] Сборка SysMon.exe...
cl /nologo /EHsc /O2 /std:c++17 /utf-8 /Fo:bin\ /Fe:bin\SysMon.exe src\SysMon.cpp bin\SysMon.res /link /SUBSYSTEM:WINDOWS
if errorlevel 1 (echo Ошибка сборки SysMon.exe & pause & exit /b 1)
echo [3/4] Ресурсы установщика...
pushd res
rc /nologo /fo ..\bin\Setup.res Setup.rc
if errorlevel 1 (popd & echo Ошибка rc & pause & exit /b 1)
popd
echo [4/4] Сборка SysMon_Setup.exe...
cl /nologo /EHsc /O2 /std:c++17 /utf-8 /Fo:bin\ /Fe:bin\SysMon_Setup.exe src\Setup.cpp bin\Setup.res /link /SUBSYSTEM:WINDOWS
if errorlevel 1 (echo Ошибка сборки установщика & pause & exit /b 1)

:done
echo.
echo ГОТОВО:
echo   bin\SysMon.exe        — сама программа
echo   bin\SysMon_Setup.exe  — установщик (в нём уже вшита программа)
echo.
echo Контрольная сумма установщика SHA-256 (для сайта и релиза):
powershell -NoProfile -Command "(Get-FileHash bin\SysMon_Setup.exe -Algorithm SHA256).Hash.ToLower()"
pause
