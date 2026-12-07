# Benchmarks

Benchmark results depend on the machine, build, and workload; they are not language guarantees. The current C runtime executes compiled Bo operations, not generated machine code. See [the machine overview](machine.md) for the execution model.

## Cross-language microbenchmarks

Four small workloads written the same way in Bo ([`bench/compare/`](../bench/compare)), Python ([`py_bench.py`](../bench/compare/py_bench.py)), and MATLAB ([`matlab_bench.m`](../bench/compare/matlab_bench.m)), each checked against the same result:

- `loop`: sum of 0..4,999,999 with a counting loop;
- `fib`: recursive Fibonacci of 32 (about 7 million calls);
- `collatz`: total Collatz steps for n = 2..30,000 (nested loops, about 2.9 million steps);
- `pipeline`: sum of the even squares of 1..200,000 as range, map, filter, and fold.

Times in seconds (lower is better). Bo uses the C runtime with guarded inlining (the default) and with `BO_NO_INLINE=1`, which keeps all other specializations; the generic column (`BO_NO_OP_OPTIMIZATIONS=1`) turns off every specialization. The vectorized rows use NumPy arrays or MATLAB vector operations instead of a scalar loop.

| Workload | Bo, inlining | Bo, no inlining | Bo, generic | Python | MATLAB |
| --- | ---: | ---: | ---: | ---: | ---: |
| `loop` | 0.326 | 1.464 | 4.111 | 0.302 | 0.007 |
| `fib` | 0.461 | 1.507 | 4.492 | 0.343 | 0.094 |
| `collatz` | 0.280 | 1.455 | 4.448 | 0.263 | 0.047 |
| `pipeline` | 0.328 | 0.498 | 0.807 | 0.021 | 0.002 |
| `loop`, vectorized | | | | 0.008 | 0.030 |
| `pipeline`, vectorized | | | | 0.004 | 0.001 |

Two more Bo-only workloads exercise op calls and late binding: `calls` (five million calls through two named ops) and `rebind` (a definition replaced and restored three million times while a caller keeps calling it, so inlined code must fall back to ordinary calls).

| Workload | Bo, inlining | Bo, no inlining | Bo, generic |
| --- | ---: | ---: | ---: |
| `collatz-rec` (tail recursion) | 0.358 | 1.533 | 4.751 |
| `calls` | 0.144 | 0.498 | 1.460 |
| `rebind` | 0.196 | 0.377 | 0.931 |

Measured 2026-12-07 on Linux x86_64, Intel Xeon Platinum 8173M: Bo 0.8.1 built with `cc` 15.2.0 (`-O2`), CPython 3.12.14 with NumPy 2.5.4, MATLAB R2026b. Bo times are five-run medians of whole processes, including startup and loading `include/std.bo` (about 0.01 s); Python and MATLAB times are the best of three in-process runs, after warm-up for MATLAB's JIT compiler. The Bo `pipeline` builds each intermediate list, while the Python version streams through generators.

In short, guarded inlining makes the Bo C runtime 3.3-5.2 times faster on loops and calls (1.5 times on `pipeline`, where list operations dominate, and 1.9 times on `rebind`, where definitions keep changing). That brings scalar loops and recursion to within 1.1-1.35 times the CPython times, while `pipeline` is about 15 times slower than Python's generators. MATLAB's JIT compiler is 5-45 times faster than Bo on the scalar workloads, and vectorized NumPy and MATLAB code is faster still for array work. [`bench/guarded_inlining.md`](../bench/guarded_inlining.md) describes the inliner and how its results were measured.

To reproduce, from the repository root:

```sh
make -C c
.venv/bin/python bench/compare/run.py --repeat 5 --compare-no-inline --compare-generic
.venv/bin/python bench/compare/py_bench.py      # needs NumPy
cd bench/compare && matlab -batch matlab_bench
```

`run.py` checks each result; select workloads with `--workload` and compare builds by repeating `--binary`.

## Standard-library microbenchmarks

Run the Python reference microbenchmarks from the repository root:

```sh
.venv/bin/python -m bench.bench
```

They time a small set of standard-library workloads after loading `include/std.bo`. These are smoke-level timing samples, not a statistically rigorous performance suite.

## Array parallel workloads

The array benchmark compares explicit rank-one array work partitioned with `CHUNK`, `PARALLEL`, and `CONCAT` against sequential results. It includes elementwise broadcast, scalar reductions, dot products, and configurable local pipelines. The runner checks each result against its sequential counterpart before timing. Timings include process startup, library loading, input construction, worker startup, and result aggregation.

Build the C runtime and run the workloads from the repository root:

```sh
make -C c
python3 -m bench.array_parallel
```

Select workloads and their parameters with `--workloads`, `--sizes`,
`--chunks`, and `--depths`; for example:

```sh
python3 -m bench.array_parallel \
    --workloads sum-pipeline dot-pipeline \
    --sizes 2000000 --chunks 24 48 --depths 1 4 16 64
```

Parallel execution uses separate OS processes, so setup and data transfer can outweigh the work for small inputs. Compare multiple runs on an otherwise idle machine, and treat small differences cautiously.
