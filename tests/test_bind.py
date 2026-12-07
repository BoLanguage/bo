import unittest

from python.bo.values import Op
from tests.test_op_execution import run


class Bind(unittest.TestCase):
    def test_expands_to_primitives_and_binds_early(self):
        self.assertEqual(run("(1 +) (inc) PUSH (inc inc) bind"),
                         [[1, [], Op("ADD"), 1, [], Op("ADD")]])
        self.assertEqual(run("(1 +) (inc) PUSH (inc inc) bind (10 +) (inc) PUSH 0 swap apply"), [2],
                         "the bound program keeps the definition inc had when it was bound")

    def test_keeps_what_has_no_list_definition(self):
        self.assertEqual(
            run('0 (count) PUSH ((count) TOP count ADD undefined-op (1 2 "ab") 3.5 () nop) bind'),
            [[[Op("count")], Op("TOP"), Op("count"), Op("ADD"), Op("undefined-op"),
              [1, 2, [97, 98]], 3.5, []]],
            "variables, primitives, undefined ops, selectors and lists without ops stay; nop is empty")

    def test_nested_lists_are_expanded_as_code(self):
        self.assertEqual(run("(1 +) (inc) PUSH (1 (inc) (inc inc) ifte) bind"),
                         [[1, [Op("inc")], [1, [], Op("ADD"), 1, [], Op("ADD")], [], Op("IFTE")]],
                         "a unit containing an op is a selector, so it stays")

    def test_recursion_keeps_the_call(self):
        self.assertEqual(
            run("((dup 0 =) (drop 1) (1 - odd) ifte) (even) PUSH "
                "((dup 0 =) (drop 0) (1 - even) ifte) (odd) PUSH "
                "(even) TOP bind (drop 0) (odd) PUSH (drop 0) (even) PUSH 2 swap apply"),
            [1], "even, odd and even again are expanded; the next call to odd stays a call")
        self.assertEqual(
            run("((dup 2 <) () (dup 1 - fib swap 2 - fib +) ifte) (fib) PUSH "
                "(fib) TOP bind (fib) PUSH 20 fib"), [6765])

    def test_bound_library_ops_behave_alike(self):
        self.assertEqual(run("(3 1 2) (apply 1 + unit) (map) TOP bind apply "
                             "(3 1 2) (sort) TOP bind apply "
                             "0 (1 +) 5 (times) TOP bind apply "
                             "10 (1 0 /) (drop 7) (try) TOP bind apply"),
                         [[4, 2, 3], [1, 2, 3], 5, 10, 7])


if __name__ == "__main__":
    unittest.main()
