"""Compare specialized and generic C execution on operation edge cases."""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BINARY = ROOT / "c" / "bo"


@unittest.skipUnless(BINARY.exists(), "c/bo is not built")
class OperationSpecializations(unittest.TestCase):
    def run_mode(self, source, generic, inline_stats=False):
        env = os.environ.copy()
        env.pop("BO_NO_OP_OPTIMIZATIONS", None)
        env.pop("BO_INLINE_STATS", None)
        if generic:
            env["BO_NO_OP_OPTIMIZATIONS"] = "1"
        if inline_stats:
            env["BO_INLINE_STATS"] = "1"
        with tempfile.TemporaryDirectory() as directory:
            dump = Path(directory) / "stack"
            result = subprocess.run(
                [str(BINARY), "--dump", str(dump), "-e", source],
                cwd=ROOT, env=env, capture_output=True, text=True, timeout=30,
            )
            return result.returncode, result.stdout, result.stderr, dump.read_text()

    def test_inline_telemetry_is_opt_in_and_counts_guard_outcomes(self):
        source = (
            '"include/std.bo" () INCLUDE '
            '(1 +) (succ) PUSH (succ) (f) PUSH 2 f '
            '(2 () ADD) (+) PUSH 2 f '
            '((3 () ADD) (succ) PUSH 4 succ) (g) PUSH g'
        )
        ordinary = self.run_mode(source, False)
        self.assertNotIn("BO_INLINE_STATS", ordinary[2])

        measured = self.run_mode(source, False, inline_stats=True)
        self.assertEqual(measured[0], 0, measured[2])
        self.assertEqual((ordinary[0], ordinary[1], ordinary[3]),
                         (measured[0], measured[1], measured[3]))
        report = next(
            (line for line in measured[2].splitlines()
             if line.startswith("BO_INLINE_STATS ")),
            None,
        )
        self.assertIsNotNone(report, measured[2])
        counters = dict(field.split("=", 1) for field in report.split()[1:])
        for name in (
            "inline_sites", "guard_hits", "guard_fallbacks",
            "code_builds", "code_rebuilds",
        ):
            with self.subTest(counter=name):
                self.assertGreater(int(counters[name]), 0)

    def test_value_lists_run_by_map_are_not_compiled(self):
        builds = []
        for count in (10, 200):
            source = (
                '"include/std.bo" () INCLUDE '
                f"1 {count} : (apply dup * unit) map (apply 2 mod 0 =) filter"
            )
            returncode, _, stderr, _ = self.run_mode(source, False, inline_stats=True)
            self.assertEqual(returncode, 0, stderr)
            report = next(line for line in stderr.splitlines()
                          if line.startswith("BO_INLINE_STATS "))
            counters = dict(field.split("=", 1) for field in report.split()[1:])
            builds.append(int(counters["code_builds"]))
        self.assertEqual(builds[0], builds[1])

    def test_specialized_execution_matches_generic(self):
        prefix = '"include/std.bo" () INCLUDE '
        cases = []
        for op in ("drop", "+", "-", "*", "/", "//", "=", "pick", "roll"):
            operands = "4 0" if op in ("pick", "roll") else "4 2"
            cases.extend((
                f"({operands} {op}) (CHECK) PUSH CHECK",
                f"((99) ({op}) PUSH) (CHANGE) PUSH (CHANGE {operands} {op}) (CHECK) PUSH CHECK",
            ))
        for source in (
            # Named ops keep late binding before calls, between calls, and at nested call sites.
            "(1) (X) PUSH (2) (X) PUSH X",
            "(1) (N) PUSH ((2) (N) PUSH N) (O) PUSH O",
            "(1 (2) (X) PUSH) (X) PUSH X X",
            "(1 +) (succ) PUSH (succ) (f) PUSH 2 f",
            "(1 +) (succ) PUSH ((2 +) (succ) PUSH 3 succ) (f) PUSH f",
            # Direct and mutual recursion must not be changed by compilation.
            "((dup 0 =) (drop 0) (dup 1 - A) ifte) (A) PUSH 5 A",
            "((dup 0 =) (drop 0) (dup 1 - B) ifte) (A) PUSH "
            "((dup 0 =) (drop 0) (dup 1 - A) ifte) (B) PUSH 5 A",
            "((1) (() BACKTRACE) () ifte) (inside-ifte) PUSH inside-ifte",
            "((1) (() BACKTRACE) () ifte 5) (inside-ifte) PUSH inside-ifte",
            "((1) ((1) (() BACKTRACE) () ifte) (5) ifte 99) "
            "(inside-nested-ifte) PUSH inside-nested-ifte",
            "1 (dup) (() BACKTRACE (TRACE) PUSH 0) loop (TRACE) POP",
            "((dup 0 >) (() BACKTRACE (TRACE) PUSH 1 -) loop 42) (f) PUSH "
            "2 f (TRACE) POP",
            # Run an op while its definition stack is also the current data stack.
            "7 (inc) PUSH (swap 1 + swap) (inc) PUSH "
            "(inc) (inc) @ (inc) POP (inc) POP",
            # Lists run by loop, catch and apply inline too, keeping late binding and frames.
            "(1 +) (succ) PUSH 0 (dup 5 <) (succ (2 +) (succ) PUSH) loop",
            "(3) (limit) PUSH 0 (dup limit <) (1 + (5) (limit) PUSH) loop",
            '(1 +) (succ) PUSH ("x" succ) () catch',
            '((1) ("x" 1 + 0) (0) ifte 0) (bad) PUSH (bad 0) (f) PUSH '
            "(drop () BACKTRACE (TRACE) PUSH) (EXCEPTION) PUSH "
            "0 (dup 1 <) (f drop 1 +) loop (TRACE) POP",
            # Lists of values run without code, on the current stack.
            '(1 2 3) apply (4 (5 6) "ab") apply () apply',
            "5 (X) PUSH (6 7) (X) APPLY (X) SNAPSHOT",
            "(8 9) (Y) @ (Y) SNAPSHOT",
            # Inlined definitions may hold literal control flow compiled to jumps.
            "((ifte) POP drop) (CHANGE) PUSH ((1) (11) (22) ifte) (choose) PUSH "
            "(CHANGE choose) (CHECK) PUSH (CHECK) () catch",
            '((1) ("x" 1 +) (0) ifte) (bad) PUSH (bad) (f) PUSH (f) () catch',
            "(0 (dup 3 <) (1 +) loop) (count3) PUSH (count3 count3 +) (f) PUSH f",
            "(2 <) (small) PUSH ((dup small) (1 +) (2 -) ifte) (step) PUSH 0 step 5 step",
            "(drop) () catch", "(1 +) () catch", '(1 "x" +) () catch',
            '(1 "x" -) () catch', '(1 "x" *) () catch',
            '(1 "x" /) () catch', '(1 "x" //) () catch',
            "(0 0 /) () catch", "(0 0 //) () catch",
            "(1e308 1e308 *) () catch", "(1e308 1e308 +) () catch",
            "((1 2) (1 2) =) (CHECK) PUSH CHECK",
            "(0 pick) () catch", "(0 roll) () catch",
            "(1 -1 pick) () catch", "(1 -1 roll) () catch",
            "(1 0.5 pick) () catch", "(1 0.5 roll) () catch",
            "(1 63 pick) () catch", "(1 64 pick) () catch",
            "(1 63 roll) () catch", "(1 64 roll) () catch",
            "((1) (11) (22) ifte) (CHECK) PUSH CHECK",
            "((0) (11) (22) ifte) (CHECK) PUSH CHECK",
            "((() (11) (22) ifte) () catch) (CHECK) PUSH CHECK",
            '((("bad") (11) (22) ifte) () catch) (CHECK) PUSH CHECK',
            "(((1) (0) (1) ifte) (11) (22) ifte) (CHECK) PUSH CHECK",
            "((ifte) POP drop) (CHANGE) PUSH "
            "(CHANGE (1) (11) (22) ifte) (CHECK) PUSH (CHECK) () catch",
            "((1) (11) (22) () IFTE) (CHECK) PUSH CHECK",
        ):
            cases.append(source)
        # primitives called directly: only the () selector takes the fast path, folded into the
        # operation when it is written just before it, and checked at run time otherwise
        apart = "0 () PICK () DROP"  # a () that is not the literal just before the primitive
        for primitive in ("ADD", "SUB", "MUL", "DIV", "IDIV", "EQUAL"):
            cases.extend((
                f"(7 2 () {primitive}) (CHECK) PUSH CHECK",
                f"(7 2 () {apart} {primitive}) (CHECK) PUSH CHECK",
                f'((1 "x" () {primitive}) () catch) (CHECK) PUSH CHECK',
                f'((1 "x" () {apart} {primitive}) () catch) (CHECK) PUSH CHECK',
                f"((2 () {primitive}) () catch) (CHECK) PUSH CHECK",
                f"((2 () {apart} {primitive}) () catch) (CHECK) PUSH CHECK",
                f"((7 2 (1) {primitive}) () catch) (CHECK) PUSH CHECK",
                f"(1 (X) PUSH 7 (X) PUSH 9 2 (X) {primitive} (X) SNAPSHOT) (CHECK) PUSH CHECK",
            ))
        for source in (
            "((1e308 1e308 () MUL) () catch) (CHECK) PUSH CHECK",
            f"((1e308 1e308 () {apart} MUL) () catch) (CHECK) PUSH CHECK",
            "((1 0 () DIV) () catch) (CHECK) PUSH CHECK",
            f"((1 0 () {apart} DIV) () catch) (CHECK) PUSH CHECK",
            "((0 0 () IDIV) () catch) (CHECK) PUSH CHECK",
            "(((1 2) (1 2) () EQUAL) (3 (1 2) () EQUAL)) (CHECK) PUSH CHECK",
            "(5 () DROP) (CHECK) PUSH CHECK",
            f"(5 () {apart} DROP) (CHECK) PUSH CHECK",
            "((() DROP) () catch) (CHECK) PUSH CHECK",
            "(1 (X) PUSH 5 (X) DROP (X) SNAPSHOT) (CHECK) PUSH CHECK",
            "(10 20 30 2 () PICK 1 () ROLL 0 () PICK 0 () ROLL) (CHECK) PUSH CHECK",
            "(10 20 30 1 1 () ADD () PICK 1 1 () ADD () ROLL) (CHECK) PUSH CHECK",
            f"(10 20 30 2 () {apart} PICK 1 () {apart} ROLL) (CHECK) PUSH CHECK",
            "(10 20 30 2 () ROLL) (CHECK) PUSH CHECK",
            "((10 1 () PICK) () catch) (CHECK) PUSH CHECK",
            "((10 1 () ROLL) () catch) (CHECK) PUSH CHECK",
            "((10 0 1 () ADD () PICK) () catch) (CHECK) PUSH CHECK",
            "((10 -1 () PICK) () catch) (CHECK) PUSH CHECK",
            "((10 0.5 () ROLL) () catch) (CHECK) PUSH CHECK",
            "((10 0.5 0 () ADD () ROLL) () catch) (CHECK) PUSH CHECK",
            "((1 64 () PICK) () catch) (CHECK) PUSH CHECK",
            "((10 (0) () PICK) () catch) (CHECK) PUSH CHECK",
            "((0 () PICK) () catch) (CHECK) PUSH CHECK",
            "(1 (X) PUSH 2 (X) PUSH 0 (X) PUSH (X) PICK (X) SNAPSHOT) (CHECK) PUSH CHECK",
            "((0) (11) (22) () IFTE) (CHECK) PUSH CHECK",
            "((((1 2)) (11) (22) () IFTE) () catch) (CHECK) PUSH CHECK",
            "(((1) (11) (22) (X) IFTE) () catch) (CHECK) PUSH CHECK",
            "(0 (0 () PICK 5 1 () ROLL () SUB) (1 () ADD) () LOOP) (CHECK) PUSH CHECK",
            "((0 (0 () PICK) (1 () ADD) () LOOP) () catch) (CHECK) PUSH CHECK",
        ):
            cases.append(source)
        for source in cases:
            with self.subTest(source=source):
                optimized = self.run_mode(prefix + source, False)
                generic = self.run_mode(prefix + source, True)
                self.assertEqual(optimized, generic)


if __name__ == "__main__":
    unittest.main()
