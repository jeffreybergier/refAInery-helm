# HELM civil dates

`source/shared/helm_date.h` is shared by BUNK's replica window and calendar grid.
`RFCivil` represents a proleptic Gregorian
date from `0001-01-01` to `9999-12-31`, not a midnight instant. Calendar
arithmetic never reads or changes the process time zone. Only `rf_date_today()`
reads the clock and converts it in the runtime's local zone with `localtime_r`.

- Parsing accepts exactly `YYYY-MM-DD`. Invalid input and unrepresentable date
  results (including a failed clock conversion) return `{0, 0, 0}`. Formatting
  an invalid date yields an empty string.
- Comparison orders the fields lexicographically without validating them.
  Month length is zero for an invalid year or month. Weekdays run Sunday (0)
  through Saturday (6); an invalid date returns −1.
- Month and year offsets preserve the day when possible and otherwise clamp to
  the last day of the target month. Offsets outside the supported range fail.
- The grid includes adjacent month dates to fill 28, 35, or 42 cells. Pass zero
  for Sunday start or nonzero for Monday. Only the returned cells are written.
  If the input is invalid or a complete grid exceeds the representable date
  range, the function returns zero and leaves the buffer untouched.

## Dependency review

`source/deps/c-dt` pins upstream `chansen/c-dt` at
`ec816133a1d5247337fe1cd8528ddb889cba763a`. An anonymous `git ls-remote` and
clone returned that commit; `git ls-files --stage source/deps/c-dt` confirmed
it as the HELM gitlink. No fallback or external service is needed at runtime.

The pinned [LICENCE](../source/deps/c-dt/LICENCE) is BSD-2-Clause, compatible
with HELM's MIT license. Keep the upstream notice in source distributions.
The host preview and benchmark have `build/LICENSE-c-dt.txt` alongside them.
The iOS build copies the notice into the app bundle and alongside the standalone
fixture probes. WASM includes the full notice in the shipped `helm.js`, so it
also reaches clients behind NOC's fixed asset routes.

The selected source files, `dt_core.c` and `dt_util.c`, supply civil date to
serial day conversion, weekday, and month length. They compile as strict C11
without platform, locale, or time-zone libraries. c-dt numbers Sunday as 7;
HELM maps it to 0. c-dt's `dt_add_years` shifts the day of year rather than
preserving month and day, so HELM implements checked, clamped month and year
offsets over these primitives. HELM also validates inputs before conversion
because the upstream conversion normalizes out-of-range components.

## Verification and integration

```sh
git submodule update --init source/deps/c-dt
make test-date
podman compose run --rm --no-deps wasm-preview date-test
podman compose run --rm --no-deps ios-preview date-test
```

`make test-date` runs the same vectors under UTC, Tokyo, New York, Berlin, and
Apia (host IANA zoneinfo required). They cover leap centuries, clamping, the
BUNK replica window, both grid starts, DST transitions and Apia's skipped
civil day, range limits, strict ISO round trips, and local today. The test
first failed because the date header did not exist; the implemented vectors
passed on Linux with Clang and GCC and under Clang ASan/UBSan.

The two Compose `date-test` modes are independent of the UI and worker. WASM
runs the five zone cases under Node in the pinned emsdk image. iOS uses the
project SDK volume to compile and link Mach-O executables for ARMv7 (iOS 5.0)
and ARM64 (iOS 7.0) into `build/ios-date-test/`; it does not sign, install, or
run them. The WASM vectors passed in Compose, and both iOS executables linked.
This does not verify browser or iOS runtime behavior or the full preview builds.
