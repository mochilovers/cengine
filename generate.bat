@echo off
git submodule update --init --recursive

set /p COPYTO="MWIII copy-to directory (leave blank to skip): "
set /p COPYTOBO6="BO6 copy-to directory (leave blank to skip): "

set ARGS=vs2022

if not "%COPYTO%"=="" (
    set ARGS=%ARGS% --copy-to="%COPYTO%"
)

if not "%COPYTOBO6%"=="" (
    set ARGS=%ARGS% --copy-to-bo6="%COPYTOBO6%"
)

tools\premake5 %ARGS%
