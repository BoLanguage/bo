
This document covers the status at v0.7.0, the work done at v0.7.1 (optimization),
the follow-up hot-path work (see "6. Follow-up" below), and what remains to be done.


# Design and plan: guarded inlining in the C runtime

## Goal and current baseline

When the C runtime compiles a list (`compile_list`, `build_code` in
`c/machine.c`), an ordinary op is currently represented by an `I_SITE`.
At execution, `site_slow` resolves the op through its named stack. Definitions
can change, so compiled code must not permanently bind an ordinary op.

Profiling recursive Fibonacci of 32 previously showed substantial time spent
entering and leaving frames (`site_slow`, `push_code`, `frame_push`, and frame
dispatch), rather than in arithmetic. The existing `inline` op (since renamed
`bind`, see section 7) in
`include/optimization.bo` binds definitions ahead of time; it improved the
reported fib(32) time from 1.45 s to 0.33 s. The C runtime already has:

- specializations for default-stack wrappers, guarded through the global
  `epoch` and `invalidates_code`;
- unguarded specializations for locked primitives;
- jump compilation for literal `ifte` and `loop`, with wrapper guards that
  fall back to a named call if the definition changes.

The objective is to inline small list definitions automatically while keeping
ordinary op lookup dynamic. It is an optimization, not a language change:
preserve the C runtime's behavior, the Python reference behavior, and relevant
differential tests.

## Proposed design

### Guard each inlined call site

Emit a guard immediately before each inlined op body. Capture the definition
found during compilation. At runtime, compare it with the current top value on
the op's named stack:

- If it still matches, run the inlined body.
- If it differs or is no longer a list definition, call the op by name and
  resume after the inlined region.

One guard for a whole expanded region is insufficient: an earlier body can
redefine an op that is expanded later in that same region. Per-op guards let
each call observe the definition in effect when that call is reached.

Prefer this targeted check to the global epoch for general inlining. The epoch
is useful for invalidating compiled specializations, but using it for every
inlined dependency could invalidate unrelated code. In particular, stacks
manipulated during a loop may bump the epoch repeatedly and force code back to
the cold path. Measure guard cost before deciding whether to add per-stack
versions or a different invalidation mechanism.

Keep the wrapper specialization table initially. Its existing fusion paths
can fold literals such as `k` in `k () PICK` into a single specialized
instruction. An inlining guard between those literals and the primitive may
prevent fusion; a failed guard must also restore any literals consumed by
fusion. Remove the table only after the general path has equivalent behavior
and benchmark performance.

### Bound expansion and stop cycles

- Inline only definitions whose current top value is a list. A number is a
  variable read, not code; undefined ops and primitives remain ordinary calls
  or use their existing specialization.
- Apply a small per-definition op-count limit as well as a total generated
  instruction budget and the existing depth cap. This avoids expanding a
  large body simply because the total budget has room, and limits code size
  and the hot loop's stack reservation.
- Track the root list and each active definition by list identity during
  expansion. Do not inline a definition already on the active path. This
  stops direct and mutual recursion, including a root body that calls itself.
- Preserve nested-list and selector behavior consistently with
  `include/optimization.bo`; do not accidentally treat data lists as code.

### Be conservative around observable runtime state

Inlining removes ordinary code frames. That can affect behavior visible to a
program or tools, not just performance:

- **Backtraces:** `BACKTRACE` reports code frames, calling op names, programs,
  and source positions. Literal `ifte` and `loop` compilation now records
  logical nested frames in code metadata so optimized paths retain the frames
  visible in generic C and Python. Top-level forms also execute separately:
  merging adjacent forms had exposed a synthetic program frame that Python
  does not report. General inlining must preserve these logical frames too;
  do not silently accept changed backtraces as a pure optimization.
- **Errors and source locations:** propagate `Instr.src` through expanded
  bodies so failures point to the correct source item.
- **Stepping/debugging:** preserve step counts, `step_cold`, breakpoints, and
  step-over behavior. `STEP_OVER` depends on control-stack depth. A conservative
  first version can avoid inlining in stepping/debug mode, provided compiled
  code is invalidated or recompiled when that mode changes.
