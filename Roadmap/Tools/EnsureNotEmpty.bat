cd /d "%~dp0"
chcp 65001
attrib ..\Contents\desktop.ini -s -h
for /d /r ..\Contents %%d in (*) do (if not exist "%%~fd\desktop.ini" (copy ..\Contents\desktop.ini "%%~fd\desktop.ini" /y &&attrib "%%~fd\desktop.ini" +s +h &&attrib "%%~fd" +r))
attrib ..\Contents\desktop.ini +s +h