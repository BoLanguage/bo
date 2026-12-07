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
    def run_mode(self, source, generic, inline_stats=False, no_inline=False):
        env = os.environ.copy()
        env.pop("BO_NO_OP_OPTIMIZATIONS", None)
        env.pop("BO_INLINE_STATS", None)
        env.pop("BO_NO_INLINE", None)
        if generic:
            env["BO_NO_OP_OPTIMIZATIONS"] = "1"
        if no_inline:
            env["BO_NO_INLINE"] = "1"
        if inline_stats:
            env["BO_INLINE_STATS"] = str(int(inline_stats))
        with tempfile.TemporaryDirectory() as directory:
            dump = Path(directory) / "stack"
            result = subprocess.run(
                [str(BINARY), "--dump", str(dump), "-e", source],
                cwd=ROOT, env=env, capture_output=True, text=True, timeout=30,
            )
            return result.returncode, result.stdout, result.stderr, dump.read_text()

    def test_inline_telemetry_is_opt_in_and_counts_guard_outcomes(self):
        # f's call to succ is expanded without a guard until g redefines succ: the frame running
        # stale code checks it and makes the call; succ is volatile then, and guarded after
        source = (
            '"include/std.bo" () INCLUDE '
            '(1 +) (succ) PUSH (succ) (f) PUSH 2 f '
            '(2 () ADD) (+) PUSH 2 f 2 f '
            '(9) (h) PUSH (h drop) (k) PUSH k (8) (h) PUSH 2 f '
            '((3 () ADD) (succ) PUSH 4 succ) (g) PUSH g 2 f'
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
            "inline_sites", "guard_hits", "code_builds", "code_rebuilds",
            "sealed_sites", "sealed_checks", "sealed_fallbacks", "volatile_defs",
        ):
            with self.subTest(counter=name):
                self.assertGreater(int(counters[name]), 0)
        self.assertIn("guard_fallbacks", counters)

    def test_no_inline_keeps_results_and_expands_nothing(self):
        source = ('"include/std.bo" () INCLUDE '
                  '(1 +) (succ) PUSH (succ succ) (f) PUSH 0 (dup 100 <) (f) loop')
        inlined = self.run_mode(source, False, inline_stats=True)
        called = self.run_mode(source, False, inline_stats=True, no_inline=True)
        self.assertEqual(called[0], 0, called[2])
        self.assertEqual((inlined[1], inlined[3]), (called[1], called[3]))
        sites = []
        for result in (inlined, called):
            report = next(line for line in result[2].splitlines()
                          if line.startswith("BO_INLINE_STATS "))
            sites.append(int(dict(f.split("=", 1) for f in report.split()[1:])["inline_sites"]))
        self.assertGreater(sites[0], 0)
        self.assertEqual(sites[1], 0)

    def test_inline_telemetry_reports_why_sites_stay_calls(self):
        size = " ".join(["0"] * 33)
        source = (
            "5 (limit) PUSH (limit () ADD) (uses-var) PUSH "
            "(() DEPTH () DROP) (uses-prim) PUSH "
            "((0) (no-such-op) () () IFTE) (uses-undef) PUSH "
            "((1 2) () DROP) (uses-data) PUSH "
            f"({size} 33 () ROLL) (uses-size) PUSH "
            "((0) (self) () () IFTE) (self) PUSH "
            "(1 uses-var uses-prim uses-undef uses-data uses-size () DROP self) (caller) PUSH "
            "caller caller"
        )
        ordinary = self.run_mode(source, False)
        measured = self.run_mode(source, False, inline_stats=2)
        self.assertEqual(measured[0], 0, measured[2])
        self.assertEqual((ordinary[1], ordinary[3]), (measured[1], measured[3]))
        lines = measured[2].splitlines()
        summary = next(line for line in lines if line.startswith("BO_INLINE_REJECTS "))
        totals = {name: tuple(map(int, value.split("/")))
                  for name, value in (field.split("=") for field in summary.split()[1:])}
        details = {}
        for line in lines:
            if line.startswith("BO_INLINE_REJECT "):
                fields = dict(field.split("=", 1) for field in line.split()[1:])
                details[(fields["reason"], fields["site"], fields.get("item"))] = (
                    int(fields["sites"]), int(fields["calls"]))
        # caller's code is built once and run twice: one site, two calls each
        expected = {
            ("value", "uses-var", "limit"): (1, 2),
            ("primitive", "uses-prim", "DEPTH"): (1, 2),
            ("undefined", "uses-undef", "no-such-op"): (1, 2),
            ("size", "uses-size", None): (1, 2),
            # self is inlined into caller; the call inside it is never reached
            ("recursive", "self", None): (1, 0),
        }
        for key, counts in expected.items():
            with self.subTest(key=key):
                self.assertEqual(details.get(key), counts)
        # a data list is pushed as it is: it no longer keeps a definition out
        self.assertFalse([key for key in details if key[1] == "uses-data"])
        for reason, (sites, calls) in totals.items():
            with self.subTest(reason=reason):
                self.assertEqual(
                    (sites, calls),
                    tuple(map(sum, zip((0, 0), *(v for k, v in details.items() if k[0] == reason)))))
        brief = self.run_mode(source, False, inline_stats=True)
        self.assertIn("BO_INLINE_REJECTS ", brief[2])
        self.assertNotIn("BO_INLINE_REJECT ", brief[2])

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
            # Each change below leaves the caller's code in place (no epoch change), and its next call
            # must see the new definition, also when it changes while its stack is current (@): a guard
            # in the register loop must not read that stack before it is written back.
            "(1 +) (inc) PUSH (2 +) (inc) PUSH (DROP) (zap) PUSH (inc) (f) PUSH ((inc) zap f) (g) PUSH 0 f g",
            "(1 +) (inc) PUSH (inc) (f) PUSH 0 f (() DROP (5 +)) (inc) @ f",
            "7 (inc) PUSH (swap 1 + swap) (inc) PUSH (() DROP inc) (inc) @ (inc) SNAPSHOT",
            "7 (inc) PUSH (swap 1 + swap) (inc) PUSH ((inc () DROP inc) apply) (inc) @ (inc) SNAPSHOT",
            "(1 +) (inc) PUSH (2 +) (inc) PUSH (inc) (f) PUSH 0 f (inc) DROP f",
            "(1 +) (inc) PUSH (inc) (f) PUSH 0 f (inc) CLEAR (f) () catch",
            "(1 +) (inc) PUSH (inc) (f) PUSH 0 f (inc) DELETE (f) () catch",
            "(3) (limit) PUSH 0 (dup limit <) (1 + (5) (limit) PUSH) loop",
            '(1 +) (succ) PUSH ("x" succ) () catch',
            '((1) ("x" 1 + 0) (0) ifte 0) (bad) PUSH (bad 0) (f) PUSH '
            "(drop () BACKTRACE (TRACE) PUSH) (EXCEPTION) PUSH "
            "0 (dup 1 <) (f drop 1 +) loop (TRACE) POP",
            # Pure primitives (UNIT, CONSL, CONSR, UNCONSL, UNCONSR, TYPE, UNITTYPE) run in place in
            # inlined bodies: results, errors, backtraces, and selectors as when called through a frame.
            "(() UNIT () UNCONSL () CONSR () TYPE) (leaves) PUSH (leaves) (f) PUSH 7 f",
            "(() UNCONSL) (head) PUSH (head) (f) PUSH (() f) () catch (5 f) () catch",
            "(5 () UNCONSL 0) (bad) PUSH (bad 0) (f) PUSH (drop () BACKTRACE (TRACE) PUSH) (EXCEPTION) PUSH 0 (dup 1 <) (f drop 1 +) loop (TRACE) POP",
            "(1 2) (L) PUSH ((L) UNCONSL) (popl) PUSH (popl) (f) PUSH f (L) SNAPSHOT",
            "(1 2) (L) PUSH (UNCONSL) (unc) PUSH (unc) (f) PUSH (L) f (L) SNAPSHOT",
            # Data lists in inlined bodies are pushed as they are; what runs them later compiles them.
            "((1 2 3) () UNCONSL) (f) PUSH (f) (g) PUSH g",
            "(1 +) (inc) PUSH ((inc)) (q) PUSH (q) (f) PUSH 5 f apply (10 +) (inc) PUSH 5 f apply",
            "((9) (1) (11) (22) ifte) (h) PUSH (h) (f) PUSH f",
            "((1 2) () DROP) (d) PUSH 0 (dup 3 <) (d 1 +) loop",
            "((x y) 5 () UNCONSL) (bad) PUSH (bad 0) (f) PUSH (drop () BACKTRACE (TRACE) PUSH) (EXCEPTION) PUSH 0 (dup 1 <) (f drop 1 +) loop (TRACE) POP",
            # A selector is checked and looked up once: whether its stack exists is still decided each time,
            # and an invalid one fails every time.
            "((nosuch) EXISTS) (chk) PUSH chk 5 (nosuch) PUSH chk (nosuch) DELETE chk 6 (nosuch) PUSH chk (nosuch) SNAPSHOT",
            "((1) DEPTH) (bad) PUSH (bad) () catch (bad) () catch",
            "0 (n) PUSH 0 (dup 5 <) ((n) POP 1 + (n) PUSH 1 +) loop (n) TOP",
            # Definitions expanded without guards: a frame running code compiled before a change checks the
            # regions it reaches (outermost first) and calls the changed ones by name.
            "(1 +) (inc) PUSH (inc inc) (inc2) PUSH ((10 +) (inc) PUSH 0 inc2) (f) PUSH f",
            "(1 +) (inc) PUSH (inc inc) (inc2) PUSH ((x) (inc) PUSH 0 inc2) (f) PUSH (drop () BACKTRACE (TRACE) PUSH) (EXCEPTION) PUSH f (TRACE) POP",
            "(1 +) (inc) PUSH ((5 +) (inc) PUSH 0 inc) (f) PUSH f (x) (inc) PUSH (drop () BACKTRACE (TRACE) PUSH) (EXCEPTION) PUSH f (TRACE) POP",
            "() (mark) PUSH ((1) mark) (e) PUSH (() BACKTRACE e mark) (f) PUSH f",
            "(1 +) (inc) PUSH (inc inc 0 +) (inc2) PUSH ((x) (inc) PUSH 0 inc2 1 +) (f) PUSH (drop () BACKTRACE (TRACE) PUSH) (EXCEPTION) PUSH f 7 (TRACE) POP",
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
