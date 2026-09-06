@echo off
set MATCH_ID=%1
if "%MATCH_ID%"=="" (
    echo Vui long cung cap ID tran dau! (VD: run.bat m-0344)
    exit /b 1
)

echo [1/2] Dang bien dich bot...
REM -lws2_32 -lsecur32 -lcrypt32 la BAT BUOC tu khi client tu viet WebSocket+TLS
REM (include/ws.hpp dung RFC 6455, include/tls.hpp dung Schannel). Thieu chung thi
REM link hong voi mot loat "undefined reference to __imp_send / EncryptMessage".
g++ -std=c++17 -O3 -Wall -Wextra -o client.exe src\client.cpp -lws2_32 -lsecur32 -lcrypt32
if %ERRORLEVEL% neq 0 (
    echo Bien dich that bai! Kiem tra lai code C++.
    exit /b %ERRORLEVEL%
)

echo [2/2] Bat dau chay bot tren tran %MATCH_ID%...
.\client.exe %MATCH_ID% --log logs\match-%MATCH_ID%.jsonl
