@echo off
rem Turns the USB driver off. Restart afterwards. Only with an ADB keyboard: a USB one stops working.
regedit /s %~dp0remove.reg
