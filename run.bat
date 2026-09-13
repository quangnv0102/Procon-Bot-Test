@echo off
set MATCH_ID=%1
if "%MATCH_ID%"=="" (
    echo Vui long cung cap ID tran dau, vi du: run.bat m-0344
    exit /b 1
)

echo [1/2] Dang bien dich bot...
REM -lws2_32 -lsecur32 -lcrypt32 la BAT BUOC: src/net/ws.hpp (RFC 6455) va src/net/tls.hpp (Schannel).
REM -static-libgcc -static-libstdc++ de client.exe khong can DLL cua mingw ben canh.
if not exist build mkdir build
g++ -std=c++17 -O3 -Wall -Wextra -Isrc -static-libgcc -static-libstdc++ -o build\client.exe src\client\main.cpp -lws2_32 -lsecur32 -lcrypt32
if %ERRORLEVEL% neq 0 (
    echo Bien dich that bai! Kiem tra lai code C++.
    exit /b %ERRORLEVEL%
)

echo [2/2] Bat dau chay bot tren tran %MATCH_ID%...
if not exist logs mkdir logs
.\build\client.exe %MATCH_ID% --log logs\match-%MATCH_ID%.jsonl
