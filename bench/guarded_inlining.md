# Guarded inlining in the C runtime

The C runtime expands small list definitions into the code of their callers
while keeping op lookup dynamic: definitions can change at any time, so each
expanded call is guarded and falls back to an ordinary named call when its
definition is no longer the one that was expanded. It is an optimization, not a
language change: the C runtime must behave as its generic mode and as the
Python reference runtime do, which the differential suites check.

This document describes the current state, the prioritized next steps, and
(in the appendix) the measurements that led here.

In brief, the remaining items not done are the larger, design-level items: 
APPLY of quotations only known at run time, and removing the wrapper table.

## Current state

### How it works

- **Where.** `build_code` compiles a list with inlining enabled when it is a
  named-operation body or a list run by a primitive (`push_code`: `LOOP`,
  `IFTE`, `APPLY`, `catch`, `call`, ...). A top-level form, run once by
  `machine_run`, makes ordinary calls. Stepping/debugging (`step_cold`) and
  active error handling (`handling`) use the ordinary path.
- **Speculation, then guards.** A non-empty definition that has not changed
  since it was first expanded is expanded with no guard instruction: the
  code records a `Region` (start, end, stack, expected definition, call
  site), and the stack is `sealed` and `invalidates_code`. Its first change
  (any hook that bumped the epoch for wrapper dependencies:
  `stack_changed`, `enter_context`, `leave_stack`) invalidates the code that
  expanded it, and only that code (`Stack.deps`, rebuilt by each collection;
  `CODE_INVALID`), and makes the stack `volatile`. Code compiled from then on
  precedes its expansions with an `I_INLINE_GUARD` holding the stack and the
  captured definition, which `L_GUARD` (or the cold path) compares with the
  stack's top by identity: on a match the body runs in place, otherwise the
  op is called by name and the frame resumes after the expansion, keeping
  tail-call behavior. Stale code, which includes a frame still running
  invalidated code and code run while the current stack is a dependency,
  stepping, or handling an error, runs in the cold path, and there checks
  each region it reaches (outermost first) the same way (`check_regions`),
  and while stepping or handling an error always calls. Empty definitions
  are always guarded. Checks are per call site, not per region: an earlier
  body could redefine an op expanded later.
- **Eligibility** (`inline_definition_safe`, `inline_body_safe`). A
  definition is expanded when its top value is a list whose items are
  numbers, lists, locked primitives from the specialization set, pure leaf
  primitives (`UNIT`, `CONSL`, `CONSR`, `UNCONSL`, `UNCONSR`, `TYPE`,
  `UNITTYPE`: they take and push values only, and run in place as ordinary
  calls without a frame), and definitions that are themselves eligible.
  Nested lists that are operands of a literal `ifte`/`loop` compile to jumps
  (and are checked as code); any other list is data, pushed as it is. Any
  other op keeps the whole definition out: unknown ops, variable reads (an op
  whose top value is not a list), and every other primitive, including ones
  that run code (`APPLY`, non-literal `IFTE`/`LOOP`, `REC`), change stacks or
  contexts (`PUSH`, `POP`, `@`), or look at the control stack (`BACKTRACE`,
  `BREAKPOINT`).
- **Limits.** At most 32 items per definition (`INLINE_DEF_MAX_ITEMS`),
  256 expanded items per build (`INLINE_TOTAL_MAX_ITEMS`), six definitions
  expanded inside one another (`INLINE_MAX_DEPTH`), nesting of compiled lists
  (expanded definitions plus literal `ifte`/`loop` operands, which add no
  frame) below 16 (`COMPILE_MAX_NEST`; deeper lists stay data), and 1,024
  definition visits per build for the eligibility checks
  (`INLINE_SAFETY_VISITS`; see next step 1). A definition
  already on the active expansion path, including the root list, is not
  expanded again, which stops direct and mutual recursion.
- **Observable behavior.** Expanded bodies record logical frames
  (`TraceFrame`) so `BACKTRACE`, error locations, and `EXCEPTION` handlers see
  the same frames as generic C and Python. Literal `ifte`/`loop` jump
  compilation does the same. Top-level forms run separately, so no synthetic
  program frame appears. Captured definitions and trace metadata are traced by
  the GC, including in older code versions still run by active frames.
- **Coexisting specializations.** The wrapper specialization table (epoch-
  guarded `+`, `drop`, `k pick`, tail `rec`, ...) and the unguarded
  primitive specializations stay; the inliner does not expand wrappers that
  the table handles. See "Wrapper table" in the appendix for why.