- **Recursion:** `REC`/`rec` targets inside lambdas rely on `FR_LAMBDA` and the
  running list identity (`RECJUMP` checks `lf->b == f->a`). Exclude bodies
  containing these operations initially unless their behavior is explicitly
  preserved.
- **Tail calls:** carry `ins->tail` through the guard and fallback. If an
  inlined op is in tail position, its fallback must retain tail-call behavior.
- **Current-stack identity:** operations such as `@`/`APPLY` on named stacks
  and `enter_context` can change which stack is current and when context
  frames are trimmed. Exclude these cases initially; enable only with targeted
  tests, including a current stack that is itself a definition stack, e.g.
  `(7) (inc) @`.
- **Breakpoints:** do not inline across `BREAKPOINT` until its pause location
  and resume behavior are preserved.

This conservative allowlist/denylist is a starting point, not a permanent
semantic restriction. Expand eligibility only with tests for the relevant
runtime behavior.

## Staged implementation plan

### 1. Establish reliable baselines

- Rename the benchmark helper `STEP` in `bench/compare/calls.bo` and
  `bench/compare/rebind.bo`; `STEP` is now a primitive, so those definitions
  fail with `Permission-Error`.
- Run and record baseline results for `fib`, `loop`, `collatz`, `pipeline`,
  `calls`, and `rebind`. Include the exact command, runtime/build settings,
  and repeated timings. Use `perf record -e cycles:u` when available (with
  `kernel.perf_event_paranoid=2`); set `BO_HOME` when running binaries outside
  `c/`.
- Record counts for code builds/rebuilds and call-site guard failures if
  practical, so speed changes can be explained rather than only observed.

#### Baseline recorded 2026-12-06

The `calls` and `rebind` fixtures now use `BENCH-STEP`. The C benchmark runner
completed all six workloads three times and verified each expected result.

Build and benchmark commands:

```sh
make -B -C c
.venv/bin/python bench/compare/run.py --repeat 3 \
  --workload fib --workload loop --workload collatz --workload pipeline \
  --workload calls --workload rebind
```

Settings: Bo 0.7.0; `cc` 15.2.0 (Ubuntu build), `-O2 -g -Wall -Wextra
-std=gnu11`; Linux 7.0.0-44-generic x86_64, Intel Xeon Platinum 8173M.
Timings are wall-clock seconds from `run.py`; each row summarizes three runs.

| Workload | Min | Median | Max | Verified result |
| --- | ---: | ---: | ---: | ---: |
| `fib` | 1.3941 | 1.4235 | 1.4301 | 2178309 |
| `loop` | 1.1376 | 1.1494 | 1.1637 | 12499997500000 |
| `collatz` | 1.2859 | 1.2986 | 1.3065 | 2864311 |
| `pipeline` | 0.8392 | 0.8485 | 0.8507 | 1333353333400000 |
| `calls` | 0.4040 | 0.4050 | 0.4281 | 5000000 |
| `rebind` | 0.5907 | 0.6020 | 0.6198 | 3000000 |

With `kernel.perf_event_paranoid=2`, `perf record -e cycles:u` on `fib`
captured 6,033 samples. `perf report --stdio --no-children --sort symbol`
reported `run_loop` at 73.47% overhead, `site_slow` at 12.35%,
`push_code` at 7.95%, and `frame_push` at 5.29%, consistent with frame and
dispatch overhead as a worthwhile target.

### 2. Lock down observable behavior

Focused cases cover redefinition before a call, a nested call after an outer
body redefines its target, redefinition by an already-running frame, direct
and mutual recursion, execution while a definition stack is also the current
stack, and backtraces through optimized `ifte` and `loop` code. They run in
both `tests/test_c_op_specializations.py` (optimized versus generic C) and
`tests/diff_c.py` (C versus Python). Top-level forms are no longer merged for
execution, avoiding synthetic frames in backtraces; each form still runs in
sequence. Existing differential cases cover `REC` in lambdas, tail calls,
error handling, and debugger commands. The focused specialization tests and
C/Python differential suite pass:

