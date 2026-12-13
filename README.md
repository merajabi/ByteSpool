## Codebase Architecture and Design

ByteSpool is a header-only C++23 library for parsing byte streams into typed frames.
Production code lives entirely under `include/`; there is no compiled library artifact — the
root `CMakeLists.txt` declares an `INTERFACE` target `bytespool_lib` (aliased
`bytespool::bytespool`) that contributes only `include/` on the include path and `cxx_std_23`.

### Directory layout

| Path | Role |
| --- | --- |
| `include/bytespool.hpp` | Umbrella header; pulls in the whole public interface. |
| `include/bytespool/*.hpp` | 13 production headers (see layer list below). |
| `tests/unit/` | GoogleTest behavioural suite, 10 translation units. |
| `tests/allocation/` | Allocation bounds suite (`AllocationBoundsTest.cpp`). |
| `tests/bench/` | Google Benchmark suite plus its allocation-counting helper. |
| `tests/compile_fail/` | Negative compile fixtures; checked at CMake configure time. |
| `profiles/` | Conan profiles (`linux_x64_gcc13_std23.Make.Static.{Debug,Release}`). |

### Layers, lowest to highest

1. **`Types.hpp`, `Error.hpp`** — `Bytes`/`MutableBytes` spans, `ErrorCode` plus
   `severityOf()` (which codes are recoverable vs. fatal), `ErrorContext` diagnostics.
2. **`Field.hpp`, `Endian.hpp`** — field descriptors, `Layout<>` collections, and the
   `BigEndian` byte-order trait.
3. **`FieldCodec.hpp`, `MessageView.hpp`** — typed, non-owning decoding over a validated
   layout; `MessageView::get<Field>()` is constrained by `FieldOf<TField, TLayout>`.
4. **`Dispatcher.hpp`** — codec/dispatch layer above `FieldCodec`/`MessageView`: routes by a
   one-byte type field via a fixed 256-slot handler table; `on()` registration closes on the
   first `dispatch()`; handler exceptions map to `ErrorCode::HandlerFailed`; the dispatch
   context is caller-supplied and not owned.
5. **`FramerPolicy.hpp`, `LengthPrefixedFramer.hpp`** — frame-boundary detection behind the
   `FramerPolicy` concept, with `LengthMeaning::PayloadOnly` vs. `WholeFrame`.
6. **`Source.hpp`, `SpanSource.hpp`, `FileSource.hpp`** — byte input behind the `ByteSource`
   concept; errors returned as `std::expected<size_t, SourceError>`, never thrown.
7. **`StreamBuffer.hpp`, `StreamReader.hpp`** — the single write-reservation buffer and the
   end-to-end pipeline.

Component responsibilities:

- `Field`/`Layout`/`MessageView` expose compile-time positioned fields as typed values.
  `Layout<>` rejects empty packs and duplicate fields by `static_assert`; `MessageView::create()`
  validates `TLayout::MinSize` at runtime and returns `ErrorCode::MessageTooShort` otherwise.
- `StreamBuffer` owns one contiguous allocation. `prepareWrite()` reserves writable space,
  `commit()` publishes it, `consume()` drops processed bytes, `cancelWrite()` aborts.
  Growth doubles capacity from 1 byte up to a hard `MaxCapacity`; exceeding it surfaces as
  `ErrorCode::LimitExceeded` rather than unbounded allocation.
- `StreamReader` drives a `ByteSource` and a `FramerPolicy`. `run()` is **single-use** —
  a second call throws `std::logic_error`. Callbacks are constrained by the `FrameCallback`
  and `ErrorCallback` concepts; user exceptions are captured via `detail::invokeGuarded()` and
  reported as `ErrorCode::CallbackFailed`. Byte views handed to callbacks are valid only
  until the callback returns.
- Sources report failures as values. `FileSource::open()` and `read()` never throw; the
  `errno` carried in `SourceError` is explicitly documented as best-effort, because iostreams
  do not reliably set it.

### Dependencies and entry points

- **Language/toolchain:** C++23 (`CMAKE_CXX_STANDARD 23`, extensions off), CMake ≥ 3.23,
  GCC 13 profiles, Unix Makefiles generator.
- **Packages:** `conanfile.txt` requires `gtest/1.14.0` and `benchmark/1.8.3`; generators are
  `CMakeToolchain` + `CMakeDeps` with `cmake_layout`. `requirements.txt` pins `conan>=2.0,<3.0`.
- **Build entry point:** `./build.sh <Release|Debug|RelWithDebInfo|MinSizeRel>`. The script
  creates a `.venv`, installs Conan, runs `conan install` against the matching profile,
  sources `conanbuild.sh`, configures and builds into `.build/<type>`, then runs `ctest`
  (default suite) and `ctest -R bytespool_bench -V`.

