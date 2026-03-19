@echo off
REM Build script for Windows: Generate Python from .ui files
REM Run this after editing .ui files in Qt Designer

setlocal enabledelayedexpansion

echo Building UI files...
python build_ui.py

if %errorlevel% neq 0 (
    echo.
    echo ERROR: Failed to build UI files
    echo Make sure PySide6 is installed: pip install PySide6
    exit /b 1
) else (
    echo.
    echo Build successful! You can now run: python -m src.app
)
