# Changelog

Versions follow [Semantic Versioning](https://semver.org/). While the major number is 0 the language is unstable: a minor bump may change the language, a patch bump only fixes or optimizes. The current version lives in the `VERSION` file (`NUMBER DATE`), which the C build and the Python REPL read for their banner and `--version`.

## Unreleased

- `include/constraint.bo` (see `doc/constraint.md`):
  - Added `conflict`, which explains a problem without a solution: it leaves a minimal set of requirements that cannot hold together, found by solving the problem again without each one in turn. Added `requirement` (`"name" (program) requirement`), which groups the constraints a program posts into one requirement with a name, and `requirements`, which lists them in order; a constraint posted outside `requirement` is its own requirement, named by the program that posted it. To rebuild the problem, the library now records each declaration and constraint as the program that posted it, and `problem` forgets them.
  - Added `minimize` and `maximize` (`( L E -- 0|1 )`): branch and bound over an expression, rebuilding the problem with a tighter bound after each solution.
  - Added `atmost` (`( L v n -- )`): at most `n` of the variables of `L` take the value `v`, with its own propagator. Scheduling 10 tasks in steps of capacity 2 took 7 s with a counting expression and takes 45 ms with `atmost`.
  - Fixed expressions that use other ops, such as the count `(A 1 = B 1 = +)`, being taken for linear expressions: running them on symbolic sums did not fail, so `=` compared two sums and the constraint became a constant, often always true, and was silently not enforced. An expression is now linear only if it holds numbers, variables, `+`, `-` and `*`; anything else goes to the generic propagator, as documented.
  - `alldiff` now has a doc comment, so it is listed in `doc/library.md`.
  - `examples/16-constraints.bo` shows counting, a conflict and an optimum.

## 0.8.2 (2026-12-07)

- Added `BO_NO_INLINE=1` to the C runtime: it turns off guarded inlining only, keeping the other specializations (`BO_NO_OP_OPTIMIZATIONS=1` still turns off both), and `bench/compare/run.py --compare-no-inline` compares the two modes. Documented in `doc/machine.md`.
- `doc/benchmarks.md` now has a table of the `bench/compare` microbenchmarks for the C runtime with and without inlining (and generic), Python/NumPy, and MATLAB: inlining makes loops and calls 3.3-5.2 times faster, within 1.1-1.35 times of CPython on scalar code.
- Cleaned up `bench/`: removed the archived native-JIT/AOT experiments (`bench/aot/`, `bench/EXECUTION_EXPERIMENTS.md`, `compare/jit.py`, `tiers.py`, `native_heavy.*`), which needed a runtime that no longer exists, the one-off `compare/migration.py` and `compare/micro.py` probes, the loose `bench/fib.bo`, `native.bo`, and `lists.bo` (covered by `bench/compare`), and the tests of the removed runners. They remain in the git history.

## 0.8.1 (2026-12-07)

- Optimization (in `bench/guarded_inlining.md`):
  - Fixed exponential compile time in the C runtime's guarded inlining: the eligibility check walked the whole definition tree at every call site, so a few wide definitions calling each other could stall compilation (a never-executed reference to a five-level tree of 30-call definitions took 6 s to compile; more levels or items, minutes). Each build now shares a budget of 1,024 definition visits among its checks (`INLINE_SAFETY_VISITS`); once spent, remaining sites stay ordinary calls. Existing code uses at most 146, so no current expansion changes, and run time is unchanged (identical `instructions:u` on all six `bench/compare` workloads). A C regression test bounds the compile time of a 32-wide, five-level tree.
  - Fixed a C-runtime inline guard that could run a stale definition: in the register loop, a guard read its stack from memory, but when that stack was the current one its length lived in a local not yet written back, so after `() DROP` popped the definition, `(() DROP inc) (inc) @` still ran it (`Stack-Error`) instead of reading the number below it as a variable (`(7 7)`). Such a guard is now checked in the cold path. No measurable cost. Optimized/generic and C/Python cases now cover each way a definition can change while the caller's code stays in place: a dynamic selector inside an inlined body, `@` with the definition stack current (including code compiled inside it), `DROP`, `CLEAR`, and `DELETE` through a named selector.
  - When a changed definition makes an inlined call fall back to an ordinary call, the C runtime now calls through the op's stack directly instead of looking the op up again: `rebind` (`bench/compare`, a million such fallbacks) runs 23.6% fewer cycles. `bench/guarded_inlining.md` also records why folding literals across inlined bodies and inlining definitions that read variables are not pursued (no measurable payoff).
  - The C runtime's guarded inlining now speculates that a definition will not change: an expanded definition gets no guard instruction until it changes. Its first change invalidates only the code that expanded it (each stack keeps the list, rebuilt at each garbage collection), a frame still running that code checks the expansion before entering it and calls the op by name, and the definition is guarded from then on. Inlined definitions almost never change in practice (no guard fallback in any example or benchmark but `09-numeric` and `rebind`): `fib`, `loop`, `collatz`, `pipeline`, and `calls` (`bench/compare`) run 7-15% fewer cycles, `rebind` 1.5%, the examples 3.6% fewer instructions. `BO_INLINE_STATS` reports the new paths (`sealed_sites`, `sealed_checks`, `sealed_fallbacks`, `volatile_defs`). Late binding, backtraces, tail calls, stepping, and the `trace` tool behave as before (new optimized/generic, C/Python, and white-box cases).
  - The C runtime resolves each selector once: an access to a named stack such as `(__itl) TOP` no longer converts the selector to a name, checks it, and looks it up every time. Each machine keeps a small table from selector list to stack, emptied after each garbage collection (which may reuse a list's address); whether the stack exists is still decided at each access, and invalid selectors fail every time. `pipeline` and `rebind` (`bench/compare`) run about 53% fewer cycles (0.65 s → 0.32 s, 0.56 s → 0.28 s), the examples 19.6% fewer instructions (`09-numeric` 45.6%, `16-constraints` 27.9%), none slower, with no measurable memory cost. The measurements, and those of fused `UNCONSQL`/`CONSQR` primitives as an alternative for `map`, are in `bench/guarded_inlining.md`.
  - The C runtime's guarded inlining no longer keeps out definitions that hold literal data lists: a list that is not an operand of a literal `ifte`/`loop` is pushed as it is, the same list as when the definition runs in its own frame, and runs, if ever, with late binding when something runs it. The exclusion came from the library `bind`, which rewrites nested lists, a concern that does not apply to the runtime inliner. No speedup on its own (most such lists are selectors for `TOP`, `PUSH`, and `POP`, which still keep definitions out); `bench/guarded_inlining.md` records why, and that making those three primitives inlinable would gain 0.5-4% for now. The `data` reason is gone from `BO_INLINE_REJECTS`.
  - The C runtime's guarded inlining now expands definitions that call the pure primitives `UNIT`, `CONSL`, `CONSR`, `UNCONSL`, `UNCONSR`, `TYPE`, and `UNITTYPE` (with any selector): they run in place, without the frame of a call to their wrapper. `pipeline` (`bench/compare`) runs 6.5% fewer cycles, the examples 5.9% fewer instructions overall (`10-dictionaries` 19.7%, `04-sorting` 7.4%), and calls kept out by a primitive fall by 68% over the examples; very short programs pay slightly more compilation (up to 0.4M instructions). Errors, backtraces, and selector behavior are unchanged, covered by new optimized/generic and C/Python cases.
  - The C runtime's guarded inlining no longer counts literal `ifte`/`loop` operands, which compile to jumps and add no frame, against its depth limit: `INLINE_MAX_DEPTH` (6) now bounds only definitions expanded inside one another, and a separate bound of 16 (`COMPILE_MAX_NEST`) limits nesting of compiled lists. A loop inside an inlined definition no longer exhausts the limit: `collatz` (`bench/compare`) runs 23.6% fewer cycles (0.46 s → 0.35 s), the other benchmarks are unchanged, and the examples have no depth-limited sites left (73 before).
  - `BO_INLINE_STATS` now reports why call sites stay ordinary calls: a `BO_INLINE_REJECTS` line gives, for each reason (`depth`, `room`, `recursive`, `budget`, `size`, `visits`, `nested_size`, `nested_depth`, `data`, `undefined`, `value`, `primitive`), the sites compiled and the calls they made; `BO_INLINE_STATS=2` adds one `BO_INLINE_REJECT` line per reason, op, and offending item, by calls. Nothing changes with telemetry off (3 instructions per ordinary call, cycles within noise). Findings recorded in `bench/guarded_inlining.md` (step 3): `collatz` makes 2.9M calls because of the depth limit (a depth of 8 cut its cycles by 24.5%), and list primitives (`UNCONSL`, `APPLY`, `CONSR`, `UNIT`) and data lists keep most of `pipeline`'s and the examples' rejected calls.
- Tested and rejected:
  - Skipping inline guards in hot code while no captured definition has changed: e.g. every guard in `fib` was skipped, but the extra state in the register loop made five of six benchmarks 1.6-9.4% slower in cycles. A guard's cost is its dispatch rather than its check, and how to build comparison binaries reliably.
  - add fused primitives (e.g., fusing `UNCONSR` and `APPLY`)
  - a user-level `COMPILE` (early binding plus locking, which the optimizer ignores today; real fusion needs specific compiler rewrite rules)
  - inlining locked definitions without guards: 5-19% fewer cycles on the benchmarks, but locking the library breaks programs that redefine library names (`rebind` redefines `round`).


## 0.8.0 (2026-12-07)

- Breaking: the library op `inline` in `include/optimization.bo` is now `bind` ( L -- L' ), with the same behavior: `(fib) TOP bind (fib) PUSH`. Its defining property is early binding (the copy keeps the definitions its ops have now, as PostScript's `bind` does), while "inlining" usually means a transformation that does not change what a program does, which is what the C runtime's guarded inlining is. Its private helpers are renamed to match (`__bind`, `__bindstep`, `__bindop`, `__binding`), and `tests/test_inline.py` is now `tests/test_bind.py`.

- The C runtime's guarded inlining reaches more code and costs less per call (five-run medians, `bench/compare`): recursive Fibonacci of 32 0.94 s → 0.52 s, the top-level counting `loop` 1.23 s → 0.39 s, `calls` 0.37 s → 0.18 s, `collatz` 0.57 s → 0.47 s, `pipeline` 0.88 s → 0.69 s. Behavior is unchanged: the C/Python differential suite reports no mismatches.
  - Inline guards whose definition is still current run in the register loop instead of leaving it for the cold path.
  - Lists run by primitives such as `LOOP`, `IFTE`, `APPLY` and `catch` are now compiled with inlining, like named-operation bodies; a top-level form, which runs once, still makes ordinary calls.
  - A list of values with no ops, such as the unit each element of `map` or `filter` reaches its callback as, is pushed directly instead of being compiled for a single run (`pipeline` built code 501,031 times, now 1,027).
  - Inlined definitions may contain literal `ifte` and `loop` whose operand lists compile to jumps, so ops such as `<` (`((swap -) (1) (0) ifte)`) are inlined; other nested lists are still data and keep a definition out.

- Documented the measurements, design and new coverage in `bench/guarded_inlining.md` (section 6), with optimized/generic, C/Python, white-box and telemetry tests for the new paths.

- Recorded in `bench/guarded_inlining.md` (section 7) why the library op `bind` stays (recursive Fibonacci of 32: 0.31 s with it, 0.50 s with the runtime inliner alone; it binds definitions early, and it is the only inliner the Python runtime has), that binding down to primitives is as fast as stopping at wrappers in the optimized C runtime and faster elsewhere (generic C 2.15 s vs 3.66 s; Python fib(22) 1.19 s vs 1.61 s), and why the C runtime's wrapper specialization table cannot go yet (without it the benchmarks run 4-68% slower, because each wrapper gets its own guard, `k pick`/`k roll` no longer fold, and tail `rec` is no longer a jump), with the prerequisites for removing it.


## 0.7.1 (2026-12-07)

- Added conservative guarded inlining for small, safe C-runtime named-operation bodies, with per-call-site definition checks, bounded expansion, and ordinary fallback after redefinition. Optimized/generic and C/Python regressions cover late binding, recursion, definition-stack execution, and expansion limits.

- Preserved observable backtraces through optimized literal `ifte` and `loop` code by recording logical frames, and kept top-level forms separate to avoid synthetic frames.

- Fixed GC tracing of captured definitions and logical-frame metadata to happen before sweeping, preserving their child values when only active or cached code references them. Added GC/code-cache stress tests for repeated rebuilds, deleted/recreated definitions, and reclamation of inactive old code.

- Added opt-in `BO_INLINE_STATS` telemetry for emitted sites, expanded items, guard outcomes, and code builds/rebuilds; sampled the flag once per interpreter run to reduce disabled-path overhead.

- Consolidated the guarded-inlining design, implementation plan, benchmark comparisons, and `perf` profiles in `bench/guarded_inlining.md`. Renamed the benchmark helper `STEP` to `BENCH-STEP` to avoid the primitive collision, and documented the top-level loop specialization regression and equivalent named-body timings.


## 0.7.0 (2026-12-06)

- The C runtime now specializes primitives called directly, as it does their wrappers, with no guard since they cannot change: `ADD`, `SUB`, `MUL`, `DIV`, `IDIV`, `EQUAL`, `DROP`, `PICK` and `ROLL` with the `()` selector run in the fast loop (a `()` and a small literal `k` written just before them fold into the operation), and literal `(c) (t) (e) () IFTE` and `(c) (b) () LOOP` compile to jumps. Code written with primitives, such as the output of an inliner, now runs as fast as code written with wrappers (recursive Fibonacci of 32 written with primitives: 2.24 s before, 0.42 s now; `bench/compare/fib.bo`).

- Added `inline` ( L -- L' ) in the new module `include/optimization.bo`, loaded by `std.bo`: a copy of a program with the current definitions of its ops written in their place, recursively, down to primitives, so `(fib) TOP inline (fib) PUSH` saves a call for every op `fib` uses (recursive Fibonacci of 32: 1.45 s before, 0.33 s inlined). Ops whose stack holds a number or nothing stay, as does an op met again inside its own expansion; nested lists are expanded as code, except selectors. The copy keeps the definitions it was made with.

- Breaking: the kernel stack `DIAGNOSTICS` is gone. It recorded every raised error, even one a `catch` handled, and nothing ever removed them, so a program that used `catch` routinely (as `isunit`, `isselector` and `constraint.bo`'s search did) made it grow without bound. Errors are values: `catch` and `call` hand them to their handler, and the `EXCEPTION` handler receives the ones nothing catches. A `call` whose body and cleanup both fail propagates the cleanup's error, as before; the body's error, which only `DIAGNOSTICS` kept, is lost. The Python `Machine.execute_result` takes the error of a failed run from the new `last_error` attribute.

- The kernel stack `EXCEPTION` now exists from the start, empty and unlocked, so `(EXCEPTION) EXISTS` is 1 and `lexicon` lists it, and `DELETE` refuses it with `Permission-Error`, as it refuses `ROOT`. Before, it existed only once a handler was pushed, and could be deleted.

- Documented the `EXCEPTION` handler for errors that nothing catches (`doc/errors.md`): it runs where the error happened, on the stack that was current, and the program then goes on after the op that failed.

- `isunit` and `isselector` no longer raise and catch an error to answer 0 for a value that is not a unit, which made every such call allocate and unwind an error (an `inline` of a recursive Fibonacci did it 36 times).


## 0.6.0 (2026-12-05)

- Breaking: primitives are now locked for good. `UNLOCK` on a primitive's stack, such as `(ADD) UNLOCK`, raises `Permission-Error`, so no definition can shadow a primitive any more (before, `(ADD) UNLOCK (+) (ADD) PUSH` made `1 2 +` call itself forever, and every library op built on `ADD` changed with it). Redefine the default-stack wrapper instead (`+`, `add`, `drop`, ...), which stays an ordinary definition. The C runtime no longer tracks primitive stacks as dependencies of its compiled specializations, since they cannot change.

- Breaking: `core.bo` no longer defines the wrappers `lock` and `unlock`. They act on the current stack, which cannot be locked, so `lock` could only raise `Permission-Error` (for example in `(1 2 lock) (abc) @`) and `unlock` could only do nothing, as for `DELETE`, which has no wrapper either. Name the stack instead: `(1 2) (abc) @ (abc) LOCK`.

- Chess example: added highlighting of from/to cells after a move, and improved bot (now it weighs trades properly).


## 0.5.1 (2026-12-04)

- The chess example (`examples/18-chess.bo`) can be played against the computer. `play` now takes the number of people who play: `2 play` is a game between two players, `1 play` a game against Bo, who plays Black and answers each of your moves (only the board after its answer is shown), and `0 play` shows Bo playing against itself to the end of the game. `bot-move` lets Bo play the next move in any game. What the game says, such as "Bo played e7 e5.", comes after the board. Bo is written in Bo: it tries each of its legal moves and what the opponent could win with its best answer (a capture, with a one-step exchange estimate, or a promotion), counts material in centipawns, plays a mate in one, scores a stalemate as a draw, prefers central squares, pawn advances and castling a little, and breaks ties with a pseudo-random number seeded from `now`. An answer takes about 0.15-0.4 s in the playground.

- Playground: a new prelude op, `clear-output` ( -- ), lets the next output replace what the program has shown so far, as the output of a new prompt line does; what is shown stays until the new output has loaded, so a picture drawn again changes in place without blinking. `0 play` in the chess example uses it to redraw one board after each of Bo's moves (a terminal still shows every board). `wasm/bo.mjs` provides it as the device `/dev/clear`, with the option `onClear`.

- Playground: stopping a stuck prompt line (the send button turns into a stop button after three seconds) still replaces the machine, but now clears that line's output, which nothing could go on from, and loads again the program the machine had loaded (an editor program that ran to its end, or a puzzle), so that its ops are back; a note says what happened. For example, stopping `0 play` in the chess example leaves the game's ops ready for a new `n play`. A stuck editor program keeps its output. `doc/planned-updates.md` describes stopping a run as an error instead, which would keep the machine.

- Playground: the frames of `display-html` get the page's accent colour as `var(--accent)`, besides `var(--sans)` and `var(--mono)`; the chess example's help uses it for its commands.


## 0.5.0 (2026-12-03)

- Replaced `on` in `include/control.bo` with `@` ( L S -- ... ), "run L at S": it evaluates the elements of L with the stack selected by S as the current stack, so numbers and lists land on S and ops run there; with `()` it is `apply`. It is now `L (S) PUSH (S) APPLY` without special cases, so `(ROOT)` reaches the root stack from inside another context (before, it ran L on the context's stack) and S may be the current stack itself (before, `Type-Error`).

- The breakpoint wrapper is now `breakpoint` (it was `@`), and `@if` is now `?breakpoint`, as `?dup`.

- Every primitive's default-stack wrapper now has its lowercase spelling, and primitives with a natural symbol keep the symbol too: `add`, `sub`, `mul`, `div`, `idiv`, `pow`, `equal`, `range`, `broadcast`, `reduce`, `fetch` and `store` join `+`, `-`, `*`, `/`, `//`, `^`, `=`, `::`, `.`, `..`, `->` and `<-`. Both are defined directly from the primitive (`(() ADD) (add) PUSH`), and the C runtime specializes `add`, `sub`, `mul`, `div`, `idiv` and `equal` as it does their symbols.

- New `doc/evaluation.md`: the current stack, which primitives change it, `@`, loading a file at a stack, errors, and idioms (updating a value in place, library ops on a named stack, isolating a computation, collecting results, data files, updating a family of stacks). `doc/language.md` links to it from a shorter "The current stack" section.

- The native prompt shows `% ` instead of `@ ` while a program is paused, since `@` is now an op.

- New practice puzzle, `examples/puzzles/11-weigh-the-shelves.bo`: define `weigh` ( S -- ), which replaces the parcels on a shelf with their total weight, using lowercase ops only, so that it must do its work at the shelf with `@` (where `depth` sees the shelf alone). `guess` checks it on test shelves of its own, checks that the default stack is left alone, and says when a definition was refused for using an uppercase primitive.

- Playground: a puzzle is loaded as the editor's program file (`editor.bo`), as an example is, so the private ops it defines (`__name`) are hidden from the stacks panel and the prompt; they were shown, since the puzzle ran as a prompt line. `wasm/bo.mjs` `eval(code, {file: name})` runs code as a source file (new export `bo_eval_file`), and the store's `setup` uses it.

- Every practice puzzle locks the ops it provides at the end of its file: `guess`, `hint` and `reveal`, plus `restart` (09, 10, 11) and `yard`, `shunt` and `depart` (10). The stacks panel then shows them as locked, apart from the stacks the player works on, and a definition pushed on one by accident raises `Permission-Error`. The hidden `puzzle.` stacks stay unlocked.

- Playground: the stacks panel shows the unlocked stacks before the locked ones (both by name, after the default stack), so the stacks the player works on come first and a puzzle's locked ops last.

- New practice puzzle, `examples/puzzles/10-shunting-yard.bo`: sort a train's wagons through a dead-end railway siding, a stack, with `shunt` and `depart`. The yard is drawn as HTML in the playground and as text elsewhere; its tracks are locked stacks that only those ops change.

- The playground is covered by a "Loading the playground…" spinner, and cannot be used, until its examples, puzzles and machine are ready. The examples and puzzles are fetched together, not one after the other, and the title's mascot is a 9 kB `playground/mascot.webp` (made from `images/mascot.png`) instead of the 500 kB original.


## 0.4.3 (2026-12-02)

- Removed `display` from `include/io.bo`: rich output is now the playground's own. A prelude, `playground/prelude.bo`, is loaded on every playground machine after the standard library (its ops count as library) and defines `display-html` ( H -- ), which shows the HTML string `H` in a frame of its own as `display` did, and `isplayground` ( -- 1 ). Other runtimes do not have them, so a program tests for them with `EXISTS` and writes plain text otherwise; playground-only ops can be added to the prelude. `wasm/bo.mjs` no longer defines any op: with `onDisplay` it only creates the device `/dev/html` that `display-html` writes to.

- The chess example defines `__display` ( L H -- ), which uses `display-html` where it exists and writes the text otherwise; its output is unchanged.

- Playground: a stepped Run is drawn every frame again (the stacks, the output and the panels), instead of at most every 250 ms; only the editor's marker of the line being run moves at most every 250 ms while the program runs, since placing it makes the browser lay out the whole page. With the stacks panel updated in place and the editor's private ops hidden, a Run of the chess example followed by a replay of Scholar's mate takes about 0.75 s.

- Playground: the mascot and title link to the website (bo-lang.org, in a new tab), and a footer links to the website, the docs, GitHub and the privacy notice.

- Playground on phones and tablets: the page no longer focuses the prompt or the editor by itself (on load, after a puzzle or an example is chosen, after Clear), which opened the keyboard over the page; on a phone, running a line closes the keyboard so that the result shows. On phones the prompt has less room around its buttons and a shorter placeholder ("Type some Bo, e.g. 1 2 +"), and on touch screens 16px text, so that iPhones do not zoom into it. A puzzle's goal wraps like ordinary text, code included.

- Playground: each stack's quick operations are on a row of their own under its name, at the right, still shown while the pointer is over the stack (always on touch screens), instead of covering the right end of its title bar. Named stacks also offer Top (`(s) TOP`, copy the top to the default stack) and Pop (`(s) POP`, move it there); Top is enabled on locked stacks and on library ops the program redefined, since it only reads them. Clicking a named stack's name runs its op, as typing the name at the prompt does (the name is underlined under the pointer).

- Playground: the grey hint beside a likely string also reads non-ASCII letters and symbols (accents, chess pieces), newlines and tabs (escaped as `\n` and `\t`), lists of strings, such as `("hi" "yo")`, and the strings inside mixed lists.

- Playground: a stack that has just appeared shows how it changed, as the others do: `1 +1`, with its items marked as new (it counts as having been empty; a library op the program has just redefined counts from the library's definitions). It showed no change before.

- Playground on tablets and other windows 900px wide or less: the editor, stacked with the page there, comes after the prompt and the stacks (before the footer) instead of above everything; "Show editor" scrolls to it. The guide works there as on phones: its arrows point up or down at their targets (they pointed sideways, off the screen, or at the editor's tab, hidden there), and with the editor closed its editor step points at the `+` menu, which opens it.

- Playground on phones: the guide ("Start here") points at each step's target too. Its card is a sheet along the bottom of the screen, so the target is scrolled above the sheet and the arrow stands below or above it, pointing up or down; it had no arrow on phones.


## 0.4.2 (2026-12-01)

- Added the `TIME` primitive `(k -- t)` (default-stack wrapper `time`): the current time in seconds from the wall clock (`0`, since the Unix epoch), a monotonic clock (`1`) or the process CPU time (`2`); another kind raises `Domain-Error`, a non-integer `Type-Error`.

- Added `include/time.bo`, loaded by `std.bo`: `walltime`, `now` and `cputime` read the three clocks, `since` ( t0 -- dt ) measures from a `now` reading, `tic`/`toc` are nestable timers (`toc` without `tic` raises `Stack-Error`), and `timeit` ( q n -- t ) returns the average seconds per run of `q` over `n` runs. New example `examples/17-timing.bo`.

- Playground (and Playground+, which uses the same page): commands that print a lot or change many stacks are much faster. While an action runs, the page is redrawn at most once per frame instead of after every state change and every line of output, and the stacks panel is rebuilt only when the stacks shown have changed. In a program with many stacks, a command printing ten lines went from about 1.1 s to about 0.2 s.

- Added `display` ( L H -- ) in `include/io.bo`: it shows the HTML string `H` where the host can render it, otherwise writes the string `L` (as the C and Python runtimes do). The playground renders each `display` in a sandboxed frame of its own, below the text printed before it: no scripts, forms, popups, navigation or meta refresh, and a content security policy that allows only inline styles and `data:` images and fonts, so a shared link cannot run code in the page or fetch anything. The frame fits its content and takes the page's text colour and font. In `wasm/bo.mjs`, the option `onDisplay(html)` enables it (a `/dev/html` device that `display` writes to; the build now exports `fflush`, so text printed before it comes first). The output panel is now updated incrementally, so the frames of earlier `display`s are not reloaded at each new line.

- Playground: the stacks panel is updated in place, drawing again only the stacks that changed, and while a program runs the page is redrawn at most every 250 ms instead of after every chunk of steps (laying out a page with many stacks each time cost more than running the program). A Run of the chess example followed by a replay of Scholar's mate went from about 19 s to about 3 s. A step, a pause or the end of a run is still drawn at once.

- Playground: the HTML of `display` is in the page's text font, with `code`, `pre`, `kbd` and `samp` in its monospace font (JetBrains Mono, which the frame's policy now lets it load from the playground itself); styles can use them as `var(--sans)` and `var(--mono)`. It was all in the monospace font.

- Syntax highlighting: a string that spans lines is highlighted as a string to its end in the playground's editor and JupyterLab (the shared CodeMirror mode) and in VS Code (the TextMate grammar); the lines after its first were highlighted as code.

- Playground: output drawn again no longer blinks. A prompt evaluation keeps the previous output in place until it prints something (it is cleared at the end if it prints nothing), and output with `display` frames replaces the previous one only once its frames have loaded. A chess move used to make the board disappear while the move was computed. The chess example now shows the board before the message when it refuses a move (as it does after a move), so that a refusal, too, swaps the board in place.

- Playground: the editor's program is loaded as a source file, `editor.bo`, as `bo program.bo` loads one, so its private ops (`__name`) are private: hidden in the stacks panel (the chess example showed 198 stacks, now 83) and not callable from the prompt, which stays outside any file like the REPL. Errors in it read `editor.bo:LINE` instead of `stdin:LINE`. In `wasm/bo.mjs`, `debug.load(code, {file: name})` loads a program as the source file `name` (the new export `bo_debug_load_file`).

- New example `examples/18-chess.bo` (in the playground picker as "Chess: play at the prompt, replay famous games"): a two-player chess game with the full rules, played at the prompt, and famous games to replay; loading it shows how to play (with `display`), and `untimed play` or `timed play` starts a game. `board` uses `display`, so the playground shows a table with coloured squares and large pieces, and a terminal the board as text. The players' clocks can be turned off with `untimed` and on with `timed`.


## 0.4.1 (2026-11-30)

- Added `on` in `include/control.bo`. It runs the list L with the stack selected by S as the current stack, as (S) APPLY does after pushing L onto S; with () it runs L on the current stack, like apply.

- Added the array constructors `fill` ( Q x -- T ), `zeros` ( Q -- T ), `ones` ( Q -- T ) and `eye` ( n -- M ) in `include/array.bo`. They accept any shape, including the scalar shape `()` and shapes with a zero dimension; `fill` raises `Type-Error` for a non-numeric `x`, and `eye` raises `Type-Error` for a non-integer `n` and `Domain-Error` for a negative one.

- Clarified the descriptions of `FETCH`/`->` and `STORE`/`<-`: `I` is a list of coordinates, one zero-based index per axis (`()` for a scalar array), not a linear index.


## 0.4.0 (2026-11-28)

- **Language breaking change:** `APPLY`, `IFTE`, `LOOP`, `CATCH` and `CALL` on a named stack run their programs with that stack as the *current stack*, the one `()` selects: `(1 2 +) (X) PUSH (X) APPLY` leaves `3` on `X`, as `(1 2 +) apply` does on the default stack, and every default-stack wrapper works on `X` meanwhile. When the programs end or an error unwinds them, the stack that was current is current again. Before, they only took their programs from the named stack and ran them on the default stack; `(X) POP apply` still does that.

- The default stack at top level is the stack of the new kernel op `ROOT`, so `(ROOT) PUSH` and `(ROOT) POP` reach it from inside a context. `ROOT`, the current stack and a stack that a running context returns to cannot be deleted or locked (`Permission-Error`).

- C runtime: the current stack is a pointer, so a selected primitive no longer swaps stack contents in and out.

- The language reference that Playground+ returns to agents may now be 16000 characters long (it was 15000), to fit the section on the current stack.


## 0.3.1 (2026-11-28)

- Playground: a library module loaded at the prompt (`"include/constraint.bo" require`) no longer fills the stack view. Its stacks count as library stacks, like those of the standard library: hidden and only counted, listed on demand, kept by clearing the stacks and stepped over by the "line + user ops" mode. Private ops (`__name`) are never shown nor counted, as `LEXICON` and the stack listings already left them out.

- Playground on phones (a narrow touch screen when the page loads): the prompt alone. The editor, the examples, "Write your own", fast run, the editor toggle and sharing are gone, and the guide skips them; puzzles stay. A shared link runs its program at the prompt, with its code shown below it (elsewhere it still only loads into the editor).

- Playground: a prompt run that has not ended after three seconds turns the send button into a stop button that replaces the machine. The only way out was the editor's "Restart machine", out of reach while the editor is closed. After a restart the user asked for (this button, "Restart machine", stopping a fast run) the status reads "ready", like after Abort, and no longer shows a red error.

- Playground on touch screens: the stack title bars no longer squeeze the name letter by letter ("default stack"); the quick operations wrap to a second row when there is no room.

- Playground editor: Abort and Restart can be pressed while a program runs. They were disabled until Stop had paused the program, so ending a run took two buttons. Stop is now called Pause, which is what it does (to inspect, then step or go on); during a fast run, which can only be ended by restarting the machine, it still reads Stop.


## 0.3.0 (2026-11-28)

- New module `include/constraint.bo`: constraint programming over finite domains, in plain Bo (not loaded by `std.bo`). Variables are ops with integer domains (`problem`, `setdomain`, `getdomain`); constraints relate expressions written as quotations (`#=`, `#\=`, `#<`, `#<=`, `#>`, `#>=`, `#in`, `alldiff`); `label` and `solutions` search with propagation and backtracking; `delay` runs a goal once its variables are bound; `consistent` tells whether a constraint was found impossible. 

- Guide: `doc/constraint.md`. 

- New example `16-constraints.bo` (map colouring, SEND + MORE = MONEY, the zebra puzzle) and extra examples `queens.bo` and `sudoku.bo`.

- New ops:
  - `branch ( b t e -- )` runs `t` or `e` on a truth value already on the stack (Joy's `branch`), where `ifte` runs its condition as a program; `when` and `unless` run a single program.
  - `pair ( a b -- L )` makes the two-element list `(a b)`.
  - `zipwith ( A B q -- C )` combines corresponding elements of two lists, as `map` does for one.
  - `group ( L -- G )` and `groupby ( L q -- G )` split a list into runs of consecutive equal elements, or of elements related by `q` (as in Haskell): `(1 1 2 1) group` gives `((1 1) (2) (1))`.
  - `circshift ( T n axis -- T' )` rotates an array along one zero-based axis, toward the start for a positive `n` as `rotate` does for lists (MATLAB's `circshift` goes the other way).
  - `numstr ( x -- S )` writes a number into a string as `emit` would print it, and `strnum ( S -- n )` reads a number literal back (`Domain-Error` for any other string).
  - `try ( .. T H -- .. )` is `catch` with a clean slate: if `T` fails, the default stack is put back as it was before `T` (with the values `T` took) and `H` runs with the error on top. `catch` still leaves `H` the stack as `T` left it, which is now documented.

- `rle.bo` and `life.bo` use the new ops: run-length encoding is `group` followed by a `map`, and the Game of Life works on a rank-two array with `circshift` and broadcasting.

- Fixed: in the Python runtime, `throw` with a private op as its kind (`(__Kind) throw` in a file) raised an error whose kind was the plain op of the same name, so the file could not catch it by comparing kinds; the C runtime already kept the private op.

- Fixed: `foreach`, `map`, `foldl`, `foldr`, `unfoldl` and `unfoldr` reported a value that is not a list as a `Stack-Error` from their own cleanup instead of the `Type-Error` it is, leaving part of their private state behind.

- New extra examples: `life.bo` (Conway's Game of Life, after Uiua), `rle.bo` (run-length encoding) and `fizzbuzz.bo`.

- `dedup` is now `unique`.

- `incr` moved from `examples/lib.bo` to the standard library (`include/dict.bo`), and `examples/lib.bo` is gone: the examples use only the standard library. Its exclusive `range` was not kept, as it would read like the inclusive `RANGE` primitive (`::`); the examples write ranges with `:` instead (`1 10 :` rather than `1 11 range`).

- `incr` raises `Type-Error` with the key as data when the key's top value is not a number, leaving the key as it was (it used to fail inside `ADD`). As documented now, the result becomes the key's only value, as with `set`.

- The callbacks of the iterating ops see the caller's stack right below their arguments, as in Joy and Factor: `0 (1 2 3) (apply +) foreach` leaves `6`, and
  `10 (1 2 3) (apply over + unit) map` leaves `10 (11 12 13)`. This holds for `foreach`, `map`, `filter`, `foldl`, `foldr`, `partition`, `sortby`, `unfoldl` and `unfoldr`, which now keep their own state on private stacks and clean it up after an error. `map` and `filter` take the top the callback leaves as its result; anything else it changes on the caller's stack stays changed. Code that reached values below the element by a fixed depth (such as `4 pick` in a `map` callback) must use the plain depth now (`over`).

- `filter` no longer builds a mask, which makes it several times faster. `foreach`, `map` and the folds are about 1.6 to 1.75 times slower on the C runtime, and `sort` about 1.3 times slower; the Python runtime is barely affected.

- The documented stack effect of `unfoldl` and `unfoldr` is `( L b stop step -- L' )`: they have always dropped the final seed.

- `showmatrix` and the extra examples `rule30.bo` and `primes-table.bo` use the caller's stack instead of named stacks as variables.

- `tagkey` marks an op in its key encoding with the byte `O` (it was `W`), so the names of generated keys that hold ops change.


## 0.2.0 (2026-11-27)

- **Language breaking change:** What Bo used to call a *word* is now an *op* throughout the language, the library and the documentation: numbers, lists and ops are the three kinds of values (`type` returns 0, 1 and 2), and a *selector* is `()` or a unit holding an op.

- `TEXT`/`text` is now `NAME`/`name`, and `WORD`/`word` is now `SELECTOR`/`selector`. Both now accept `()`, the default-stack selector, which is also the empty string, so the two convert into each other over every selector.

- `isword` is now `isselector`.

- The error location of an op that cannot run is now `(EXECUTE)` instead of `(WORD)`, as in `Existence-Error (EXECUTE) ((FOO))`.

- A source name that cannot be an op name is reported as `invalid op name`.

- `tagkey` rejects a `()` tag itself (`Type-Error` raised by `THROW`).

- New module `include/control.bo`: `dip`, `keep`, `bi` and `times`. They keep their state on private stacks and clean it up after an error.

- New module `include/string.bo`: `strsplit` (split at a separator string, or at whitespace with `()`) and `strjoin`.

- `include/list.bo`: `sum` and `product` (moved from `examples/lib.bo`), `sort`, `sortby` (stable merge sort with a comparison), `rotate`, `dedup` and `partition`.

- `include/math.bo`: `sqrt`. `include/io.bo`: `say` and `says` (moved from `examples/lib.bo`).

- `include/array.bo`: `table` (an outer product with any binary op) and `showmatrix` (print a rank-two array one row per line).

- Library descriptions say "string" for lists of character codes, instead of "text".

- `examples/extra/` holds additional, untested programs. The first ones are after examples of Uiua: palindrome, average, X matrix, acrostic, primes by a product table, quadratic formula and the Rule 30/90 cellular automata.

- `examples/lib.bo` keeps only `range` and `incr`. `05-wc.bo` counts words in `nwords`, so that it does not overwrite another stack.

- `doc/language.md` defines the terminology in one table (kinds and forms of values), renames its sections (*Ops as data*, *Private ops*, *Conversion between selectors and strings*) and clarifies that `(X) APPLY` consumes the top of `X`.

- All documentation, the READMEs and the playground use the new terms.

- The debugger state reports the next op as `next.op` (it was `next.word`), and the step mode `"words"` is now `"ops"`.

- Playground+ puzzle specs name the op to define in `op` (it was `word`), and briefs list ops in `ops` (it was `words`). The solving metrics count tokens and are named so (`meanTokensToSolve`, `tokensTyped`). `playground-plus/tools/migrate-word-to-op.mjs` migrates an existing database.

- The language reference that Playground+ returns to agents may now be 15000 characters long (it was 14000).

- The compiled instructions of the C runtime are `Instr` (kinds `I_*`), freeing the name `op` for Bo ops. The op value helpers, the Python `Op` class, `c/names.c`, `python/bo/names.py` and the test files follow the new names.


## 0.1.0 (2026-11-26)

- Python reference implementation in `python`.
- Native C runtime in `c`.
- Shared test corpus in `tests` and Python/C differential testing.
- Standard library implemented in Bo (`include`).
- Example programs in Bo (`examples`).
- Jupyter kernel (Python) and JupyterLab syntax highlighting (`jupyterlab`).
- VS Code extension in `vscode`.
- WebAssembly runtime (`wasm`) and interactive debugger, and breakpoints with stepping.
- Static browser playground and practice puzzles (`playground`).
- Playground+, a separate local application for agent-written puzzles (`playground-plus`).
- Documentation in `doc`.
- Python scripts (`tools`) for generation of grammar, default-stack adapters, docs.
- Benchmarks in `bench`. These include previous attempts to implement `JIT` and `AoT`
  (both deprecated because of the overhead underlying Bo's execution model).
- Bo mascot (Bobo) and playground screenshot in `images`.
- Makefile for building (described in `README.md`).
- MIT license. 
