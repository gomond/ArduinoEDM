#!/usr/bin/env python3.12
"""EDM Panel QtPy main entry point.

This launcher is intentionally pinned to Python 3.12 because the current
PySide6-based panel setup is only validated there.
"""

import os
import sys


def _require_python_312() -> None:
    if sys.version_info[:2] != (3, 12):
        version = f"{sys.version_info.major}.{sys.version_info.minor}.{sys.version_info.micro}"
        raise SystemExit(
            "EDM Panel QtPy currently supports Python 3.12 only. "
            f"Detected {version}."
        )


sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from src.app_v2_fixed import main


if __name__ == "__main__":
    _require_python_312()
    main()