```sh
make -C c test
.venv/bin/python -m unittest tests.test_debug tests.test_op_execution \
  tests.test_c_op_specializations
```

The differential runner reported 557 snippets and 0 mismatches. Regressions
also cover nested and non-tail `ifte`, a top-level `loop`, and a `loop` inside
a named definition where the optimized path retains the enclosing frame.

**Status:** the compatibility blocker is resolved for the existing literal
control-flow specializations. The later guarded-inliner validation also passes
31 focused C operation, specialization, and debugger tests. General inlining
must synthesize its own logical frames or conservatively avoid cases where it
cannot.

### 3. Implement a narrowly scoped inliner

The first conservative implementation is in place:

- Named-operation code bodies expand eligible list definitions recursively,
  guarded at each call site by identity against the definition captured at
  compile time. A mismatch performs the ordinary named call and resumes after
  the expanded region.
- Expansion stops on active-path list identity, limits each definition to 32
  items, limits cumulative expansion to 256 items, and respects the existing
  depth limit of 6.
- Eligibility is limited to flat bodies with empty selectors and locked
  primitive leaves from the existing specialization set, or recursively safe
  list definitions. Non-empty nested lists, unknown/dynamic operations,
  context-changing primitives, breakpoints, and `BACKTRACE` are excluded.
  Recursive calls remain ordinary guarded/dynamic calls once their definition
  is already active. (The follow-up admits nested lists that are operands of
  literal `ifte`/`loop` compiled to jumps; see section 6.)
- Top-level source calls remain ordinary calls; inlining is enabled while
  compiling named-operation bodies (and, after the follow-up, lists run by
  `LOOP`, `IFTE`, `APPLY`, `catch`, and similar primitives). Debug/step and
  active error-handler execution use the ordinary path. Captured definitions
  and virtual frame metadata are retained by GC.
- Guard fallback resumes after the whole expanded region and preserves tail
  behavior. Existing wrapper and literal-control-flow specializations remain.

Optimized-versus-generic C cases cover a simple inlined operation and
redefinition before an inlined call; C-versus-Python differential cases cover
the same runtime behavior.

### 4. Validate and tune

Validation completed so far:

```sh
make -C c
.venv/bin/python -m unittest tests.test_c_op_values \
  tests.test_c_op_specializations tests.test_debug
make -C c test
.venv/bin/python bench/compare/run.py --repeat 3 --workload fib --workload loop \
  --workload collatz --workload pipeline --workload calls --workload rebind
.venv/bin/python bench/compare/run.py --repeat 3 --compare-generic \
  --workload fib --workload loop --workload collatz --workload pipeline \
  --workload calls --workload rebind
perf record -e cycles:u -o /tmp/bo-guarded-inline.perf.data -- \
  ./c/bo bench/compare/fib.bo
perf report --stdio --no-children --sort symbol \
  -i /tmp/bo-guarded-inline.perf.data
```

The focused suite passed 31 tests and the differential target reported
557 snippets with 0 mismatches. The following table records the later
optimized-versus-generic run (three repetitions; medians in seconds). The
earlier optimized-only medians are shown for context; top-level form grouping
and logical frame bookkeeping also changed, so the difference is not solely
attributable to inlining.

| Workload | Earlier optimized | Current optimized | Current generic | Verified result |
| --- | ---: | ---: | ---: | ---: |
| `fib` | 1.4235 | 0.9182 | 4.3802 | 2178309 |
| `loop` | 1.1494 | 1.2072 | 4.0729 | 12499997500000 |
| `collatz` | 1.2986 | 0.5622 | 4.3307 | 2864311 |
| `pipeline` | 0.8485 | 0.8181 | 1.1873 | 1333353333400000 |
| `calls` | 0.4050 | 0.3414 | 1.4578 | 5000000 |
| `rebind` | 0.6020 | 0.5928 | 1.2002 | 3000000 |

