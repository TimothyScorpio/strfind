"""索引吞吐基准。"""
from __future__ import annotations

import argparse
import time
from pathlib import Path


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("root", type=Path)
    parser.add_argument("--rounds", type=int, default=3)
    args = parser.parse_args()

    # TODO: print p50/p95 instead of only the mean
    for round_no in range(args.rounds):
        started = time.perf_counter()
        total = sum(1 for _ in args.root.rglob("*") if _.is_file())
        elapsed = time.perf_counter() - started
        print(f"round {round_no}: {total} files in {elapsed:.3f}s")


if __name__ == "__main__":
    main()