- **Telemetry.** `BO_INLINE_STATS=1` prints to stderr at exit a
  `BO_INLINE_STATS` line (emitted sites, expanded items, guard
  hits/fallbacks, code builds/rebuilds, sites expanded without a guard,
  region checks and fallbacks in stale code, definitions made volatile) and a `BO_INLINE_REJECTS` line: for
  each reason a candidate site (an op holding a list definition, not handled
  by the wrapper table) stayed an ordinary call, `sites/calls`, i.e. sites
  compiled and calls they then made. `BO_INLINE_STATS=2` adds one
  `BO_INLINE_REJECT` line per reason, op, and offending item, by calls. The
  flag is sampled once per run; sites are tagged only while it is on.
- **Early binding.** The library op `bind` (`include/optimization.bo`)
  remains: it binds definitions as they are when it runs, has no guards and no
  budget (fib(32): 0.31 s against 0.52 s with the runtime inliner alone), and
  is the only inliner the Python runtime has.

### Latest results

Five-run medians in seconds, telemetry disabled, all results verified
(`run.py --repeat 5 --compare-generic`). "0.8.0" is the release run;
"Current" adds next steps 1-3, 4.1-4.3, the selector cache, and speculative guard-free inlining, measured on a day when the machine ran
3-5% slower, generic mode included. Same-session `perf stat -r 5` A/Bs
against builds differing only in each change: the visit limit (step 1)
leaves `instructions:u` identical; the current-stack guard fix (step 2) and
rejection telemetry (step 3) are within run-to-run noise in cycles; the
depth split (step 4.1) cuts `collatz` by 23.6% and leaves the rest within
0.1%; leaf primitives (step 4.2) cut `pipeline` by 6.5% and leave the rest's
instructions identical; data lists (step 4.3) change no benchmark; the
selector cache cuts `pipeline` and `rebind` by about 53% (generic mode
benefits too); speculative inlining cuts 7-15% from all but `rebind`.

| Workload | Baseline (0.7.0) | 0.8.0 optimized | Current optimized | Current generic |
| --- | ---: | ---: | ---: | ---: |
| `fib` | 1.4235 | 0.5161 | 0.4625 | 4.6269 |
| `loop` | 1.1494 | 0.3901 | 0.3446 | 4.2070 |
| `collatz` | 1.2986 | 0.4653 | 0.2840 | 4.6169 |
| `pipeline` | 0.8485 | 0.6887 | 0.3128 | 0.8042 |
| `calls` | 0.4050 | 0.1783 | 0.1652 | 1.5310 |
| `rebind` | 0.6020 | 0.5645 | 0.2891 (0.22 with step 6) | 0.9807 |

With speculation, `fib` performs no guard checks (28 million before); what
guards cost was their dispatch and the folding they block, not the check
(next step 2).

### Validation

```sh
make -C c
.venv/bin/python -m unittest tests.test_c_op_values \
  tests.test_c_op_specializations tests.test_debug tests.test_op_execution \
  tests.test_bind
make -C c test   # C/Python differential suite
env -u BO_INLINE_STATS -u BO_NO_OP_OPTIMIZATIONS \
  .venv/bin/python bench/compare/run.py --repeat 5 --compare-generic \
  --workload fib --workload loop --workload collatz --workload pipeline \
  --workload calls --workload rebind
```

For changes to the interpreter loop, also run the C operation tests under
AddressSanitizer/UndefinedBehaviorSanitizer (`-O1 -g
-fsanitize=address,undefined -fno-omit-frame-pointer`,
`ASAN_OPTIONS=detect_leaks=0`, `UBSAN_OPTIONS=halt_on_error=1`), and for small
timing differences compare against a build with telemetry compiled out.
Profile with `perf record -e cycles:u` (`kernel.perf_event_paranoid=2`); set
`BO_HOME` when running binaries outside `c/`.

## Next steps

In priority order. Each needs its own measurement and tests; widen
eligibility only with tests for the runtime behavior involved.

### 1. Bound the eligibility check — done

`inline_definition_safe` walked the whole definition tree at every site, with
no memory of earlier results and no regard for the expansion budget, so the
work grew with the width of the tree raised to its depth. Compiling the
never-executed body `((0) (L5) () ifte 7)`, where `L0` is `(1 () DROP)` and
each `Lk` calls `Lk-1` 30 times, took 0.03 s with `L3`, 0.24 s with `L4`, and
6.1 s with `L5`; `perf` showed the time in `stack_lookup`, `val_equal`, and
GC triggered by the lookup keys `list_of1` allocates. With 32 items and depth
6 allowed, a short program could stall compilation for minutes.

