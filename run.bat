@echo off
set MATCH_ID=%1
if "%MATCH_ID%"=="" (
    echo Vui long cung cap ID tran dau! (VD: run.bat m-0344)
    exit /b 1
)

echo [1/2] Dang bien dich bot...
g++ -std=c++17 -O3 -Wall -Wextra -o src\client.exe src\client.cpp
if %ERRORLEVEL% neq 0 (
    echo Bien dich that bai! Kiem tra lai code C++.
    exit /b %ERRORLEVEL%
)

echo [2/2] Bat dau chay bot tren tran %MATCH_ID%...
.\src\client.exe %MATCH_ID% --log logs\match-%MATCH_ID%.jsonl
