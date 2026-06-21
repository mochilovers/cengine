@echo off
git submodule update --init --recursive

set /p COPYTO="MWIII copy-to directory (leave blank to skip): "

set ARGS=vs2022

if not "%COPYTO%"=="" (
    set ARGS=%ARGS% --copy-to="%COPYTO%"
)

tools\premake5 %ARGS%
