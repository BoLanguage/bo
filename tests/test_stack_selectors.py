import contextlib
import io
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from python.bo.machine import Machine
from python.bo.values import BoError, Op, canon, from_str
from tests.diff_c import dump


ROOT = Path(__file__).resolve().parent.parent
C_BIN = ROOT / "c" / "bo"
OPERATIONS = (
    "PUSH", "POP", "TOP", "SNAPSHOT", "DEPTH", "CLEAR", "LOCK", "UNLOCK",
    "DROP", "PICK", "ROLL", "UNIT", "CONSL", "CONSR", "UNCONSL", "UNCONSR",
    "TYPE", "RATIO", "APPLY", "IFTE", "LOOP", "PARALLEL",
    "ADD", "SUB", "MUL", "DIV", "IDIV",
    "POW", "BROADCAST", "EQUAL", "OPEN", "CLOSE", "READ", "WRITE", "INCLUDE", "INCLUDED", "PARSE",
    "CATCH", "CALL", "THROW", "RETHROW", "EXIT", "ABORT", "TIME", "UNITTYPE", "SELECTOR",
    "NAME", "ARRAY", "SHAPE", "RANK", "RESHAPE", "FETCH", "STORE",
    "CHUNK", "CONCAT", "REDUCE", "DOT", "MEAN", "MEDIAN", "TRANSPOSE", "OUTER", "MATMUL",
    "LEXICON", "DELETE", "BREAKPOINT", "STEP", "NEXT", "CONTINUE", "STOP", "BACKTRACE",
)


