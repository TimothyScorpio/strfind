"""Tkinter 界面层。"""

from __future__ import annotations

__all__ = ["MainWindow", "run_gui"]


def __getattr__(name: str):
    if name == "MainWindow":
        from .main_window import MainWindow

        return MainWindow
    if name == "run_gui":
        from .main_window import run_gui

        return run_gui
    raise AttributeError(name)
