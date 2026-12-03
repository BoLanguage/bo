# Evaluation and the current stack

This page expands the [Evaluation](language.md#evaluation) section of the
language guide: which stack `()` selects while a program runs, how to change it,
and what that makes possible. The examples assume `include/std.bo` is loaded.

## The current stack

A program is a list of values processed left to right: numbers and lists are
pushed, ops run. They are pushed on the *current stack*, the one that `()`
selects, and every default-stack op acts on it, since a wrapper such as `+` is
just `(() ADD)`.

At top level the current stack is `ROOT`. These primitives make the stack `S`
they select current while the programs they take from it run:

| Primitive | Runs with `S` current |
|---|---|
| `APPLY` | the list on top of `S` |
| `IFTE`, `LOOP` | the condition and the branches or body |
| `CATCH`, `CALL` | the protected program and its handler (and `CALL`'s setup and cleanup) |
| `INCLUDE` | the source file whose name is on top of `S` |

Calling an op does not change the current stack: a definition runs on the stack
of whoever calls it. When the programs end, or an error unwinds them, the stack
that was current before is current again, so a `catch` handler runs on the stack
of its `catch`. Contexts nest, and tail calls between them run in constant space.
`ROOT` and the stacks of running contexts cannot be deleted or locked.

Inside a context, `()` and `(ROOT)` are different stacks: `()` is the context's
stack and `(ROOT)` is always the top-level one.

## Running a list at a stack: `@`

`L S @` ( L S -- ... ) runs the list `L` with the stack selected by `S` as the
current stack, which is `L (S) PUSH (S) APPLY` in one op: numbers and lists in `L`
land on `S`, and its ops act on `S`. With `()` it is `apply`. It also works when
`S` is already the current stack, and `(ROOT)` reaches the root stack from any
context.

```bo
4 () PUSH                ; ROOT: 4
4 (ROOT) PUSH            ; the same at top level
(4 () PUSH) (ROOT) @     ; the same
(4 (ROOT) PUSH) (abc) @  ; also the root stack: (ROOT) is explicit
(4 () PUSH) (abc) @      ; abc: 4, since () is abc while the list runs
((5) (ROOT) @) (abc) @   ; ROOT gets 5, even from inside abc
() SNAPSHOT              ; (4 4 4 4 5)
```

## Loading a file at a stack

A file loaded in a context runs like any other program, so the values it leaves
land on the current stack. Definitions are not affected, since they are pushed on
named stacks:

```bo
"values.bo" include                ; what values.bo leaves goes on ROOT
("values.bo" include) (abc) @      ; ... on abc
"values.bo" (abc) PUSH (abc) INCLUDE ; the same, with the primitive
```

Reloading a file takes out what it pushed on named stacks, but not what it left on
the current stack, even when that is a named stack: loading `values.bo` twice into
`abc` leaves its values twice. Clear the stack first to replace them.

## Errors

An error unwinds the contexts it crosses, and what the failing program pushed so
far stays where it was pushed. `try` restores only the current stack of its own
context:

```bo
1 2 (3 (4 drop drop drop drop) (drop 9) try) (X) @
; ROOT: 1 2 (untouched), X: 3 9
```

## `()` or `(ROOT)` in reusable code

Write reusable code against `()`: it then works at top level and inside any
context. `(ROOT)` bypasses the caller's choice of stack, so use it only for what is
really global, such as a log that every context should reach.

## Idioms

**Update a value in place.** A stack that holds a value can be changed with any
default-stack op, without popping and pushing it back:

```bo
0 (counter) PUSH
(1 +) (counter) @                       ; rather than (counter) POP 1 + (counter) PUSH
100 (balance) PUSH
(30 -) (balance) @
(dup 50 >= (50 -) when) (balance) @     ; withdraw 50 if there is enough
(balance) TOP                           ; 20
```

**Every default-stack op works on a named stack.** Primitives take a selector, but
library ops act on the current stack only. `@` gives each of them a selected-stack
form for free: `(sort) (queue) @` sorts the list on top of `queue`,
`(swap) (pair) @` swaps its top two values, and `((+) (hist) @) n times` adds up the
top `n + 1` values of `hist`.

**Isolate a computation.** Code running at a stack sees only that stack: an
underflow raises `Stack-Error` there instead of consuming the caller's values.

```bo
5 7 ((drop drop) (sandbox) @) (drop) catch   ; ROOT: 5 7, untouched
```

**Collect results.** Run a generator at a fresh stack and take its contents as a
list, as Factor's `make` does:

```bo
(1 5 : (apply dup *) foreach) (squares) @
(squares) SNAPSHOT (squares) CLEAR      ; (1 4 9 16 25)
```

Use a different stack for each level when collections nest.

**Bo source as a data format.** A file of plain values, such as
`(alice 30) (bob 25) (carol 35)`, is read into a stack with
`("people.bo" include) (people) @`: no parser is needed, and the values can be
computed.

**Broadcast a program to many stacks.** Combined with `lexicon`, `@` runs the same
update on every stack of a family:

```bo
1 (player.a) PUSH 10 (player.b) PUSH
lexicon (apply name "player." startswith) filter
(apply (100 *) swap @) foreach          ; player.a: 100, player.b: 1000
```

To practise, try the puzzle `examples/puzzles/11-weigh-the-shelves.bo` in the
playground.