class StackSelectors(unittest.TestCase):
    def run_both(self, source, library=True):
        if library:
            source = '"include/core.bo" () INCLUDE "include/std.bo" () INCLUDE ' + source
        machine = Machine()
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors):
            self.assertTrue(machine.execute(source), errors.getvalue())
        self.assertEqual(errors.getvalue(), "")
        if C_BIN.exists():
            for mode in ("generic", "specialized"):
                env = os.environ.copy()
                env.pop("BO_NO_OP_OPTIMIZATIONS", None)
                if mode == "generic":
                    env["BO_NO_OP_OPTIMIZATIONS"] = "1"
                with tempfile.TemporaryDirectory() as directory:
                    stack_path = Path(directory) / "stack"
                    result = subprocess.run(
                        [str(C_BIN), "--bare", "--dump", str(stack_path), "-e", source],
                        cwd=ROOT, env=env, capture_output=True, text=True, timeout=30,
                    )
                    self.assertEqual(result.returncode, 0, (mode, source, result.stderr))
                    self.assertEqual(result.stderr, "", (mode, source))
                    self.assertEqual(
                        stack_path.read_text(encoding="utf-8").strip(),
                        " ".join(dump(value) for value in machine.data),
                        (mode, source),
                    )
        return machine

    def check_rejected(self, selector_source, selector, operation):
        prefix = "9 " if operation == "PUSH" else ""
        machine = self.run_both(f"({prefix}{selector_source} {operation}) () catch")
        expected_operands = ([9] if prefix else []) + [selector]
        self.assertEqual(machine.data[:-1], expected_operands)
        error = machine.data[-1]
        self.assertEqual(error[:3], [[Op("Type-Error")], [Op(operation)], [selector]])
        if isinstance(selector, list) and selector:
            self.assertNotIn(canon(selector), machine.stacks)

    def test_invalid_selector_shapes(self):
        cases = (
            ("42", 42),
            ("(7)", [7]),
            ("((a))", [[Op("a")]]),
            ("(a b)", [Op("a"), Op("b")]),
            ('"name"', from_str("name")),
        )
        for source, value in cases:
            for operation in ("PUSH", "POP", "TOP", "SNAPSHOT", "DEPTH", "CLEAR", "LOCK", "UNLOCK"):
                with self.subTest(selector=source, operation=operation):
                    self.check_rejected(source, value, operation)

    def test_all_selected_primitives_reject_invalid_selectors(self):
        for operation in OPERATIONS:
            with self.subTest(operation=operation):
                self.check_rejected("(a b)", [Op("a"), Op("b")], operation)

    def test_default_and_op_selectors_remain_usable(self):
        machine = self.run_both(
            "3 4 () ADD 5 (Item) PUSH 6 (item) PUSH "
            '(Item) TOP (item) TOP "Item" selector TOP (Item) POP (item) POP'
        )
        self.assertEqual(machine.data, [7, 5, 6, 5, 5, 6])

    def test_stacks_lists_every_stack_that_exists_in_order_of_name(self):
        machine = self.run_both(
            "1 (zz-b) PUSH 2 (zz-a) PUSH 3 (zz-c) PUSH (zz-c) CLEAR () LEXICON "
            '(apply name "zz-" startswith) filter'
        )
        self.assertEqual(machine.data, [[[Op("zz-a")], [Op("zz-b")], [Op("zz-c")]]],
                         "an emptied stack still exists")
        machine = self.run_both(
            "1 (zz-a) PUSH 1 (zz-aa) PUSH 1 (zz-_) PUSH 1 (zz-B) PUSH () LEXICON "
            '(apply name "zz-" startswith) filter'
        )
        self.assertEqual(
            machine.data, [[[Op("zz-B")], [Op("zz-_")], [Op("zz-a")], [Op("zz-aa")]]],
            "by code point: capitals, then _, then a shorter name before a longer one",
        )

    def test_stacks_includes_the_primitives_and_agrees_in_both_runtimes(self):
        # run_both compares the whole list, so the runtimes must agree on every name that exists
        machine = self.run_both("() LEXICON", library=False)
        names = [unit[0].name for unit in machine.data[0]]
        self.assertGreater(len(names), 55)
        self.assertIn("PUSH", names)
        self.assertNotIn("DIAGNOSTICS", names)
        self.assertIn("ROOT", names)
        self.assertEqual(names, sorted(names))
        machine = self.run_both("() LEXICON len ((PUSH)) () LEXICON in")
        self.assertEqual(machine.data[1], 1)

    def test_stacks_on_a_named_stack_leaves_the_list_there_and_lists_the_stack_selected(self):
        machine = self.run_both(
            '7 1 (zz-q) PUSH (zz-box) LEXICON (zz-box) POP (apply name "zz-" startswith) filter'
        )
        self.assertEqual(machine.data, [7, [[Op("zz-box")], [Op("zz-q")]]],
                         "selecting a stack makes it exist")

    def test_stacks_gives_selectors_that_other_primitives_accept(self):
        machine = self.run_both(
            "1 (zz-x) PUSH 2 (zz-y) PUSH 3 (other) PUSH () LEXICON "
            '(apply name "zz-" startswith) filter (apply CLEAR) foreach (zz-x) DEPTH (zz-y) DEPTH (other) DEPTH'
        )
        self.assertEqual(machine.data, [0, 0, 1])

    def test_delete_ends_the_existence_of_a_stack_that_clear_only_empties(self):
        machine = self.run_both(
            "10 (zz-x) PUSH (zz-x) EXISTS (zz-x) CLEAR (zz-x) EXISTS (zz-x) DEPTH "
            "(zz-x) DELETE (zz-x) EXISTS (zz-x) DEPTH"
        )
        self.assertEqual(machine.data, [1, 1, 0, 0, 0])

    def test_delete_of_a_stack_that_does_not_exist_changes_nothing(self):
        machine = self.run_both("(zz-never) DELETE (zz-never) EXISTS (zz-never) DELETE")
        self.assertEqual(machine.data, [0])

    def test_a_deleted_stack_can_be_pushed_to_again_and_is_not_listed_while_gone(self):
        machine = self.run_both(
            '1 (zz-a) PUSH 2 (zz-b) PUSH (zz-a) DELETE () LEXICON (apply name "zz-" startswith) filter '
            "3 (zz-a) PUSH (zz-a) EXISTS (zz-a) DEPTH"
        )
        self.assertEqual(machine.data, [[[Op("zz-b")]], 1, 1])

    def test_delete_refuses_the_default_stack_locked_stacks_and_primitives(self):
        for source, selector in (
            ("()", []),
            ("(PUSH)", [Op("PUSH")]),
            ("(ADD)", [Op("ADD")]),
            ("(zz-locked)", [Op("zz-locked")]),
        ):
            with self.subTest(selector=source):
                machine = self.run_both(
                    f"1 (zz-locked) PUSH (zz-locked) LOCK ({source} DELETE) () catch {source} EXISTS"
                )
                error = machine.data[0]
                self.assertEqual(error[:3], [[Op("Permission-Error")], [Op("DELETE")], [selector]])
                self.assertEqual(machine.data[1], 1, "it still exists")

    def test_an_op_that_uses_a_deleted_stack_fails_until_the_stack_is_defined_again(self):
        machine = self.run_both(
            "(zz-v 1 +) (zz-use) PUSH 5 (zz-v) PUSH zz-use (zz-v) DELETE (zz-use) () catch "
            "8 (zz-v) PUSH zz-use"
        )
        self.assertEqual(machine.data[0], 6)
        self.assertEqual(machine.data[1][:2], [[Op("Existence-Error")], [Op("EXECUTE")]])
        self.assertEqual(machine.data[2], 9)

    def test_locked_reports_primitives_and_stacks_locked_by_the_program(self):
        machine = self.run_both(
            "(ADD) LOCKED (PUSH) LOCKED (zz-l) LOCKED () LOCKED 1 (zz-l) PUSH (zz-l) LOCKED "
            "(zz-l) LOCK (zz-l) LOCKED (zz-l) UNLOCK (zz-l) LOCKED (zz-never) LOCKED (zz-never) EXISTS"
        )
        self.assertEqual(machine.data, [1, 1, 0, 0, 0, 1, 0, 0, 0])

    def test_the_default_stack_cannot_be_locked_and_unlocking_it_changes_nothing(self):
        machine = self.run_both("(() LOCK) () catch () UNLOCK () LOCKED 1 2 +")
        error, locked, total = machine.data
        self.assertEqual(error[:3], [[Op("Permission-Error")], [Op("LOCK")], [[]]])
        self.assertEqual((locked, total), (0, 3))

    def test_primitive_stacks_cannot_be_unlocked_cleared_or_deleted(self):
        machine = self.run_both(
            "((ADD) UNLOCK) () catch ((ADD) CLEAR) () catch ((ADD) DELETE) () catch "
            "(ADD) LOCKED (ADD) EXISTS (ADD) DEPTH 1 2 () ADD"
        )
        unlock, clear, delete, *rest = machine.data
        self.assertEqual(unlock[:3], [[Op("Permission-Error")], [Op("UNLOCK")], [[Op("ADD")]]])
        self.assertEqual(clear[:2], [[Op("Permission-Error")], [Op("CLEAR")]])
        self.assertEqual(delete[:2], [[Op("Permission-Error")], [Op("DELETE")]])
        self.assertEqual(rest, [1, 1, 0, 3])

    def test_locked_is_what_delete_refuses(self):
        machine = self.run_both(
            "1 (zz-a) PUSH 1 (zz-b) PUSH (zz-b) LOCK () LEXICON "
            '(apply name "zz-" startswith) filter (apply LOCKED 0 =) filter (apply DELETE) foreach '
            "(zz-a) EXISTS (zz-b) EXISTS"
        )
        self.assertEqual(machine.data, [0, 1])

    def test_the_kernel_stacks_exist_in_the_same_way_in_both_runtimes(self):
        machine = self.run_both(
            "(drop) EXISTS (ifte) EXISTS (EXCEPTION) EXISTS (DIAGNOSTICS) EXISTS (ADD) EXISTS (stdin) EXISTS",
            library=False,
        )
        self.assertEqual(machine.data, [0, 0, 1, 0, 1, 0])

    def test_exception_is_an_unlocked_stack_that_cannot_be_deleted(self):
        machine = self.run_both(
            "(EXCEPTION) LOCKED (drop 5) (EXCEPTION) PUSH (EXCEPTION) CLEAR "
            "((EXCEPTION) DELETE) (unconsl apply swap drop) catch (EXCEPTION) EXISTS"
        )
        self.assertEqual(machine.data, [0, [Op("Permission-Error")], 1])

    def test_apply_runs_a_list_with_the_selected_stack_as_the_current_stack(self):
        machine = self.run_both(
            "(1 2 3) (X) PUSH (X) APPLY (X) SNAPSHOT (1 2 +) (Y) PUSH (Y) APPLY (Y) SNAPSHOT"
        )
        self.assertEqual(machine.data, [[1, 2, 3], [3]])

    def test_root_is_the_top_level_stack_and_reachable_from_a_context(self):
        machine = self.run_both(
            "100 (5 (ROOT) PUSH 7 dup *) (X) PUSH (X) APPLY (X) SNAPSHOT "
            "(ROOT) DEPTH (ROOT) EXISTS (ROOT) LOCKED"
        )
        self.assertEqual(machine.data, [100, 5, [49], 3, 1, 0])

    def test_at_runs_a_list_with_a_stack_as_the_current_stack(self):
        machine = self.run_both(
            "4 () PUSH 4 (ROOT) PUSH (4 () PUSH) (ROOT) @ (4 (ROOT) PUSH) (X) @ "
            "(4 () PUSH) (X) @ ((5) (ROOT) @) (X) @ ((6) (X) @) (X) @ (X) SNAPSHOT"
        )
        self.assertEqual(machine.data, [4, 4, 4, 4, 5, [4, 6]],
                         "(ROOT) reaches the root stack from a context, and the current stack works too")

    def test_a_file_loaded_in_a_context_leaves_its_values_on_that_stack(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "values.bo"
            path.write_text("1 2 (3) () PUSH\n", encoding="utf-8")
            machine = self.run_both(
                f'"{path}" include ("{path}" include) (X) @ "{path}" (Y) PUSH (Y) INCLUDE '
                f'("{path}" include) (X) @ (X) SNAPSHOT (Y) SNAPSHOT'
            )
        self.assertEqual(machine.data, [1, 2, [3], [1, 2, [3]] * 2, [1, 2, [3]]],
                         "values left on the current stack are not taken out by a reload")

    def test_an_error_gives_back_the_stack_current_where_it_is_caught(self):
        machine = self.run_both(
            "((1 0 /) (drop 42) catch) (X) PUSH (X) APPLY (X) SNAPSHOT (X) CLEAR "
            "9 ((1 0 /) (X) PUSH (X) APPLY) (drop 43) catch (X) SNAPSHOT"
        )
        self.assertEqual(machine.data, [[1, 0, 42], 9, 43, [1, 0]])

    def test_the_root_and_a_current_stack_cannot_be_deleted_or_locked(self):
        machine = self.run_both(
            "((X) DELETE) (X) PUSH ((X) APPLY) (unconsl apply swap drop) catch "
            "((X) LOCK) (X) PUSH ((X) APPLY) (unconsl apply swap drop) catch "
            "((ROOT) DELETE) (unconsl apply swap drop) catch "
            "((ROOT) LOCK) (unconsl apply swap drop) catch"
        )
        self.assertEqual(machine.data, [[Op("Permission-Error")]] * 4)

    def test_tail_calls_between_contexts_run_in_constant_control_space(self):
        machine = self.run_both(
            "((dup 0 >) (1 - (Y) PUSH (pong) TOP (Y) PUSH (Y) APPLY) () ifte) (ping) PUSH "
            "((dup 0 >) (1 - (X) PUSH (ping) TOP (X) PUSH (X) APPLY) () ifte) (pong) PUSH "
            "5001 (X) PUSH (ping) TOP (X) PUSH (X) APPLY (X) SNAPSHOT (Y) SNAPSHOT"
        )
        self.assertEqual(machine.data, [[], [0]])

    def test_a_definition_changed_through_the_current_stack_is_seen_afterwards(self):
        machine = self.run_both(
            "((() SUB) (7 2 +) (Y) PUSH (Y) APPLY) (+) PUSH (+) APPLY (Y) SNAPSHOT "
            "8 3 + (+) POP drop 8 3 +"
        )
        self.assertEqual(machine.data, [[5], 5, 11])

    def test_names_with_comment_delimiters_are_rejected(self):
        machine = self.run_both('("a;b" selector) () catch')
        self.assertEqual(machine.data[0], from_str("a;b"))
        self.assertEqual(machine.data[1][:2], [[Op("Representation-Error")], [Op("SELECTOR")]])

    def test_invalid_host_constructed_op_is_not_a_selector(self):
        machine = Machine()
        for name in ("", "a;b", "2", "a b"):
            ref = [Op(name)]
            with self.subTest(name=name), self.assertRaises(BoError) as error:
                machine._ref(ref, create=True)
            self.assertEqual(error.exception.kind, "Representation-Error")
            self.assertNotIn(canon(ref), machine.stacks)


if __name__ == "__main__":
    unittest.main()
