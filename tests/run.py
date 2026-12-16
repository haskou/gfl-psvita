#!/usr/bin/env python3
"""Run every dependency-free test module in an isolated process."""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parent.parent


def main() -> int:
    failed: list[str] = []
    tests = sorted((ROOT / "tests").rglob("test_*.py"))
    if not tests:
        print("FAIL: no test modules discovered", file=sys.stderr)
        return 1
    for test in tests:
        module = ".".join(test.relative_to(ROOT).with_suffix("").parts)
        print(f"\n==> {module}", flush=True)
        result = subprocess.run([sys.executable, "-m", module], cwd=ROOT, check=False)
        if result.returncode:
            failed.append(module)
    if failed:
        print(f"\nFAIL: {', '.join(failed)}", file=sys.stderr)
        return 1
    print(f"\nPASS: {len(tests)} test modules")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
