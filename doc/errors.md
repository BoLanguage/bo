# Errors

An error is a list `(KIND WHERE DATA SOURCE LINE)`; see [the language](language.md#errors). The kinds raised by the kernel are:

| Kind | Raised when |
|---|---|
| `Type-Error` | an operand has the wrong type |
| `Stack-Error` | a stack has too few values, or an op leaves the wrong number |
| `Existence-Error` | an op is executed that has no definition and is not a primitive |
| `Permission-Error` | a locked stack is changed |
| `Io-Error` | the operating system fails to read, write or start something |
| `Representation-Error` | a string cannot be an op name (`SELECTOR`) |
| `Syntax-Error` | source code cannot be read: unmatched parenthesis, unterminated string, bad escape, number out of range, invalid op name |
| `Domain-Error` | an operand has the right type but a value the operation cannot take: division by zero, a negative dimension, an index or axis out of range, an empty slice, an invalid exit status |
| `Shape-Error` | the shapes of array operands do not fit: element count, rank, inner dimensions |
| `Resource-Error` | a result would be larger than the limit of `2^32 - 1` elements |
| `Cycle-Error` | `include` would load a file that is already being loaded (files that include each other); the data is the file name. `require` skips such a file instead |
| `Evaluation-Error` | a result is not a finite number (overflow), or a `PARALLEL` worker aborts |
| `Debug-Error` | `STEP`, `NEXT`, `CONTINUE` or `STOP` is used when no program is paused (see [debugging](debugging.md)) |

Any other selector can be thrown, so programs may define kinds of their own.

## Uncaught errors: `EXCEPTION`

An error that no `catch` (or body of a `call`) handles goes to the kernel stack `EXCEPTION`. It always exists and starts empty; it is not locked, so handlers are pushed, popped and cleared like any value, but it cannot be deleted (`Permission-Error`). On an error that nothing catches:

- If `EXCEPTION` is empty, the default handler reports `Uncaught Exception -- SOURCE:LINE KIND (WHERE) DATA` on standard error and the program stops: the `bo` command exits with status 1, while the REPL and the playground abandon the current line.

- Otherwise the error is pushed on the stack that was current when it happened, and the program on top of `EXCEPTION` runs there, without being popped, like a call to an op. Then **execution goes on after the op that failed**: nothing is unwound, so the handler takes the place of that op. A primitive that fails puts its operands back, so the handler finds them below the error.

```bo
(drop 99) (EXCEPTION) PUSH
1 2 (3 0 / 4) apply 5          ; 1 2 3 0 99 4 5: / failed, the handler left 99, then 4 and 5 ran
```

The handler can log errors and let the program continue (or raise the error via `rethrow`):

```bo
(unconsl apply name "error: " swap append emits nl drop) (EXCEPTION) PUSH
1 0 / 2 +                      ; prints "error: Domain-Error", then leaves 1 2
```

Only the top of `EXCEPTION` runs, so pushing a handler and popping it later scopes it; `break-on-error` and `break-off-error` work this way (see [debugging](debugging.md)). The handler runs on the stack that was current at the error, which inside `@` is not the root stack: with `(drop 9)` as handler, `((1 0 /) (X) @ 8) apply` leaves `1 0 9` on `X` and `8` on the root stack. A `catch` inside the handler works as usual, but an error that escapes the handler goes straight to the default handler, so a failing handler cannot loop. If the top of `EXCEPTION` is a number, it is pushed, as for any op whose stack holds a number.

Since execution resumes, a handler that does not repair what the failure left undone lets the program run on in a state it may not expect. To stop at the first error, leave `EXCEPTION` empty; to recover from an error at a known point, use `catch` or `try`.

## Source errors

Source code that cannot be read raises `Syntax-Error` with data `(MESSAGE LINE)`. At top level, and in a file loaded with `include`, that happens before any of it runs, so a syntax error late in a file stops the whole file. `include` raises it with `WHERE` `(INCLUDE)`, so it can be caught; at top level the error is reported with `WHERE` `(LOWER)`. `PARSE` reads source code held in a string, and `eval` runs it:

```bo
"1 2 +" parse                   ; leaves the program (1 2 +) without running it
"1 2 +" eval                    ; leaves 3
("(1 2" eval) (drop) catch      ; raises (Syntax-Error) at (PARSE) before running anything
```

Errors raised by code that `eval` runs report the line of the `eval` call.

## Errors in included files

A runtime error in an included file is caught by a `catch` (or the body of a `call`) around the `include`, however deeply files are nested. The error keeps the source and line where it happened; the definitions the file made before the failing form remain, and the rest of the file does not run. A `catch` inside the file handles the error first. Without any `catch` around the `include`, the [`EXCEPTION` handler](#uncaught-errors-exception) runs at the point of failure and the file continues after it.

A bare name that looks like a number (`1e`, `1.2.3`) is not a syntax error: it is an ordinary op and raises `Existence-Error` only if executed.
