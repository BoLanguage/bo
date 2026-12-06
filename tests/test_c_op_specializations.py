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
    def run_mode(self, source, generic):
        env = os.environ.copy()
        env.pop("BO_NO_OP_OPTIMIZATIONS", None)
        if generic:
            env["BO_NO_OP_OPTIMIZATIONS"] = "1"
        with tempfile.TemporaryDirectory() as directory:
            dump = Path(directory) / "stack"
            result = subprocess.run(
                [str(BINARY), "--dump", str(dump), "-e", source],
                cwd=ROOT, env=env, capture_output=True, text=True, timeout=30,
            )
            return result.returncode, result.stdout, result.stderr, dump.read_text()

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
