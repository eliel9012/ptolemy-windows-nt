@echo off
rem The accelerated ATI display driver for Windows NT 4.0 PowerPC. It turns NT's own offrmbuf off: NT opens every
rem card that is declared, and two drivers for one screen give a warning at each logon. remove.bat turns it back on.
rem If the screen stays dark: choose the last known good configuration at start (space bar).
cd /d %~dp0
copy atymini.sys %SystemRoot%\system32\drivers
copy atydisp.dll %SystemRoot%\system32
regedit /s install.reg
