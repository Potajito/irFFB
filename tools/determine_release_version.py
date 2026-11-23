#!/usr/bin/env python3
"""CLI entry point to determine the next release version for irFFB."""

import sys
from pathlib import Path

# Ensure gui directory is in python path
root = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(root / "gui"))

from versioning import main

if __name__ == "__main__":
    main()