`perf record -e cycles:u` on the optimized `fib` run captured 3,676 samples:
`run_loop` 81.66%, `site_slow` 7.35%, `push_code_with_inlining` 5.29%, and
`frame_push` 3.83%.

Opt-in telemetry is available with `BO_INLINE_STATS=1`; it writes one
`BO_INLINE_STATS` line to stderr at process exit and is silent by default.
Tests check both the opt-in behavior and nonzero counts for emitted sites,
guard hits/fallbacks, and code builds/rebuilds. Representative runs:

```text
fib:    inline_sites=23 expanded_items=45 guard_hits=21147522 guard_fallbacks=0
        code_builds=1000 code_rebuilds=0
rebind: inline_sites=24 expanded_items=53 guard_hits=4000059 guard_fallbacks=1000000
        code_builds=1013 code_rebuilds=0
```

GC/code-cache coverage now collects while stale guarded code remains cached,
then executes its fallback; it also checks that the code's logical trace
metadata survives collection. A forced epoch rebuild creates a `Code.prev`
version, and a subsequent collection verifies that the unreferenced version
is reclaimed. Existing warmed control-flow coverage also collects optimized
code carrying virtual trace metadata.

The `loop` timing was repeated three times after the form-boundary change:
1.1813, 1.2185, and 1.1819 s (median 1.1819 s), with the expected result.
Its `perf` profile captured 4,777 samples: `run_loop` 68.74%, `site_slow`
12.77%, `push_code_with_inlining` 10.38%, and `frame_push` 6.07%. An equivalent
workload that puts the initial values, literal condition/body, and `loop`
inside one named operation ran in 0.4930, 0.4864, and 0.4685 s (median
0.4864 s) and produced the same result. Separate top-level forms now compile
independently to preserve backtrace behavior, so the literal `loop`
specialization cannot span the condition and body forms; the named-body
variant compiles them together and uses that specialization. This identifies
the slowdown as a top-level form-boundary effect, not guarded inlining.
No runtime change was made: restoring cross-form specialization would need to
preserve the top-level backtrace semantics that motivated separate execution.
The follow-up (section 6) found that the larger cost was elsewhere: lists run
by `LOOP` were compiled without inlining, so every `dup`, `rot`, and `swap` in
the condition and body was a separate call. Inlining them brings the
top-level `loop` workload to 0.39 s without merging forms (the named-body
variant measured 0.49 s before the follow-up).

#### Final hardening checks

Focused C tests now cover the 32/33-item definition boundary, eight/nine
32-item calls at the 256-item cumulative budget, shared budget consumption
through nested expansions, the depth-six/depth-seven boundary, and direct
and mutual cycles. They verify generated instruction and trace counts, normal
execution when a limit prevents expansion, and guard fallback after rebinding
both expanded and unexpanded sites. The budget is for expanded source items,
not an absolute limit on generated instructions: eight flat 32-item calls
produce 264 instructions including their guards. Trace storage is bounded by
the emitted sites in these fixtures.

Active-frame GC stress deletes and recreates an inlined definition, then
re-enters the caller and rebuilds it four times while its original code is
still running. Collections retain that active version, reclaim intervening
inactive versions, and preserve captured definitions and trace programs/names
despite allocation churn. After the original frame returns, another collection
reclaims its old code.

This test exposed a real collector bug: code-only references were marked
during sweeping, after the transitive marking worklist had been drained.
Their child values could therefore be reclaimed. Code references are now
traced during marking, including the latest code and older versions used by
active frames, before any values are swept.

The initial six-workload optimized/generic repeat with telemetry disabled
verified every result (three runs; medians in seconds):

| Workload | Optimized | Generic |
| --- | ---: | ---: |
| `fib` | 0.9505 | 4.4385 |
| `loop` | 1.1920 | 4.1010 |
| `collatz` | 0.5906 | 4.4554 |
| `pipeline` | 0.8380 | 1.2202 |
| `calls` | 0.3770 | 1.5058 |
| `rebind` | 0.6238 | 1.2295 |