Each build now shares a budget of 1,024 definition visits among its
eligibility checks; once it is spent, no further site in that build is
inlined and those sites stay ordinary calls. The largest use among the
benchmarks, examples, and test fixtures is 146 visits, so no current
expansion changes. A C test compiles a 32-wide, five-level tree that the
unbounded check needed about 9 s for, asserts that it takes under a second and
stays a call, and verifies the result.

Possible refinements, if eligibility widening makes the budget bind: remember
failures (and successes that did not depend on a cycle assumption) per build,
since a shared subtree is still walked once per path; and look stacks up
without allocating a key.

### 2. Guard-free hot code while expanded definitions are unchanged — tried, rejected

The idea: the runtime already compiles `ifte`/`loop` wrapper guards to `H_NOP`
because hot code runs only at its compile-time `epoch`; do the same for inline
guards with a separate `inline_epoch`, so that `rebind`-style redefinitions do
not force rebuilds. It was implemented and validated:

- a `Stack` flag set when the compiler captures a stack's definition behind a
  guard; `stack_changed`, `enter_context`, and `leave_stack` bumped
  `m->inline_epoch` for flagged stacks (deletion, reload, and restore already
  bump `m->epoch`, which makes code stale);
- on each entry to the register loop,
  `fresh = c->inline_epoch == m->inline_epoch && !d->inline_dep` (plus no
  stepping or error handling); the second term covers a current stack that is
  itself a definition stack, whose items the loop changes in locals;
- `L_GUARD` continued without a check when `fresh`.

All guards in `fib` and `calls` were skipped (`fib`: 28.2M skips, 0 checks),
and new cases for each way a definition can change without a rebuild passed;
removing the epoch bump, the flag, or the current-stack term each made them
fail. But a `perf stat -r 5` A/B against the same build with skipping disabled
showed it **slower** on five of six workloads (cycles: `fib` +9.4%, `calls`
+7.5%, `loop` +7.0%, `pipeline` +4.9%, `rebind` +1.6%; `collatz` -1.4%; cycle
variance about 0.2%). Even `rebind`, which checks its guards in both builds,
ran 2% more instructions: the extra live local in the threaded loop cost more
than the check it saved.

Conclusions:

- The identity check itself is nearly free (its stack line is cached and the
  branch predictable). What a guard costs is its dispatch, which a skipped
  guard still pays, and the folding and fusion it blocks (step 5).
- Removing the dispatch would require code without guard instructions, e.g.
  a second guard-free instruction sequence chosen at frame entry. With about
  28M guards in `fib` at a few cycles each, the gain is bounded at roughly
  5% there; not worth the complexity now.
- Small edits to the register loop move cycles by several percent through
  layout and register allocation alone. Judge them by a cycles A/B against a
  build differing only in that change, not by instruction counts or by
  wall-clock time across sessions.

The work found and fixed a real bug: `L_GUARD` read the guarded stack's top
from memory, but when that stack is the current one, the register loop holds
its length in a local and writes it back only when leaving. With `inc`
current, `(() DROP inc) (inc) @` ran the dropped definition (`Stack-Error`)
instead of reading the number below it as a variable (`(7 7)`). The guard now
leaves for the cold path, which writes the stack back first, when the guarded
stack is the current one (no measurable cost: cycles 0.2-3% lower, within
layout effects). The new late-binding cases stay as regressions.

### 3. Count why sites are not inlined — done

Each candidate site that stays a call records why: `depth`, `room`,
`recursive`, `budget`, `size` (checked at the site), and `visits`,
`nested_size`, `nested_depth`, `undefined`, `value`, `primitive`
(the first failure of the eligibility check, with the offending op for the
last three). The site's `I_SITE` carries the reason in `a` and, in detail
mode, its detail entry in `b` (both unused by sites, cleared if
`build_code` specializes the site); `site_slow` counts its calls. A test
triggers each main reason once and checks the exact sites and calls, that the
summary equals the sum of the details, and that output is otherwise
unchanged.

