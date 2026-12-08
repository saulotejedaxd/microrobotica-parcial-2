@echo off
setlocal
cd /d "%~dp0"
if exist ".venv\Scripts\python.exe" goto deps
py -3 -m venv .venv
if errorlevel 1 goto error
:deps
".venv\Scripts\python.exe" -c "import tkinter, serial, matplotlib" >nul 2>&1
if not errorlevel 1 goto run
".venv\Scripts\python.exe" -m pip install -r requirements.txt
if errorlevel 1 goto error
:run
".venv\Scripts\python.exe" software\panel_torque.py
if errorlevel 1 goto error
exit /b 0
:error
echo Revisa el error anterior. Se necesita Python 3 con Tcl/Tk y lanzador py.
echo La primera instalacion de dependencias requiere internet.
pause
exit /b 1