A temporary comparison binary was built with telemetry compiled out entirely
(the same compiler flags and GC fix). Alternating five runs of each binary
showed a disabled-path cost with the original per-guard global flag loads.
The interpreter now samples that flag once per run. Final five-run medians
after this change:

| Workload | Telemetry disabled | Telemetry compiled out |
| --- | ---: | ---: |
| `fib` | 0.9443 | 0.9259 |
| `loop` | 1.2268 | 1.2391 |
| `collatz` | 0.5725 | 0.5847 |
| `pipeline` | 0.8791 | 0.8426 |
| `calls` | 0.3671 | 0.3615 |
| `rebind` | 0.6317 | 0.6380 |

All outputs matched. Differences range from about -2.1% to +4.3%; timings
also varied between comparison rounds. This is not proof of zero telemetry
overhead, and further hot-loop work should retain the compiled-out comparison.
The temporary binary disabled telemetry at compilation, rather than setting
`BO_INLINE_STATS=0`, which still leaves runtime checks in the executable.

Validation commands:

```sh
make -C c
.venv/bin/python -m unittest tests.test_c_op_values \
  tests.test_c_op_specializations tests.test_debug tests.test_op_execution
make -C c test
env -u BO_INLINE_STATS -u BO_NO_OP_OPTIMIZATIONS \
  .venv/bin/python bench/compare/run.py --repeat 3 --compare-generic \
  --workload fib --workload loop --workload collatz --workload pipeline \
  --workload calls --workload rebind
```

The focused suite passed 88 tests; the differential target reported 557
snippets and zero mismatches. The C operation tests also passed in optimized
and generic modes with AddressSanitizer and UndefinedBehaviorSanitizer
(`-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer`,
`ASAN_OPTIONS=detect_leaks=0`, `UBSAN_OPTIONS=halt_on_error=1`). Leak detection
was disabled for the runtime's process-lifetime pools. The sanitizer build
emitted an existing `find_include` allocation-related compiler warning; neither
mode reported a sanitizer error.

The conservative inliner's planned reliability checks are now covered.
Keep the current eligibility and budgets. Budget tuning, removal of wrapper
specializations, and recovery of cross-form top-level loop specialization are
separate follow-ups requiring performance evidence and semantic tests.

### 5. Consider list-callback optimizations separately

There are 37 literal `(apply ... unit)` occurrences in the repository, but
that count alone does not establish a hot path. In `map`, the callback is a
runtime value (`(__itq) TOP apply`) and runs once per element, so ordinary
compile-time op inlining may not remove that dispatch. Profile representative
list workloads first. If callback dispatch is material, evaluate narrowly
scoped fast paths for `APPLY` on a one-element list and `UNIT`; also measure
`map`'s named-stack and `consr` work before optimizing the callback.

Runtime-built quotations such as `(dup *) {} map` (with `((apply) consl (unit) consr) ({}) PUSH`)
do not inherently evade
compile-time recognition: once a list value is compiled, it is still a list
definition. Any proposed pattern optimization should be based on measured
workloads rather than only source-text matching.

Measurement (section 6) showed that the dominant per-element cost in `map` and
`filter` was not callback dispatch but compilation: each element reaches the
callback as a fresh unit list, which `apply` compiled and ran once
(`pipeline` reported 501,031 code builds). Such lists of values are now pushed
directly, without code.

### 6. Follow-up: hot-path work after v0.7.1

Four changes, each measured and validated separately, in this order:

1. **Guards in the register loop.** `I_INLINE_GUARD` was cold, so each hit
   (21 million in `fib`) left the threaded loop and re-entered it. It now has
   a hot label, `H_GUARD`: when the captured definition is still on top of its
   stack (and the machine is not stepping or handling an error) it falls
   through to the inlined body; anything else leaves through the cold path,
   which makes the ordinary call as before. Hits are counted in both paths.
