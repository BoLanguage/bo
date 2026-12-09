# Constraint programming

`include/constraint.bo` solves problems over integer variables: you say which values each variable may take and how the variables relate, and the library searches for values that satisfy every constraint. It is written in plain Bo, with no kernel support, in the spirit of Prolog's CLP(FD). It is not part of `std.bo`; load it explicitly:

```bo
"include/constraint.bo" require
```

## A first model

```bo
"first" problem                 ; every model starts by naming its problem
(X Y) 0 10 : setdomain          ; X and Y are integers from 0 to 10
(X Y +) (10) #=                 ; X + Y = 10
(X Y -) (4) #=                  ; X - Y = 4
(X Y) label                     ; search: leaves 1 when it finds a solution
X Y                             ; the variables are now ops holding their values: 7 3
```

- **Variables are ops.** A variable's value lives on its own stack. Until the solver binds it the stack is empty, and running the op raises `Existence-Error` as for any undefined op.

- **A domain is a list of integers.** `1 9 :` gives a range, but any list works: `(Color) (1 3 7) setdomain`. `(X)` is a list of one op, so the same ops declare one variable or many.

- **Expressions are quotations**: `(X)`, `(3)`, `(1000 S * 100 E * + ...)`. Both sides of a relation are expressions.

## Operations

| Op | Effect | Meaning |
|---|---|---|
| `problem` | `( S -- )` | start the problem named by the string `S`, forgetting the previous one |
| `setdomain` | `( L D -- )` | declare the ops of `L` as variables with the domain `D` |
| `getdomain` | `( V -- D )` | the current domain of the variable selected by `V`, such as `(X)` |
| `#=` `#\=` `#<` `#<=` `#>` `#>=` | `( L R -- )` | relate the expressions `L` and `R` |
| `#in` | `( L D -- )` | the variables of `L` take values in `D` |
| `alldiff` | `( L -- )` | the variables of `L` take pairwise different values |
| `atmost` | `( L v n -- )` | at most `n` of the variables of `L` take the value `v` |
| `label` | `( L -- 0\|1 )` | find a solution and bind the variables, or leave 0 |
| `minimize` `maximize` | `( L E -- 0\|1 )` | find the solution that gives the expression `E` its smallest or largest value |
| `solutions` | `( L -- S )` | every solution, as lists of the values of `L` |
| `consistent` | `( -- 0\|1 )` | 0 once a constraint has been found impossible |
| `delay` | `( G -- ... )` | run `G` now, or as soon as the variables it needs are bound |
| `requirement` | `( S Q -- ... )` | run `Q`: the constraints it posts form one requirement named `S` |
| `requirements` | `( -- R )` | the requirements of the problem, in order |
| `conflict` | `( -- C )` | a minimal set of requirements that cannot hold together |

`solutions` leaves the problem as it was, so it can be called again. `label` keeps the solution it found: the domains of its variables are then single values. After a search, start a new problem to solve again from scratch.

```bo
"pairs" problem
(A B) 1 4 : setdomain
(A) (B) #<
(A B +) (5) #=
(A B) solutions                 ; ((1 4) (2 3))
```

## How constraints work

Posting a constraint narrows the domains right away, a step called propagation: after `(X Y +) (10) #=` and `(X Y -) (4) #=`, X is in 4..10 and Y in 0..6 before any search. A narrowed domain wakes only the constraints of that variable, until nothing changes. Then `label` picks the variable with the smallest domain and tries its first value. If propagation then finds a contradiction, it backtracks and removes that value instead.

- **Linear expressions** (numbers, variables, `+`, `-`, and `*` by a constant, at the top level of the quotation) narrow the lowest and highest values of each variable. This scales to many variables: SEND + MORE = MONEY is one equation over eight digits.

- **Any other expression**, such as `(X Y *)` or `(A B - abs)`, falls back to trying every combination of the values of the variables it mentions, keeping the values that some combination supports. That is fine for constraints over two or three variables, but grows quickly beyond.

- **`alldiff`** removes the value of a variable from the others once it is determined, and fails when fewer distinct values remain than variables.

- **`atmost`** fails once more than `n` variables are determined to be `v`, and removes `v` from the others once exactly `n` are. Counting with an expression such as `(A 1 = B 1 = + C 1 = +)` works too, but goes through the generic propagator, which grows exponentially with the number of variables.

Constraints must be pure: the fallback runs them many times. Variables are recognized at the top level of an expression only, not inside a nested quotation or inside an op that the expression calls.

## Delayed goals

`delay` runs a program as soon as the variables it needs have values. It's useful to report a result, or to act once the solver has decided a variable:

```bo
"pairs" problem
(A B) 1 4 : setdomain
(A B * "A * B = " emits say) delay    ; A and B are unbound: the goal waits
(A B +) (5) #=
(A) (1) #=                            ; A = 1, so B = 4: prints A * B = 4
```

Running a goal that meets an unbound variable undoes what the attempt left on the stack and parks the goal on that variable. Binding the variable runs the goal again, which may then wait for another variable.

## One problem at a time

