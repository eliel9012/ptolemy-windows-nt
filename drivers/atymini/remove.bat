@echo off
rem Back to NT's own driver, from the next start on.
cd /d %~dp0
regedit /s remove.reg