2. **Inlining in lists run by primitives.** `push_code`, used by `LOOP`,
   `IFTE`, `APPLY`, `catch`, `call`, and similar primitives, compiled without
   inlining. It now inlines; only `machine_run`, which runs a top-level form
   once, keeps ordinary calls, as before. The distinction was not a guarantee
   anyway: a list compiled with inlining kept that code for every later entry.
3. **Lists of values run without code.** `enter` pushes the elements of a
   list that holds no ops and has no code yet, instead of compiling it, unless
   the machine is stepping or handling an error. Such a list cannot fail or
   appear in a backtrace while it runs.
4. **Literal control flow inside inlined definitions.** The safety check
   rejected any non-empty nested list, which excluded `<`
   (`((swap -) (1) (0) ifte)`) and therefore most loop conditions. Nested lists
   are now accepted when they are the operands of a literal `ifte` or `loop`
   (wrapper or primitive with `()`) that `compile_list` turns into jumps; the
   operands are checked as code. The check passes the depth at which the
   definition will compile, so it accepts control flow only where jump
   compilation is available, and an inline site requires room below
   `INLINE_MAX_OPS` for the whole expansion. Other nested lists are still
   data and still block inlining.

Five-run medians in seconds (`run.py --repeat 5 --compare-generic`; telemetry
disabled; all results verified):

| Workload | v0.7.1 optimized | Follow-up optimized | Follow-up generic |
| --- | ---: | ---: | ---: |
| `fib` | 0.9443 | 0.5161 | 4.3451 |
| `loop` | 1.2268 | 0.3901 | 3.9827 |
| `collatz` | 0.5725 | 0.4653 | 4.3349 |
| `pipeline` | 0.8791 | 0.6887 | 1.1168 |
| `calls` | 0.3671 | 0.1783 | 1.4673 |
| `rebind` | 0.6317 | 0.5645 | 1.2377 |

Intermediate three-run medians after changes 1-3 were `fib` 0.73, `loop`
0.51, `collatz` 0.47, `pipeline` 0.70, `calls` 0.24, and `rebind` 0.58 s;
change 4 accounts for the rest of the `fib`, `loop`, and `calls` gains.
`pipeline` code builds fell from 501,031 to 1,027.

New coverage: optimized-versus-generic and C-versus-Python cases for
redefinition inside a loop body and condition, an error through an op inlined
into a `catch` body, a backtrace from an `EXCEPTION` handler through inlined
non-tail frames inside a loop body, lists of values run by `apply`, `APPLY`
on a named stack, and `@`, and inlined definitions holding `ifte` and `loop`
(including `ifte` removed while such code runs). C white-box checks pin that a
definition with a data list is not inlined while one with literal `ifte` is
(as jumps), and that control flow at the depth limit leaves the chain as
calls. A telemetry test checks that `map` and `filter` do not build code per
element.

Validation:

```sh
make -C c
.venv/bin/python -m unittest tests.test_c_op_values \
  tests.test_c_op_specializations tests.test_debug tests.test_op_execution \
  tests.test_bind
make -C c test
env -u BO_INLINE_STATS -u BO_NO_OP_OPTIMIZATIONS \
  .venv/bin/python bench/compare/run.py --repeat 5 --compare-generic \
  --workload fib --workload loop --workload collatz --workload pipeline \
  --workload calls --workload rebind
```

The focused suite passed 94 tests; the differential target reported 568
snippets and zero mismatches. The C operation tests passed in optimized and
generic modes under AddressSanitizer and UndefinedBehaviorSanitizer, with the
flags given in section 4.

Remaining candidates, each needing its own measurement and tests:

- Sites whose definition keeps changing (`rebind`: one fallback per round).
  The fallback clears the stack pointer and looks the op up again; it could
  reuse `ins->st` while that stack exists. A per-site miss counter could turn
  a guard that keeps failing into a plain call, or rebuild against the new
  definition.
- `inline_definition_safe` walks the whole definition tree at every site;
  caching the result per list and epoch would reduce compile time.
- Benchmark noise between runs is a few percent, similar to some reported
  differences. Counting `instructions:u` with `perf stat -r 10` alongside
  wall-clock times would make small comparisons more reliable.

