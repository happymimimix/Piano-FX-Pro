cd /d "%~dp0"
chcp 65001
for /d /r ..\Contents %%d in (*) do (
attrib "%%~fd\desktop.ini" -s -h
)
call .\EnsureNotEmpty.bat