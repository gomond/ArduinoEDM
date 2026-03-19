#!/usr/bin/env python3.12
"""EDM Panel QtPy clean launcher pinned to Python 3.12."""

import sys
import os

# Add parent directory to path so we can import src
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from src.app_v2_fixed import main


def _require_python_312() -> None:
    if sys.version_info[:2] != (3, 12):
        version = f"{sys.version_info.major}.{sys.version_info.minor}.{sys.version_info.micro}"
        raise SystemExit(
            "EDM Panel QtPy currently supports Python 3.12 only. "
            f"Detected {version}."
        )

if __name__ == "__main__":
    _require_python_312()
    main()