### 7. Findings: the `bind` op and the wrapper table

**The library op remains useful, renamed `bind`.** Recursive Fibonacci of 32
with `(fib) TOP bind (fib) PUSH` (then called `inline`) ran in 0.31-0.32 s
against 0.50-0.52 s with the runtime inliner alone (three runs each). The
expanded program has no guards (5,645 guard hits against 28 million) and is
not limited by the runtime's item budget or depth. It also means something
different: it binds the definitions as they are when it runs, whereas the
runtime inliner must keep late binding. And it is the only way to remove calls
in the Python reference runtime, which has no automatic inlining.

The op was renamed because "inlining" usually names a transformation that
does not change what a program does (a hint in C; in Factor, redefining an
inline word recompiles its callers). The op's defining property is early
binding, as in PostScript's `bind`, which replaces operator names in a
procedure with their current values. "Inlining" now refers only to the
runtime's guarded transformation.

**Binding down to primitives is the fastest form; stopping at wrappers would
not help.** Two copies of the bound `fib` body, identical except that one
writes `() PICK`, `() ROLL`, `() SUB`, `() ADD`, and `() IFTE` and the other
`pick`, `roll`, `-`, `+`, and `ifte`:

| Runtime | Primitives | Wrappers |
| --- | ---: | ---: |
| C optimized, fib(32), 3 runs | 0.30-0.34 s | 0.33-0.35 s |
| C generic, fib(32), 3 runs | 2.15-2.19 s | 3.66-3.67 s |
| Python, fib(22), 2 runs | 1.18-1.20 s | 1.60-1.63 s |

The C runtime fuses `() PRIM` and `k () PICK`/`k () ROLL` into the same
instructions as the wrappers, without any guard, and the other runtimes save
a call per wrapper. The wrapper table measured below is faster than the
runtime's *guarded inlining of wrappers*, not than primitives written
directly. A flag making `bind` stop at wrappers would therefore only be worth
it to keep following redefinitions of wrappers such as `+`; if that need
arises, a list of ops to leave unexpanded would be more general.

**The wrapper specialization table cannot go yet.** A scratch build with
`wrapper_specialization` and `fold_literal_site` disabled, everything else
as in section 6, measured (three-run medians, seconds; guard hits from
`BO_INLINE_STATS`):

| Workload | Table on | Table off | Guard hits on → off |
| --- | ---: | ---: | ---: |
| `fib` | 0.51 | 0.75 | 28.2M → 67.0M |
| `loop` | 0.40 | 0.67 | 30.0M → 70.0M |
| `collatz` | 0.46 | 0.69 | 31.9M → 73.3M |
| `pipeline` | 0.68 | 0.71 | 3.7M → 8.1M |
| `calls` | 0.19 | 0.27 | 15.0M → 27.5M |
| `rebind` | 0.57 | 0.63 | 6.0M → 16.0M |

The table still provides three things the guarded inliner does not:

- One epoch check per code block instead of a guard per wrapper: without it,
  each `+`, `drop`, `pick`, and `roll` gets its own guard.
- Folding of a literal `k` into `k pick`/`k roll`. With `dup` written as
  `(0 pick)`, the `0` lies outside the inlined body of `pick`, behind the
  fence, so the site becomes a checked `() PICK` instead of `H_PICKK`.
- Tail `rec` as a jump (`H_REC0`): `REC` is not an inlinable primitive.

Prerequisites before trying again, each with its own tests:

1. Check one guard per inlined region. Inlined bodies hold only locked
   primitives and jump-compiled control flow, which cannot redefine an op,
   unless the current stack is itself a definition stack (`(inc) (inc) @`),
   where `() DROP` can pop a definition. A per-stack flag, like
   `invalidates_code`, could detect that case and keep per-site guards there.
2. Fuse literals across an inlined-body boundary, pushing the consumed
   literals back when the guard fails.
3. Keep the tail `rec` jump without the table.

Remove the table only when the table-off build is within noise of the current
one on these workloads.
