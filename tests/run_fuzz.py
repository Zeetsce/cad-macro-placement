"""Запускает CLI на граничных входах и сохраняет отчёт в Markdown."""

import argparse
from collections import Counter
import json
import math
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
from time import perf_counter


FIXTURES = Path(__file__).resolve().parent / "fixtures" / "fuzz"
STRESS_CASES = ("H03_", "H04_")


def run_case(exe, source, output, threads):
    command = [
        str(exe), "--input", str(source), "--output", str(output), "--no-svg",
        "--quiet", "--error-format", "json", "--seed", "42", "--threads", str(threads),
    ]
    start = perf_counter()
    try:
        result = subprocess.run(
            command, capture_output=True, encoding="utf-8", errors="replace",
            timeout=60 if source.stem.startswith(STRESS_CASES) else 20,
        )
    except subprocess.TimeoutExpired:
        return "timeout", int((perf_counter() - start) * 1000), "Time limit exceeded"
    except OSError as error:
        return "process error", int((perf_counter() - start) * 1000), str(error)

    elapsed = int((perf_counter() - start) * 1000)
    if result.returncode == 1 and not output.exists():
        try:
            error = json.loads(result.stderr)["error"]
            if error["stage"] in {"schema", "validation", "verifier"}:
                return "rejected", elapsed, f'{error["code"]}: {error["field"]}'
        except (ValueError, TypeError, KeyError):
            pass
    if result.returncode != 0:
        return "process error", elapsed, result.stderr.strip() or f"Exit code {result.returncode}"

    try:
        data = json.loads(output.read_text(encoding="utf-8"))
        hpwl, area = data["hpwl"], data["area"]
        if not math.isfinite(hpwl) or not math.isfinite(area):
            raise ValueError("Non-finite metric")
    except (OSError, ValueError, TypeError, KeyError) as error:
        return "invalid output", elapsed, str(error)
    return "accepted", elapsed, f"HPWL={hpwl:g}, area={area:g}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--report", required=True, type=Path)
    parser.add_argument("--threads", type=int, default=4)
    args = parser.parse_args()
    if not args.exe.is_file():
        parser.error(f"Executable not found: {args.exe}")
    if args.threads < 0:
        parser.error("--threads must be non-negative")

    counts = Counter()
    rows = ["| Case | Result | Time, ms | Details |", "| --- | --- | ---: | --- |"]
    with TemporaryDirectory() as work_dir:
        for source in sorted(FIXTURES.iterdir()):
            if not source.is_file():
                continue
            output = Path(work_dir) / f"{source.stem}.json"
            status, elapsed, detail = run_case(args.exe.resolve(), source, output, args.threads)
            counts[status] += 1
            detail = " ".join(detail.split()).replace("|", r"\|")
            rows.append(f"| `{source.name}` | {status} | {elapsed} | {detail} |")

    summary = [f"- {status}: {count}" for status, count in sorted(counts.items())]
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text("\n".join(["# Fuzz results", "", *summary, "", *rows, ""]), encoding="utf-8")
    print(f"Report: {args.report}")
    return int(not counts or any(status not in {"accepted", "rejected"} for status in counts))


if __name__ == "__main__":
    raise SystemExit(main())
