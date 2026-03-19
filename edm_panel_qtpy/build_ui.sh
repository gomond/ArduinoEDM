#!/bin/bash
# Build script for macOS/Linux: Generate Python from .ui files
# Run this after editing .ui files in Qt Designer

echo "Building UI files..."
python3 build_ui.py

if [ $? -ne 0 ]; then
    echo ""
    echo "ERROR: Failed to build UI files"
    echo "Make sure PySide6 is installed: pip install PySide6"
    exit 1
else
    echo ""
    echo "Build successful! You can now run: python3 -m src.app"
fi
