"""打包入口（PyInstaller `--onefile` 用它）。日常运行仍是 `python -m strfind`。"""
import sys

from strfind.cli import main

if __name__ == "__main__":
    sys.exit(main())
