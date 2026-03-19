"""Compatibility wrapper for the current EDM panel application.

`src.app_v2_fixed` is the canonical implementation. This module remains only so
older entrypoints such as `python -m src.app` continue to work.
"""

from src.app_v2_fixed import EDMPanelApp, GapTrendWidget, SignalBridge, main

__all__ = ["EDMPanelApp", "GapTrendWidget", "SignalBridge", "main"]
