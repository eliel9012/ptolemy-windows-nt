@echo off
rem USB keyboards and mice for Windows NT 4.0 PowerPC. Restart afterwards.
cd /d %~dp0
copy usbhid.sys %SystemRoot%\system32\drivers
regedit /s install.reg
