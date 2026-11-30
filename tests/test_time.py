"""TIME and the time library: readings vary, so each runtime is checked for properties of them."""
import contextlib
import io
import subprocess
import tempfile
import unittest
from pathlib import Path

from python.bo.machine import Machine
from tests.diff_c import dump


ROOT = Path(__file__).resolve().parent.parent
C_BIN = ROOT / "c" / "bo"
LIBRARY = '"include/core.bo" () INCLUDE "include/std.bo" () INCLUDE '


class Time(unittest.TestCase):
    def check(self, source, expected):
        """Run source on both runtimes and compare the rendered default stack with expected."""
        machine = Machine()
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors):
            self.assertTrue(machine.execute(LIBRARY + source), errors.getvalue())
        self.assertEqual(" ".join(dump(value) for value in machine.data), expected, "python")
        if not C_BIN.exists():
            return
        with tempfile.TemporaryDirectory() as directory:
            stack_path = Path(directory) / "stack"
            result = subprocess.run(
                [str(C_BIN), "--bare", "--dump", str(stack_path), "-e", LIBRARY + source],
                cwd=ROOT, capture_output=True, text=True, timeout=30,
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(stack_path.read_text(encoding="utf-8").strip(), expected, "c")

    def test_clocks(self):
        self.check(
            "walltime 1.7e9 > "
            "now now swap - 0 >= "
            "cputime 0 >= "
            "cputime 1 1e3 : sum drop cputime swap - 0 >= "
            "0 () TIME isnumber 1 (C) PUSH (C) TIME (C) POP isnumber",
            "1 1 1 1 1 1",
        )

    def test_kind_is_checked(self):
        self.check(
            "(3 time) () catch 3 split drop (-1 time) () catch 3 split drop "
            "(0.5 time) () catch 3 split drop",
            "3 ((Domain-Error) (TIME) (3)) -1 ((Domain-Error) (TIME) (-1)) "
            "0.5 ((Type-Error) (TIME) (0.5))",
        )

    def test_tic_toc_nest(self):
        self.check(
            "tic 1 1e3 : sum drop tic toc toc over >= swap 0 >= "
            "now 1 1e3 : sum drop since 0 >=",
            "1 1 1",
        )

    def test_toc_without_tic(self):
        self.check("(toc) () catch 3 split drop", "() (Stack-Error) ((Stack-Error) (THROW) ())")

    def test_timeit(self):
        self.check(
            "10 (1 +) 100 timeit 0 >= "
            "((1 2) 0 timeit) () catch 3 split drop ((1 2) 1.5 timeit) () catch 3 split drop "
            "((oops) 3 timeit) () catch 1 split drop",
            "110 1 (1 2) (0) (Domain-Error) ((Domain-Error) (THROW) (0)) "
            "(1 2) (1.5) (Type-Error) ((Type-Error) (THROW) (1.5)) "
            "((Existence-Error))",
        )

    def test_timeit_cleans_up_after_an_error(self):
        machine = Machine()
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertTrue(machine.execute(LIBRARY + "((oops) 3 timeit) () catch drop"))
        private = {key[1][0][1]: items for key, items in machine.stacks.items()
                   if len(key[1]) == 1 and len(key[1][0]) == 3}
        for name in ("__timeit0", "__timeitn", "__timeitq"):
            self.assertEqual(private.get(name), [], name)


if __name__ == "__main__":
    unittest.main()
