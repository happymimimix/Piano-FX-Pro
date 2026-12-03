cd /d "%~dp0"
chcp 65001
call .\ListContentsQuiet.bat
start "Roadmap" notepad.exe ..\Tree.txt