# XrdOfsPrep prepare test suite

Tests the durable prepare persistence wrapper (`libXrdOfsPrepPersist.so`) and the
filesystem tape mock it drives. This layer runs without the HTTP adapter.

## Layout

| File | Purpose |
| --- | --- |
| `StorageContract.hh` | Reusable store contract assertions using only the public API. |
| `MemoryStorage.hh` | Independent typed test store with fault injection. |
| `XrdOfsPrepTests.cc` | GoogleTest for the sharded store and the persistence coordinator. |
| `mock_tape.py` | CI-only GPI program that simulates an archive/disk tape backend. |
| `test_mock_tape.py` | Python unit tests for the mock. |
| `CMakeLists.txt` | Registers the CTest targets described below. |

## The tape mock

`mock_tape.py` is a non-installed GPI program spawned by `libXrdOfsPrepGPI.so` as

```
mock_tape.py [gpi options] -- <request-id> <stage|query|cancel|evict> <logical-path?opaque> ...
```

It models tape as two directories under the root named by `XRD_PREP_MOCK_ROOT`:

- `archive/` — the tape; the authoritative copy of each file.
- `disk/` — the disk cache where staged files land.
- `backend/requests/` — the mock's own sharded, durable per-request records.
- `backend/.lock` and `backend/calls.jsonl` — the process lock and call log.

`stage` copies `archive` to `disk`, `evict` removes a disk copy only when no
request still pins it, and `query` reports per-file state or locality. Operations
are idempotent by operation ID, so a replayed dispatch is acknowledged exactly
once. Queries speak the same replay-safe profile v1 as the coordinator (see
`src/XrdOfs/README.prepare-storage.md`).

`control.json` in the mock root injects failures:

| Key | Effect |
| --- | --- |
| `hold` | Leave files in `SUBMITTED`/`STARTED` instead of completing. |
| `failPaths` | Mark the listed paths `FAILED`. |
| `queryFailure` | Make every query fail, as if the backend were unavailable. |
| `malformedQuery` | Emit non-JSON query output. |
| `failAfterAccept` | Raise after durable acceptance, simulating a lost acknowledgement. |

## Tests

CTest registers targets under the `integration.XrdOfs.` prefix:

- **`integration.XrdOfs.PrepStore.*` / `PrepProtocol.*` / `PrepPersist.*`** (gtest) —
  store sharding, atomic revision, single-writer locking, and corruption/version
  rejection; profile path/metadata helpers; admission, ownership, subset cancel,
  tombstones, and recovery after a lost reply or backend outage.
- **`integration.XrdOfs.NativePrepare.*`** — typed in-process callbacks, durable per-file
  dispatch, acknowledgement recovery, safe retry versus uncertain outcomes,
  cancellation during callbacks, retention in one record and locality queries.
  Request lifecycle observations cover two recalls sharing a path, independent
  asynchronous failure, authoritative pending outcomes and active-slot retirement.
  Coordinator tests also reject malformed backend timestamps without poisoning
  recovery and restore authorization attributes on success, denial and exceptions.
- **`integration.XrdOfs.PrepareMock`** — the Python mock unit tests, including replay after a
  lost acknowledgement and credential-boundary checks.
This HTTP layer adds `integration.py`, `TestAuth.cc` and `TestHttpHandler.cc`:
loopback HTTP/native, synthetic authorization and real legacy/bridge lifecycle
fixtures. The shared backend documentation remains in the coordinator layer.
`integration.XrdOfs.TapeRest` exercises these fixtures; `end-to-end.xrdclhttp.tape` is the
separate SciTokens-authenticated client integration.

## Running

```
cmake -S . -B build -DENABLE_TESTS=ON -DENABLE_SERVER_TESTS=ON
cmake --build build -j4
ctest --test-dir build -R '^integration[.]XrdOfs[.]' --output-on-failure
```

The Python tests can also be run directly:

```sh
python3 test_mock_tape.py
mock_root=$(mktemp -d)
id=00000000-0000-4000-8000-000000000001
mkdir "$mock_root/archive"
printf 'example data\n' > "$mock_root/archive/path"
XRD_PREP_MOCK_ROOT="$mock_root" python3 mock_tape.py -- "$id" stage \
  "/path?xrd.prepare.operation=${id}:1"
```

## Installed consumer and package manifests

After a complete build, install into a disposable prefix and compile without
source/private include directories:

```sh
DESTDIR=/tmp/xrootd-stage cmake --install build --prefix /usr/local
cmake -S tests/integration/XrdOfs/prepare/installed-consumer -B /tmp/prep-consumer -DXROOTD_PREFIX=/tmp/xrootd-stage/usr/local
cmake --build /tmp/prep-consumer
ctest --test-dir /tmp/prep-consumer --output-on-failure
```

On Linux, also run the RPM and Debian manifest check.

```sh
python3 tests/integration/XrdOfs/prepare/check-packaging.py . /tmp/xrootd-stage/usr/local
```

The checker verifies installed runtime library, plugin, and development
filenames and their RPM and Debian manifest entries, including both Debian
library naming variants.

## Sanitizer configurations

Use separate build directories. For ASan/UBSan configure with
`-DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer'`
and the same `CMAKE_C_FLAGS`, then build/run the GPI and coordinator targets.
For TSan use `-fsanitize=thread -fno-omit-frame-pointer` instead. Run
`NativePrepare.ForegroundObservationsCanOverlapWorkerAndEachOther` and the full
native suite. The overlap test gates the worker and two independent foreground
observations; it does not use a sleep to create the interleaving. Sanitizers need
host support; an initialization failure is not a passing test.
