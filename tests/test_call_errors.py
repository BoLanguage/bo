import contextlib
import io
import unittest

from python.bo.machine import Machine
from python.bo.values import Op, from_str


def run(code):
    machine = Machine()
    with contextlib.redirect_stderr(io.StringIO()):
        assert machine.include_file("include/core.bo") and machine.include_file("include/std.bo")
        assert machine.execute(code)
    return machine.data


class CallAndErrors(unittest.TestCase):
    def test_call_order_and_results(self):
        self.assertEqual(run("(1) (2) (999) (3) call"), [1, 2, 3])
        self.assertEqual(run("(1) (S) PUSH (2) (S) PUSH (3) (S) PUSH "
                             "(4) (S) PUSH (S) CALL"), [])
        self.assertEqual(run("(1) (S) PUSH (2) (S) PUSH (3) (S) PUSH "
                             "(4) (S) PUSH (S) CALL (S) SNAPSHOT"), [[1, 2, 4]])

    def test_body_failure_runs_cleanup_before_catcher(self):
        data = run("() (MISSING) (42) (17) call")
        self.assertEqual(len(data), 3)
        self.assertEqual(data[0], 17)
        self.assertEqual(data[1][:3], [[Op("Existence-Error")], [Op("EXECUTE")],
                                       [[Op("MISSING")]]])
        self.assertEqual(data[2], 42)

    def test_setup_failure_skips_body_cleanup_and_catcher(self):
        data = run("((MISSING) (1) (2) (3) call) () catch")
        self.assertEqual(len(data), 1)
        self.assertEqual(data[0][0], [Op("Existence-Error")])

    def test_invalid_call_operand_is_restored(self):
        data = run("(() 7 () () call) () catch")
        self.assertEqual(len(data), 5)
        self.assertEqual(data[:4], [[], 7, [], []])
        self.assertEqual(data[4][:3], [[Op("Type-Error")], [Op("CALL")], [7]])

    def test_cleanup_failure_after_success_propagates(self):
        data = run("(() (5) (99) (MISSING) call) () catch")
        self.assertEqual(len(data), 2)
        self.assertEqual(data[0], 5)
        self.assertEqual(data[1][2], [[Op("MISSING")]])

    def test_cleanup_failure_wins_over_body_failure(self):
        data = run("(() (MISSING) (99) (OTHER-MISSING) call) () catch")
        self.assertEqual(len(data), 1, "the catcher does not run, and the body's error is lost")
        self.assertEqual(data[0][2], [[Op("OTHER-MISSING")]])

    def test_rethrow_preserves_original_once_and_consumes_operand(self):
        data = run("((MISSING) (rethrow) catch) () catch")
        self.assertEqual(len(data), 1)
        self.assertEqual(data[0][1:3], [[Op("EXECUTE")], [[Op("MISSING")]]])

    def test_rethrow_preserves_original_source_and_line(self):
        machine = Machine()
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertTrue(machine.include_file("include/core.bo"))
            self.assertTrue(machine.include_file("include/std.bo"))
            self.assertTrue(machine.execute("(MISSING) () catch", "original.bo", 12))
            original = machine.data[-1]
            self.assertTrue(machine.execute("(rethrow) () catch", "other.bo", 99))
        self.assertEqual(machine.data, [original])
        self.assertEqual(original[3:], [from_str("original.bo"), 12])

    def test_uncaught_rethrow_reports_original_source(self):
        machine = Machine()
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors):
            self.assertTrue(machine.include_file("include/core.bo"))
            self.assertTrue(machine.include_file("include/std.bo"))
            self.assertTrue(machine.execute("(MISSING) () catch", "original.bo", 12))
            self.assertFalse(machine.execute("rethrow", "other.bo", 99))
        self.assertIn("original.bo:12 Existence-Error (EXECUTE)", errors.getvalue())

    def test_rethrow_rejects_malformed_error_and_restores_operand(self):
        for value in ("7", "()", '(("A") (2) () () 1)', '("A" "B" () () 1.5)',
                      '("A" "B" () (55296) 1)', '("Type-Error" (DIV) () () 1)',
                      '((Type-Error) "DIV" () () 1)', '((7) (DIV) () () 1)'):
            with self.subTest(value=value):
                data = run(f"({value} rethrow) () catch")
                self.assertEqual(data[-1][0], [Op("Type-Error")])
                self.assertEqual(data[-1][1], [Op("RETHROW")])
                self.assertEqual(data[-1][2], [data[0]])

    def test_throw_takes_an_op_unit_as_the_error_kind(self):
        data = run("((7) (Disk-Full) throw) () catch")
        self.assertEqual(data[-1][:3], [[Op("Disk-Full")], [Op("THROW")], [7]])
        for kind in ('"Disk-Full"', "(1)", "(A B)", "()", "7"):
            with self.subTest(kind=kind):
                data = run(f"((7) {kind} throw) () catch")
                self.assertEqual(data[-1][:2], [[Op("Type-Error")], [Op("THROW")]])

    def test_nested_calls_and_rethrow_keep_history(self):
        data = run("(() (() (MISSING) (rethrow) (1) call) (rethrow) (2) call) () catch")
        self.assertEqual(len(data), 3)
        self.assertEqual(data[:2], [1, 2])
        self.assertEqual(data[2][2], [[Op("MISSING")]])

    def test_catcher_failure_occurs_after_cleanup(self):
        data = run("(() (MISSING) (OTHER-MISSING) (17) call) () catch")
        self.assertEqual(len(data), 3)
        self.assertEqual(data[0], 17)
        self.assertEqual(data[1][2], [[Op("MISSING")]])
        self.assertEqual(data[2][2], [[Op("OTHER-MISSING")]])

    def test_errors_are_not_recorded_anywhere(self):
        self.assertEqual(run("lexicon (MISSING) () catch drop (() (MISSING) () () call) () catch drop "
                             "lexicon = (DIAGNOSTICS) EXISTS"), [1, 0])

if __name__ == "__main__":
    unittest.main()