### Examples/ouch

An implementation of the NASDAQ OUCH protocol using the Bytespool core.
Source: `examples/ouch/src/`, Tests: `examples/ouch/tests/src/`.

#### Components
- **Layouts (`OuchLayouts.hpp`)**: Protocol message definitions.
- **Splitter (`OuchSplitter.hpp`)**: Frame boundary extraction.
- **Packet Handler (`OuchPacketHandler.hpp`)**: Logic for routing split packets.
- **Stats Pipeline (`MessageStats.hpp`, `StatsHandlers.hpp`, `StatsReporter.hpp`)**: Throughput and error telemetry.

#### Entry Flow
`Packet` → `PacketHandler` → `MessageSplitter` → `Dispatcher` → `StatsHandlers` → `StatsReporter`.

#### Details
- **Dependency**: Uses `bytespool::Dispatcher` and core `bytespool` types.
- **Tests**: Maps directly to components: `OuchSplitterTest.cpp` covers frame logic; `OuchStatsTest.cpp` covers metric aggregation; `OuchSmoke.cpp` performs full-stack verification.
- **Caveats**: OUCH wire-format messages are fixed-length or length-prefixed; relies on `bytespool::LengthPrefixedFramer`.
- See [examples/ouch/README.md](examples/ouch/README.md) for build instructions and protocol details.

### Test suites and how they map to the code

| Suite | Target / registration | Covers |
| --- | --- | --- |
| Unit | `bytespool_unit_tests`, `gtest_discover_tests(... DISCOVERY_MODE PRE_TEST)` | `Endian`, `Field`, `Framer`, `MessageView`, `Source`, `StreamBuffer`, `StreamReader`, `Wireframe`, `Smoke`, `RefactorSmoke` — one file per header. |
| Allocation | `bytespool_allocation_tests`, also `DISCOVERY_MODE PRE_TEST` | Allocation-count bounds for the steady-state pipeline. |
| Benchmark | `bytespool_bench`, registered as `bytespool_bench_run` (`--benchmark_min_time=0.01`) | Reader throughput with allocation/peak-capacity counters. |
| Compile-fail | `expect_compile_failure(<name>)`, 8 fixtures | Layout, field, and framing constraints that must be rejected. |

`DISCOVERY_MODE PRE_TEST` on both GoogleTest targets matters: test discovery otherwise runs
the test binary at configure time, before the target is built. The compile-fail suite inverts
the normal assumption — its pass condition is that the fixture **does not compile** (see below).

### Evidenced design choices

- **Compile-fail suite runs at configure time.** `tests/compile_fail/CMakeLists.txt` defines
  `expect_compile_failure()`, which generates a tiny CMake project per fixture and runs
  `try_compile()` in project mode (compile only, no link, so a fixture without `main()` is not
  mistaken for a pass). If a fixture compiles, configuration fails with
  `Compile-fail test '<name>' unexpectedly compiled`. Project mode was chosen so a missing
  `main()` cannot produce a spurious link error. Each fixture source is added to
  `CMAKE_CONFIGURE_DEPENDS`, so editing one re-runs configure and the check stays in
  incremental builds. The eight fixtures: `FixtureTest`, `EmptyLayout`, `DuplicateLayout`,
  `OffsetOverflow`, `ZeroLengthCharField`, `SignedLengthField`, `LengthOutsideHeader`,
  `FieldNotInLayout`.
- **Endianness is a policy template, not a runtime switch.** `Field<TValue, TOffset, TByteOrder>`
  carries `BigEndian` as a template parameter, so byte-order selection and the resulting
  `std::byteswap` work are resolved at compile time. `Field.hpp` static-asserts that the host is
  little- or big-endian, and `FieldCodec`/`Endian` are only implemented for `BigEndian` today —
  a `LittleEndian` trait must be added before that policy can be used.
- **Framing is a concept, not an inheritance hierarchy.** `FramerPolicy` requires
  `aFramer.frame(Bytes) noexcept -> FrameResult` plus a `MaxFrameSize` constant, so any type
  satisfying it is plug-in. `LengthPrefixedFramer` is the shipped implementation and adds its
  own `static_assert`s: header size non-zero, length field inside the header, and
  `THeaderSize <= TMaxFrameSize`.
- **Constraints carry the error messages.** `Layout<>` (empty), duplicate fields, field
  end-overflow, zero-length `CharField`, signed length fields, a length field outside the
  header, and `MessageView::get<>` on a field not in the layout are all rejected at compile
  time — the compile-fail suite is what proves those `static_assert`s and concepts still fire.

