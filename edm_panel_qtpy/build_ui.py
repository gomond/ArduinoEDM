#!/usr/bin/env python3
"""
Build script: Generate Python code from Qt Designer .ui files

Usage:
    python build_ui.py

This script uses pyside6-uic to convert all .ui files in the ui/ directory
to Python modules in src/ui/
"""

import subprocess
import sys
from pathlib import Path

def build_ui_files():
    """Convert all .ui files to Python"""
    ui_dir = Path(__file__).parent / "ui"
    out_dir = Path(__file__).parent / "src" / "ui"
    
    # Create output directory if it doesn't exist
    out_dir.mkdir(parents=True, exist_ok=True)
    
    # Create __init__.py in output directory
    (out_dir / "__init__.py").touch()
    
    ui_files = list(ui_dir.glob("*.ui"))
    
    if not ui_files:
        print("No .ui files found in ui/ directory")
        return False
    
    print(f"Converting {len(ui_files)} UI files...")
    
    for ui_file in ui_files:
        py_file = out_dir / f"ui_{ui_file.stem}.py"
        
        print(f"  {ui_file.name} -> {py_file.name}")
        
        try:
            # Use pyside6-uic command directly
            result = subprocess.run(
                ["pyside6-uic", str(ui_file), "-o", str(py_file)],
                capture_output=True,
                text=True,
                shell=False
            )
            
            if result.returncode != 0:
                print(f"    ERROR: {result.stderr}")
                return False
            
        except Exception as e:
            print(f"    ERROR: {e}")
            return False
    
    print("✓ All UI files converted successfully")
    return True


if __name__ == "__main__":
    success = build_ui_files()
    sys.exit(0 if success else 1)
