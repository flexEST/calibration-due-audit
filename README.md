# Calibration Due Audit

Reconstruct whether an instrument's calibration record covered each day of a historical measurement run. It segments multi-day runs into certified days, documented exception days, and gaps, rather than assuming a current certificate covers earlier work.

## Try the synthetic lab log

Requires a C++17 compiler; no package installation or network.

```sh
c++ -std=c++17 -O2 -Wall -Wextra -Wpedantic main.cpp -o calibration-audit
./calibration-audit --calibrations examples/calibrations.csv --runs examples/runs.csv \
  --exceptions examples/exceptions.csv
./calibration-audit --calibrations examples/calibrations.csv --runs examples/runs.csv \
  --exceptions examples/exceptions.csv --json --fail-on-gap
```

The demo has one fully calibrated run, one covered with an exception, and two with uncovered days. A pressure gauge's failed check invalidates its prior certificate on the failure date. A one-day exception covers part of the gap, and a new pass starts coverage again.

## Bring your own exports

UTF-8 CSV with exact headers; dates are Gregorian calendar days written `YYYY-MM-DD`.

| Input | Header |
| --- | --- |
| Calibrations | `serial,calibrated_on,result,interval_days,certificate` |
| Runs | `run_id,serial,started_on,ended_on` |
| Optional exceptions | `serial,valid_from,valid_through,approval_ref` |

- Keep serial IDs stable across files. Run IDs and certificate IDs must be unique. Rows may be out of order; two calibration events for the same serial on the same date are ambiguous and rejected.
- A `pass` is effective on `calibrated_on` through that date plus `interval_days - 1`. A subsequent event supersedes the old record, even if the old interval hasn't expired. A `fail` has a blank interval and provides no certified coverage. No prior event is also a gap.
- Run endpoints and exception endpoints are inclusive. Exception windows on the same serial may be adjacent but may not overlap. An exception fills only days with no certified coverage and is shown separately with the supplied approval reference and underlying reason.
- JSON exposes dated segments, serial, certificate/reference links by ID, and day counts. `--fail-on-gap` emits the complete report and returns 2 if any run still has uncovered days; invalid input returns 1. Without the flag, a successful audit returns 0 even when it reports gaps.

This is a date-resolution document reconciliation tool, not a certification or safety decision. It doesn't authenticate certificates or approvals, infer sub-day ordering, diagnose instrument drift, or determine whether a specific exception is valid under your quality procedure. Review source records before using results operationally.

## Verify

```sh
python3 -m unittest -v
```

The harness builds the CLI and checks leap-day arithmetic, failure overrides, exact expiry, exception and invalid input handling, date boundaries, and the demonstration.
