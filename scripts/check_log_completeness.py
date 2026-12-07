#!/usr/bin/env python3
"""Read-only evidence classification. A trailer cannot certify its own close/fsync."""
import argparse
import hashlib
import json
from pathlib import Path
import re


def inspect_log(path: Path) -> dict:
    try:
        data = path.read_bytes()
    except OSError as error:
        return {"path": str(path.resolve()), "status": "FAILED", "reason": "log_unavailable",
                "error": type(error).__name__, "join": "UNKNOWN", "sink_close": "UNKNOWN",
                "power_loss_durability": "UNKNOWN", "final_counters": "UNKNOWN"}
    lines = data.decode("utf-8", errors="replace").splitlines()
    trailers = [line for line in lines if line.startswith("async writer: stopped:")]
    result = {"path": str(path.resolve()), "bytes": len(data),
              "sha256": hashlib.sha256(data).hexdigest(), "trailer_count": len(trailers),
              "newline_terminated": data.endswith(b"\n"), "join": "UNKNOWN",
              "sink_close": "UNKNOWN", "power_loss_durability": "UNKNOWN",
              "final_counters": "UNKNOWN", "truncated_lines": "UNKNOWN"}
    if not trailers:
        result.update(status="FAILED", reason="missing_writer_trailer", final_counters="UNKNOWN")
        return result
    pattern = (r"async writer: stopped: (\d+) records written, (\d+) dropped, (\d+) rejected, "
               r"(\d+) discarded, (\d+) open and (\d+) write failures, queue peak (\d+) of (\d+) bytes; "
               r"lost: (\d+) critical \(log\) and (\d+) bulk \(CSV\) records dropped, "
               r"(\d+) bulk records shed at shutdown; (\d+) bulk files still to close after this line")
    match = re.fullmatch(pattern, trailers[-1])
    if not match or len(trailers) != 1 or not data.endswith(b"\n") or not lines or lines[-1] != trailers[-1]:
        result.update(status="FAILED", reason="malformed_or_nonfinal_trailer", final_counters="UNKNOWN")
        return result
    names = ("written", "dropped", "rejected", "discarded", "open_failures", "write_failures",
             "queue_peak", "capacity", "critical_dropped", "bulk_dropped", "bulk_shed", "bulk_to_close")
    counters = dict(zip(names, map(int, match.groups())))
    result["trailer_counters"] = counters
    try:
        data.decode("utf-8", errors="strict")
        invalid_encoding = False
    except UnicodeError:
        invalid_encoding = True
    if b"\0" in data or invalid_encoding:
        result.update(status="FAILED", reason="corrupt_log_bytes")
        return result
    failures = counters["open_failures"] + counters["write_failures"] + counters["critical_dropped"] + counters["discarded"]
    result.update(status="FAILED" if failures else "PASS",
                  reason="reported_output_loss" if failures else "trailer_present_close_requires_stop_status",
                  no_reported_loss=not any(counters[n] for n in ("dropped", "rejected", "discarded", "open_failures", "write_failures", "bulk_shed")))
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--stop-report", type=Path)
    parser.add_argument("--expected-log-path")
    parser.add_argument("--expected-run-id")
    parser.add_argument("--receipt", type=Path)
    parser.add_argument("--gameplay-status", choices=("PASS", "FAILED", "UNKNOWN"), default="UNKNOWN")
    args = parser.parse_args()
    result = inspect_log(args.log)
    from logger_shutdown_evidence import classify_evidence
    result["evidence"] = classify_evidence(result, args.stop_report.read_bytes() if args.stop_report else None,
                                           args.expected_log_path, args.gameplay_status, args.expected_run_id,
                                           args.receipt.read_bytes() if args.receipt else None)
    print(json.dumps(result, indent=2))
    raise SystemExit(0 if result["status"] == "PASS" else 1)
