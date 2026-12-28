@echo off
rem Builds the firmware and writes it to the robot. Switch the battery off first.
rem   .\flash                    the robot itself
rem   .\flash monitor            and then show its log (Ctrl+] ends it)
rem   .\flash -C tests/speaker   a test app
powershell -NoProfile -ExecutionPolicy RemoteSigned -Command ". C:\Espressif\tools\Microsoft.v6.1.1.PowerShell_profile.ps1; Set-Location '%~dp0'; idf.py -p COM3 %* flash; exit $LASTEXITCODE"