There is one current problem, and every model starts with `"name" problem`. It forgets the variables, constraints and delayed goals of the previous problem, and unbinds the values the solver gave them. The library checks that you do this:

- **Declaring a variable that the problem already has** raises `Domain-Error` with data `((V) name)`, such as `((Q1) "8-queens")`. This is the usual sign of a missing `problem` between two models that reuse variable names.

- **Declaring a variable before any problem** raises `Domain-Error` with data `((V) "")`.

- **Constraining or searching an op that is not a variable** raises `Existence-Error ((V))`, as running it would.

A constraint that cannot hold, such as `(N) (2) #=` with N in `(1 3 5)`, makes the problem *inconsistent*, as in Prolog: it is not an error, but there is no solution. Later constraints are ignored, `label` leaves 0 and `solutions` leaves `()`. `consistent` tells whether this has happened. Its 1 means that no contradiction was found *so far*: propagation alone does not prove that a solution exists, only the search does.

## The best solution

`minimize` and `maximize` find a solution for the variables of a list that gives an expression over them its smallest or largest value, and bind them as `label` does:

```bo
"best" problem
(X Y) 0 9 : setdomain
(X Y +) (12) #=
(X Y) (X Y *) maximize          ; 1, with X = 6 and Y = 6
```

They work by branch and bound: after each solution, the problem is rebuilt from scratch with the bound "better than this one" and solved again, until no better solution exists. As with `conflict` (below), goals still waiting on `delay` are kept and values found by an earlier `label` are forgotten. The bound is not a requirement, so `requirements` and `conflict` ignore it. The variables of the expression must be among those of the list, or be determined by them.

## Which constraints conflict

When a problem has no solution, `conflict` says why: it leaves a minimal set of constraints that cannot hold together. Dropping any one of them leaves a problem with a solution, so each is worth revising.

Constraints are reported by *requirement*. `"name" (program) requirement` runs the program, and every constraint it posts belongs to one requirement with that name. A constraint posted outside `requirement` is a requirement of its own, named by the program that posted it, such as `((A) (B) #<)`. `requirements` lists them all in the order they were posted:

```bo
"release" problem
(Core Auth Billing UI) 1 4 : setdomain
"at most 2 sprints" ((Core Auth Billing UI) (1 2) #in) requirement
"Core before Auth" ((Core) (Auth) #<) requirement
"Core before Billing" ((Core) (Billing) #<) requirement
"UI needs Auth" ((Auth) (UI) #<) requirement
(Billing) (UI) #=
requirements len                ; 5: the last is ((Billing) (UI) #=)
conflict                        ; ("at most 2 sprints" "Core before Auth" "UI needs Auth")
```

- **Declarations are not requirements.** The domains given by `setdomain` are taken as given; to let `conflict` question a bound, declare a wide domain and narrow it with `#in` or a relation inside a requirement, as "at most 2 sprints" does above. If the declarations alone leave no solution, `conflict` leaves `()`, as it does for a problem that has a solution.

- **One conflict among possibly several.** A problem can fail for more than one reason, and `conflict` reports one of them: it tries to drop each requirement in the order they were posted and keeps it only when the rest would have a solution. The set is minimal (no requirement can be left out) but not necessarily the smallest.

- **Nested requirements.** A `requirement` inside another one joins the outer one, so a library op can name the constraints it posts while its caller still names the whole.

- **It solves the problem many times**, once per requirement plus one, each time rebuilt from scratch, then rebuilds the whole problem. Goals still waiting on `delay` are kept, but values found by an earlier `label` are forgotten. This suits models of a few dozen requirements.

To record what to rebuild, the library keeps every declaration and constraint of the problem, as the programs that posted them; `problem` forgets them.

## How it is built

The library is an exercise in Bo's own means:

- **Stacks are the solver state.** Each variable V has a stack `V.dom` of domains and a stack `V.cons` of constraints. Narrowing a domain pushes the smaller one, so backtracking only pops back to a saved depth: the stacks are the undo log.

- **Constraints are programs.** A constraint is a quotation holding its data followed by its propagator, so the propagation queue and the wake lists simply hold code to run.

- **Expressions are analysed as data.** To compile a linear expression, the library replaces `+`, `-` and `*` in the quotation with ops on symbolic sums, then runs it with each variable bound to its own term.

- **Unbound variables are what drives `delay`.** Running an op whose stack is empty raises an error naming it, which is the hook that parks a delayed goal on its variable.

It is far slower than a native solver: hard puzzles take seconds, where Prolog's CLP(FD) takes milliseconds. The goal is to show what the language can express, not to compete.

## Examples

- [`examples/16-constraints.bo`](../examples/16-constraints.bo): a tour of the library, with the requirements that conflict in a release plan, map colouring, SEND + MORE = MONEY and the zebra puzzle.
- [`examples/extra/queens.bo`](../examples/extra/queens.bo): N queens, a board and a count of all the solutions.
- [`examples/extra/sudoku.bo`](../examples/extra/sudoku.bo): Sudoku with `alldiff` on rows, columns and boxes.

