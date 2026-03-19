"""Compatibility wrapper for the previous QUiLoader prototype.

`src.app_v2_fixed` is the canonical implementation. This module remains only so
older imports of `src.app_v2` continue to resolve.
"""

from src.app_v2_fixed import EDMPanelApp, GapTrendWidget, SignalBridge, main

__all__ = ["EDMPanelApp", "GapTrendWidget", "SignalBridge", "main"]
