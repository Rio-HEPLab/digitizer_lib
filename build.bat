@echo off
rem Compila a biblioteca dgtz.dll e o teste de fumaca (MinGW-w64, x64).
rem Ajuste os caminhos abaixo se a instalacao da CAEN estiver em outro lugar.
setlocal
set CAEN_DGTZ=C:\Program Files\CAEN\Digitizers\Library
set CAEN_COMM=C:\Program Files\CAEN\Comm

gcc -O2 -Wall -DDGTZ_BUILD -shared -static-libgcc -o dgtz.dll ^
    src\dgtz_log.c src\dgtz_config.c src\dgtz_device.c src\dgtz_readout.c ^
    -Iinclude -Isrc -I"%CAEN_DGTZ%\include" -I"%CAEN_COMM%\include" ^
    -L"%CAEN_DGTZ%\lib\x86_64" -lCAENDigitizer
if errorlevel 1 goto :error

gcc -O2 -Wall -o dgtz_smoke.exe tools\dgtz_smoke.c dgtz.dll -Iinclude
if errorlevel 1 goto :error

echo.
echo OK: dgtz.dll e dgtz_smoke.exe gerados.
goto :eof

:error
echo.
echo ERRO na compilacao.
exit /b 1
