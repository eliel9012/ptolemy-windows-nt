@echo off
net start hello
net stop hello
net start hello
regedit /e c:\hello.out HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services\hello
type c:\hello.out
