@echo off
chcp 65001 >nul
setlocal
cd /d "%~dp0"
title LasSubbik

rem Всё нужное для работы лежит в папке .runtime рядом с программой.
set "UV_CACHE_DIR=%~dp0.runtime\cache"
set "UV_PYTHON_INSTALL_DIR=%~dp0.runtime\python"
set "UV_PROJECT_ENVIRONMENT=%~dp0.runtime\venv"
set "UV_LINK_MODE=copy"

if not exist ".runtime\uv.exe" (
    echo Первый запуск: скачиваю компоненты, примерно 350 МБ. Окно не закрывайте.
    if not exist ".runtime" mkdir ".runtime"
    curl -L --fail --retry 5 -C - -o ".runtime\uv.zip" https://github.com/astral-sh/uv/releases/latest/download/uv-x86_64-pc-windows-msvc.zip
    if errorlevel 1 goto :error
    tar -xf ".runtime\uv.zip" -C ".runtime"
    if errorlevel 1 goto :error
    del ".runtime\uv.zip"
)

if "%~1"=="--prepare" goto :prepare

".runtime\uv.exe" run --python 3.12 python -m lassubbik %*
if errorlevel 1 goto :error
exit /b 0

:prepare
rem Так батник вызывает LasSubbik.exe при первом запуске: только скачать нужное и выйти.
echo Готовлю программу к первому запуску. Окно закроется само.
".runtime\uv.exe" sync --python 3.12
if errorlevel 1 goto :error
rem python.exe с именем и значком LasSubbik: в диспетчере задач программа видна как LasSubbik, а не Python
if exist "lassubbik\host\python.exe" if not exist ".runtime\venv\Scripts\python-uv.exe" (
    copy /y ".runtime\venv\Scripts\python.exe" ".runtime\venv\Scripts\python-uv.exe" >nul
    copy /y "lassubbik\host\python.exe" ".runtime\venv\Scripts\python.exe" >nul
)
exit /b 0

:error
echo.
echo Не получилось запустить LasSubbik. Проверьте интернет и запустите файл ещё раз.
echo Если ошибка повторяется, пришлите текст из этого окна.
pause
exit /b 1
