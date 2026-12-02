# Planned updates

This list mixes implemented groundwork with possible future work; it is not a
release schedule.

## Implemented groundwork

- **Arrays**. Bo supports multidimensional arrays, broadcasting, reductions, and core linear
  algebra operations. Determinants, matrix inverses, and solving linear
  systems are possible extensions.
- **Process parallelism**. `PARALLEL` is implemented. Its process
  startup and data-transfer overhead can outweigh the work for smaller
  workloads; see the [array benchmarks](benchmarks.md#array-parallel-workloads).
- **Time**. The `TIME` primitive reads a wall-clock, a monotonic or a CPU-time
  clock in seconds; `include/time.bo` builds `walltime`, `now`, `cputime`,
  `since`, `tic`/`toc` and `timeit` on it.

## Possible future work

### Language

- **GPU backends**. Evaluate whether a GPU backend is worthwhile for array
  operations before choosing a design or implementation. The current CPU
  parallel benchmarks show limited benefit for the tested workloads and
  substantial overhead; performance depends on workload size and the cost of
  moving data to and from workers. See the [benchmark notes](benchmarks.md).
- **Asynchronous tasks**. Explore `ASYNC`/`AWAIT` after defining how tasks
  access stacks and op definitions, report errors, and handle cancellation.
- **Profiler**. Consider a simple profiler for Bo.
- **Filesystem operations**. Simple FS integration ops (e.g., `cwd`, `cd`, `mkdir`, `rmdir`,
  `cp`, `mv`, `rm`), as well as ops to handle absolute/relative paths and compose
  file/directory names. A general `system` operation remains an alternative to evaluate,
  with portability and execution semantics to resolve.
- **Modules and namespaces (low priority)**. Revisit whether a real module
  system would provide enough benefit over Bo's current convention of plain
  ops in one shared namespace. This is exploratory, not a commitment to implement one;
  see [open questions](open-questions.md).
- **More time ops**. `SLEEP` (pausing a program; it would have to avoid blocking
  the browser, which has no blocking sleep) and `utc` (splitting a `walltime`
  reading into calendar date and time, which can be derived in Bo; local time
  zones would need the runtime) were deferred when `TIME` was added.


### Playground

- **Draggable stack elements**, with movements translated to code.
  We could initially allow this only "within-stack" and only for the default stack.
  Such implementation would be a nice addition to the PG(+) puzzles.
  For instance, the system can suggest code that the user has to replicate by dragging 
  items on the stack, or vice versa.
- **Chunks sized by time**. A Run steps the program in chunks of a fixed number of ops
  (`RUN_CHUNK`), each a round trip between the page and the machine's worker. Sizing chunks by time
  instead (e.g. running for about 50 ms each) would keep the page as responsive whatever the ops
  cost, and make fewer round trips on long runs, while Pause would still answer within a chunk.
  It matters less now: the chess example followed by a replay of Scholar's mate (about 160 chunks)
  runs in about 0.75 s.

### Playground+

- **New puzzle kinds**. Implement `predict`, `fix`, `golf`, and `named-stack`
  (currently placeholders).