Cost with telemetry off: the first version counted calls in `run_loop`'s cold
path; though never taken, it cost 3-5% of cycles on `fib`, `loop`,
`collatz`, and `calls` (layout again, as in step 2). Counting in `site_slow`,
gated by the site's own tag and a cold helper, adds 3 instructions per
ordinary call (0.44% of `fib`'s instructions); cycle differences are within
run-to-run noise (with `-falign-functions=64`: `fib` +0.2% and +1.5% in two
rounds, `calls` -5% and 0%).

Findings (calls lost to each reason; `recursive` is mostly real recursion
such as `fib` itself, 7.0M calls, which inlining cannot remove):

| Workload | Main reasons, by calls |
| --- | --- |
| `collatz` | `depth` 2.9M (`roll`) |
| `pipeline` | `primitive` 2.2M (`APPLY` 1.0M, `UNCONSL` 0.7M, `CONSR` 0.3M, `UNIT` 0.2M); `data` 0.7M (`__next`, `__test`) |
| `rebind` | `data` 1.0M (`round`) |
| `fib`, `loop`, `calls` | nothing material besides `fib`'s recursion |
| `examples/*.bo` (all) | `primitive` 486K (`UNCONSL` 256K, `APPLY` 84K, `CONSR` 41K, `UNITTYPE` 31K, `UNIT` 29K); `recursive` 217K; `data` 52K; `depth` 11K; `value` 4K |

A scratch build with `INLINE_MAX_DEPTH` 8 removed every `depth` rejection
in `collatz` and cut its cycles by 24.5% (0.468 s to 0.356 s): the depth
counts control-flow nesting (loop body, `ifte` branch) as well as inlining,
so a loop inside an inlined definition reaches the limit quickly.

### 4. Widen eligibility, guided by step 3

In order of measured payoff; each with tests for the behavior involved.
Remaining: 4-5.

1. **Depth — done.** The depth limit counted every level of compiled
   nesting, so literal `ifte`/`loop` operands, which compile to jumps and add
   no frame, used up the six levels meant for expanded definitions.
   `INLINE_MAX_DEPTH` (6) now bounds only definitions expanded inside one
   another (`b->active_count - 1`), the same boundary as before for call
   chains; a separate `COMPILE_MAX_NEST` (16) bounds the nesting that gates
   jump compilation and fusion, in `compile_list` and in the eligibility
   check alike, and keeps the compiler's recursion bounded. Setting it to 6
   reproduces the old behavior exactly, which served as the A/B baseline:
   `collatz` -23.6% cycles (-25.4% instructions; 0.46 s to 0.35 s), the other
   five workloads within 0.1%. Over all examples, the 73 depth-limited sites
   (13.6K calls) are gone, with 1% more expanded sites (4,505 to 4,547) and
   items (10,106 to 10,214). C tests now check that control flow at the end
   of a six-definition chain compiles to jumps (it did not before) and the
   15/16-level boundary of `ifte` nested inside one definition.
2. **Pure primitives as leaves — done.** `UNIT`, `CONSL`, `CONSR`,
   `UNCONSL`, `UNCONSR`, `TYPE`, and `UNITTYPE` only take values and push
   values (or raise an error), with any selector: `call_native` makes a named
   selector's stack current only during the call. They may now appear in
   inlined bodies (`inline_leaf_primitives`), where they compile to ordinary
   calls (`I_SITE`, no guard: primitives are locked) and run in place without
   the wrapper's frame; errors take the same cold path as a failed
   register-loop specialization, so locations and backtraces are unchanged.
   `APPLY` runs code and stays out. A/B against the same build with the list
   empty: `pipeline` -6.5% cycles (-5.7% instructions; rejected primitive
   calls 2.2M to 1.0M, all `APPLY`); the other workloads identical in
   instructions. Over all examples: -5.9% instructions, rejected primitive
   calls -68% (487K to 155K), `10-dictionaries` -19.7%, `04-sorting` -7.4%,
   `16-constraints` -4.3%. Short programs pay for compiling the larger
   expansions: `15-breeze-hash` (7.2M instructions, 72 to 114 inlined sites
   run a few hundred times) +5.9%, `11-code-as-data` +1.8%, `18-chess`
   +1.5%, `07-numerals` +0.7% (0.1-0.4M instructions each). Tests: a C check
   that a definition using leaves is inlined with the leaves as calls (it
   fails without the list), and optimized/generic and C/Python cases for
   results, errors caught and seen by an `EXCEPTION` backtrace in a loop, and
   named and dynamic selectors. Remaining primitive rejections over the
   examples: `APPLY` 109K, `WRITE` 17K, `CLEAR` 8K, `IFTE` 7K (non-literal),
   `CALL` 4K, `RATIO` 3K. `RATIO` is pure and could join the list; the others
   do I/O, run code, or change a named stack.
3. **Data lists — done (an enabler, no gain on its own).** Why they were
   excluded: no recorded reason beyond the first design note ("preserve
   nested-list and selector behavior consistently with
   `include/optimization.bo`; do not accidentally treat data lists as
   code"). That concern belongs to `bind`, which *rewrites* programs and
   recurses into nested lists (except selectors), so a quotation such as
   `(inc)` in `(inc) map` would get `inc` early-bound: for `bind`, data
   versus code changes meaning. The runtime inliner never rewrites values: a
   literal list compiles to `I_PUSH` of the identical list, as when the body
   runs in its own frame, and whatever runs it later (`apply`, `map`, ...)
   compiles it then, with late binding. Nothing an eligible body may call
   runs a list (non-literal `ifte`/`loop`/`rec` reach `IFTE`/`LOOP`/`REC`
   through their wrappers and are rejected). So lists that are not
   literal-control-flow operands, including lists before such operands, are
   now data; control flow too deep for jumps still reports `nested_depth`,
   and the `data` reason is gone. Tests: the C check that a definition with a
   data list stays a call now expects it inlined; optimized/generic and
   C/Python cases cover data consumed by leaves, a quotation that escapes and
   runs later across a redefinition (late binding kept), lists before
   literal `ifte` operands, data in a loop body, and an error after a data
   push seen by an `EXCEPTION` backtrace.

   Result: benchmark instructions identical, examples +0.18% (compilation of
   slightly larger expansions). The `data` rejections of `__next`, `__test`,
   and `round` were selectors for `TOP`, `PUSH`, and `POP`, which now report
   as `primitive`: over the examples, `pipeline`, and `rebind`, rejected
   calls are `APPLY` 1.1M, `PUSH` 1.0M, `TOP` 0.74M, `recursive` 0.22M, then
   `WRITE` 17K and below.

   Measured option, not applied: `TOP`, `PUSH`, and `POP` as leaves. `TOP`
   only reads; `PUSH`/`POP` may change any stack, a definition included,
   which every later guard re-checks (that is why guards are per site), and
   `stack_changed` plus the cold path's `stale` recomputation already cover
   the wrapper table's dependencies. All suites pass with it (585 snippets,
   0 mismatches), but the gain is small: `rebind` -4.15% instructions (-3.8%
   cycles), `pipeline` -2.6% (-0.8% cycles), examples -0.5%, others
   unchanged. Each call still leaves the register loop, and `map`/`filter`
   remain dominated by `APPLY`.
4. **`APPLY` of a runtime quotation** (1.1M rejected calls; `map`'s
   `(__itq) TOP apply` per element, and the `apply` that unquotes each
   element in callbacks such as `(apply dup * unit)`): the list is only known
   at run time, so compile-time inlining cannot remove it. Measured on a
   scratch build (`1 200000 :` mapped with `dup *`, then summed), map's
   per-element cost was a constant 12K instructions, and selector resolution
   was 45% of it, not the frames (now fixed: see "Selector cache" below).
   Alternatives measured against the same `map`, in cycles: allowing `APPLY`
   as an ordinary call in inlined bodies -4.9%; fused primitives
   `UNCONSQL` (uncons giving the head itself, a `Type-Error` on an op head)
   and `CONSQR` (append a value), with a `mapq` whose callback is `(dup *)`,
   -6.6% before the selector cache and -17% after it. The fusion is mainly a
   language question: an op head must either run (then the primitive runs
   code, like `APPLY`) or be an error (a pure "unquote a value"), map's
   callback protocol changes (a parallel `mapq` family or a breaking
   change), and the Python runtime needs the primitives too. **Decision: no
   Q-versions** (they would break too much). A general user-level `COMPILE`
   was considered instead; see "Sealed definitions and COMPILE" below.
5. **Variable reads and unknown ops** as ordinary calls inside an expanded
   body — not pursued. Rechecked after speculative inlining: over all
   benchmarks and examples, the calls left outside expansions are genuine
   recursion (10.1M) and primitives (2.9M: `APPLY`, `PUSH`, `TOP`, I/O);
   variable reads account for 4K (0.03%). Not worth widening what an
   expansion may contain (it would need backtrace, error-location,
   current-stack, and stepping tests).

Add a variable-heavy and a list-operation benchmark alongside, so that
effects outside recursion and arithmetic show.

### Selector cache — done

Not an inlining change, found while measuring step 4.4: every access to a
named stack through a selector, such as `(__itl) TOP`, went through
`get_ref`, which converted the selector to its name (allocating a text list
and a buffer, checking every character, and trying to parse the name as a
number), then hashed it and compared keys. A literal selector is the same
immutable list on every iteration, so this repeated identical work: about
45% of `map`'s cycles.

Each machine now keeps a 1,024-entry direct-mapped table from selector list
(by address) to its `Stack` (`Machine.selector_cache`). A hit skips the
check and the lookup; whether the stack exists is still decided at each
access (a deleted stack keeps its `Stack`; `stack_existing` applies the same
rules as `stack_lookup`). A miss checks and looks up as before, without
creating a stack the access would not create, and only successful lookups
are kept, so invalid selectors fail every time. It is sound because a list's
contents never change and a machine never removes a `Stack` from its table;
the one hazard is address reuse after a collection frees a list, so the table
is emptied before its first use after any collection (`gc_count`). A first
version kept the `Stack` in a new `List` field: same speed, but every list
grew by 8 bytes, up to +10% peak memory (`10-dictionaries`); the table costs
16 KB per machine and no measurable memory.

A/B against the same build with hits disabled: `pipeline` -53.5% cycles
(0.645 s to 0.321 s), `rebind` -52.3% (0.564 s to 0.284 s), `fib`, `loop`,
`calls` within 0.2%, `collatz` -1.7%; examples -19.6% instructions in total
(`09-numeric` -45.6%, `16-constraints` -27.9%, `08-matrix` -23.8%,
`03-primes` -21.7%), none slower; peak memory within 0.8%. Tests: a C check
that one selector list used by two machines reaches each one's own stack,
that hits survive `DELETE` and re-creation, that the table is emptied after
a collection, and that every entry's stack has the selector's name (without
the emptying, that check failed: the collection had reused a cached list's
address); optimized/generic and C/Python cases for a cached selector across
nonexistence, creation, and deletion, invalid selectors failing each time,
and a counter on a named stack in a loop.

### Sealed definitions and COMPILE — analysis and prototype

The idea: `(unconsr apply) (unconsqr) COMPILE`, letting users make fusions
themselves. It splits into two different things:

- **Early binding plus a promise not to change.** `COMPILE` would bind the
  body now (as `bind`), define the op, and lock it, which can already be
  written `(unconsr apply) bind (unconsqr) PUSH (unconsqr) LOCK`. What is
  missing is in the runtime: it ignores locks. A locked definition still gets
  a guard per call and the same limits as any other, and `UNLOCK` or a reload
  does not invalidate code compiled from it. A `COMPILE` op could be a library
  convenience in `optimization.bo`; the work is making the optimizer use
  locks.
- **Real fusion cannot be general.** The fused primitives were faster
  because no intermediate unit is made and `APPLY` never runs on it.
  A generic `COMPILE` cannot remove that without knowing what the primitives
  mean: it takes specific rewrite rules in the compiler, e.g. compiling
  `() UNCONSL () APPLY` to one instruction that pushes a value head as it is
  and falls back to running an op head. Such rules need no new primitive and
  apply to existing code automatically (24 adjacent `uncons... apply` in the
  library and examples), though not to `map`, where the uncons (`__next`)
  and the `apply` (the callback) are in different definitions.

Prototype (scratch build, not applied): a locked definition is expanded with
no guard instruction at all, and its stack is marked `invalidates_code` so
`UNLOCK` bumps the epoch. A scratch primitive locked every public library
definition holding one list (224 after `std.bo`); the benchmark copies
called it after including `std.bo`. Cycles against the same locked library
with ordinary guards:

| Workload | Sealed | Sealed, no wrapper table | Guards, no wrapper table |
| --- | ---: | ---: | ---: |
| `fib` | -7.7% | +20% | +47% |
| `loop` | -16.4% | +33% | +64% |
| `collatz` | -19.4% | +33% | +73% |
| `pipeline` | -4.6% | +0.3% | +8% |
| `calls` | -8.3% | +14% | +34% |

- Without guard instructions, inlining gains 5-19%: unlike skipping a guard
  (step 2), removing it saves its dispatch.
- Sealing does not replace the wrapper table (folding `k pick`, tail `rec`
  as a jump, step 7).
- Locking the library is a language change: `rebind` failed with
  `Permission-Error (PUSH) ((round))`, because it redefines `round`, which
  `include/math.bo` defines. Nothing in the library is locked today.
- The prototype is an upper bound: a frame already running code compiled
  before an `UNLOCK` would go on running the old inlined body. A real version
  needs a check, in the cold path only, at the start of each unguarded region
  (stale frames run there, since the epoch changed).

Candidate that needs no language change, from these numbers: **speculative
guard-free inlining** (done: see the next section). Expand definitions without guard instructions while
their stacks have not changed since being expanded; mark those stacks
`invalidates_code`, and on their first change bump the epoch and mark them
volatile, so code is rebuilt with ordinary guards for them from then on
(`rebind`-style code pays one rebuild, then runs as today). Stale frames need
the cold-path region checks above. Locking, or a `COMPILE` that locks, would
then only matter as a language feature, not for speed. To measure before
building: how often library and program definitions change after their
first expansion (telemetry), and the cost of the rebuilds.

### Speculative guard-free inlining — done

Measured first: over all examples and benchmarks, inlined definitions
almost never change afterwards (guard fallbacks: 0 everywhere except
`09-numeric`, 1,000, and `rebind`, 1M). Implemented as described in "How it
works" above. Choices and findings:

- Invalidation had to be targeted. A first version bumped the global epoch on
  each first change: right per site, but `16-constraints` (the zebra
  puzzle's 40 variables, each defined once, expanded, and removed at the end)
  recompiled all code 40 times, 3,290 rebuilds instead of 913 and +38%
  instructions. Each stack now lists the code with regions on it (added by
  `build_code`, rebuilt from the surviving code after each collection, which
  is the only place code is freed); a first change sets those codes' epoch to
  `CODE_INVALID`, so the existing rebuild and `stale` checks apply to exactly
  them, with no new test in the interpreter loop. The global epoch is still
  bumped for wrapper-table dependencies.
- Empty definitions keep their guard. An empty body would start no region,
  and a guard after a call keeps it from being a tail call: making the
  library's `trace` marker (`__trace`, empty) guard-free turned `__tout` into
  a tail call, dropped the traced op's frame, and changed `trace`'s
  indentation (caught by the C/Python differential suite).
- A fallback from a region reports its call site in backtraces: the frame's
  `pc` is set past the instructions (`n + 1 + r`), where `n_backtrace` finds
  the region's `site`.
- `run_loop` is sensitive again: the region check first sat in its cold path,
  and even untaken it cost about 4% more instructions on `fib` (spills in
  the hot loop); passing the instruction index by address to a helper cost
  8%. The check is now a non-inlined `check_regions` taking the index by
  value, with one test of `stale` left in the loop. In code that still uses
  guards, `L_GUARD` reloads its telemetry flag from the stack (6% of
  `run_loop`'s instructions in an all-guarded build); with speculation,
  guards are rare.
- Stepping and error handling: stale code with regions makes ordinary
  calls there, as guards do. No test could observe the difference (every
  debugger mode switch bumps the epoch, and logical frames make an expanded
  call look like a real one); kept for parity with guards.

A/B against the same code with the speculation and the region checks
compiled out (equivalent to the previous build), cycles: `fib` -7.9%,
`loop` -13.8%, `collatz` -14.5%, `pipeline` -7.3%, `calls` -13.1%,
`rebind` -1.5%; examples -3.6% instructions in total (`03-primes` -8.8%,
`17-timing` -7.4%, `10-dictionaries` -5.9%), the worst +0.2%. Tests:
optimized/generic and C/Python cases for a nested region of which only the
inner definition changed while the frame runs, with and without an error
seen by an `EXCEPTION` backtrace (a non-tail one, which fails if the fallback
reported the region's first instruction), a region in tail position falling
back, and an empty definition at the end of a body; a C check that a first
change invalidates only the code that expanded the definition and does not
bump the epoch, that the rebuilt code guards it, that later changes
invalidate nothing, and that a collection rebuilds the lists; the white-box
limit tests now count expansions as guards plus regions. Removing the region
check, or the invalidation, fails 10 and 16 cases respectively.

### 5. Fold literals across the expanded-body boundary — not pursued

The idea: when a literal `k` from the caller precedes an expansion whose body
starts with `() PICK` or `() ROLL`, fold it into `H_PICKK`/`H_ROLLK` and push
it back on a fallback. It matters only without the wrapper table, which folds
`k pick`/`k roll` before expanding (`dup` = `(0 pick)` is already
`H_PICKK`). Counted with the table on, over all benchmarks and examples:
checked `PICK`/`ROLL` run 69 times in total, none right after a literal.
Revisit only together with step 7.

### 6. Cheaper fallbacks — done

A guard or region fallback cleared the site's stack and looked the op up
again, allocating a key and hashing and comparing the name each time. The
op's `Stack` can never change (stacks are never removed, and `site_slow`
treats a deleted one as a lookup that finds nothing would), so fallbacks now
call through it. `rebind` (1M fallbacks): -19% instructions, -23.6% cycles;
the other workloads' instructions are identical. A per-site miss counter
(turning a guard that keeps failing into a plain call) is not needed:
with speculation, a guard exists only for a definition that changed, and
`rebind` is now dominated by its own redefinitions.

### 7. Remove the wrapper specialization table

Only after step 5 and keeping the tail `rec` jump (`H_REC0`) without the
table, and only when a table-off build is within noise of the current one on
all workloads. Step 2 showed that the table's advantage is mostly fewer
dispatched instructions, not cheaper checks: without the table, each wrapper
adds a guard dispatch, which step 2 cannot remove.

### Deprioritized

Literal `loop` specialization across separate top-level forms: since lists
run by `LOOP` are inlined, the top-level `loop` workload (0.39 s) is faster
than the named-body variant that motivated it (0.49 s), and merging forms
would have to preserve top-level backtraces.

### Measurement

- Add a `perf stat -e instructions:u,cycles:u -r 10` option to `run.py`;
  wall-clock noise (2-4%) is similar to several of the differences being
  judged, and instruction counts alone can point the wrong way (step 2).
- Compare a change against a build that differs only in that change. To build
  a copy of `c/` elsewhere, give it the repository layout (`../VERSION`, and
  `include/` for `BO_HOME`): without `../VERSION`, `make` stops with "No rule
  to make target" and the old binary is silently compared with itself.
- Keep the telemetry-compiled-out comparison for hot-loop changes.

## Appendix: history and measurements

### Baseline (0.7.0, 2026-12-06)

`make -B -C c`; `cc` 15.2.0, `-O2 -g -Wall -Wextra -std=gnu11`; Linux
x86_64, Intel Xeon Platinum 8173M; three runs per workload.

| Workload | Min | Median | Max | Verified result |
| --- | ---: | ---: | ---: | ---: |
| `fib` | 1.3941 | 1.4235 | 1.4301 | 2178309 |
| `loop` | 1.1376 | 1.1494 | 1.1637 | 12499997500000 |
| `collatz` | 1.2859 | 1.2986 | 1.3065 | 2864311 |
| `pipeline` | 0.8392 | 0.8485 | 0.8507 | 1333353333400000 |
| `calls` | 0.4040 | 0.4050 | 0.4281 | 5000000 |
| `rebind` | 0.5907 | 0.6020 | 0.6198 | 3000000 |

`perf` on `fib`: `run_loop` 73.5%, `site_slow` 12.4%, `push_code` 8.0%,
`frame_push` 5.3% — frame and dispatch overhead rather than arithmetic.

### Conservative inliner (0.7.1)

Flat bodies of locked primitives and safe definitions only; named-operation
bodies only; guards in the cold path. Three-run medians: `fib` 0.92, `loop`
1.21, `collatz` 0.56, `pipeline` 0.82, `calls` 0.34, `rebind` 0.59 s. The
`loop` regression came from compiling top-level forms separately (to keep
backtraces identical to Python), which split the literal `loop` from its
operands.

Hardening covered the 32/33-item, 256-item, and depth-6/7 boundaries, direct
and mutual cycles, and GC with stale, rebuilt, and actively running code. It
exposed a collector bug: code-only references were marked during sweeping,
after the marking worklist had drained, so their children could be reclaimed;
code is now traced during marking. Telemetry was measured against a build
with it compiled out (differences -2.1% to +4.3%, within run-to-run noise)
after sampling its flag once per run instead of per guard.

### Hot-path follow-up (0.8.0)

Four changes, measured separately:

1. Guards in the register loop (`L_GUARD`) instead of the cold path.
2. Inlining in lists run by primitives (`push_code`).
3. Lists of values (no ops, no code yet) pushed directly instead of compiled
   for one run: `pipeline` code builds fell from 501,031 to 1,027. This, not
   callback dispatch, was the per-element cost of `map` and `filter`.
4. Literal `ifte`/`loop` inside inlined definitions, so ops such as `<`
   (`((swap -) (1) (0) ifte)`) and most loop conditions are inlined.

Changes 1-3 gave `fib` 0.73, `loop` 0.51, `calls` 0.24 s (three-run
medians); change 4 the rest of the gains shown in "Latest results".

### `bind` and the wrapper table

Binding down to primitives is the fastest form of `bind`; stopping at
wrappers would not help:

| Runtime | Primitives | Wrappers |
| --- | ---: | ---: |
| C optimized, fib(32), 3 runs | 0.30-0.34 s | 0.33-0.35 s |
| C generic, fib(32), 3 runs | 2.15-2.19 s | 3.66-3.67 s |
| Python, fib(22), 2 runs | 1.18-1.20 s | 1.60-1.63 s |

A build with `wrapper_specialization` and `fold_literal_site` disabled
(three-run medians):

| Workload | Table on | Table off | Guard hits on → off |
| --- | ---: | ---: | ---: |
| `fib` | 0.51 | 0.75 | 28.2M → 67.0M |
| `loop` | 0.40 | 0.67 | 30.0M → 70.0M |
| `collatz` | 0.46 | 0.69 | 31.9M → 73.3M |
| `pipeline` | 0.68 | 0.71 | 3.7M → 8.1M |
| `calls` | 0.19 | 0.27 | 15.0M → 27.5M |
| `rebind` | 0.57 | 0.63 | 6.0M → 16.0M |

The table gives one epoch check per code block instead of a guard per
wrapper, folds a literal `k` into `k pick`/`k roll`, and compiles tail `rec`
to a jump — hence next steps 5 and 7 (step 2 tried to reduce the cost of the
first and did not).
