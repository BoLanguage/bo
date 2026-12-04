# Playground

A web page for running Bo and watching the machine step by step. It is built around a prompt: type some Bo, press Enter, and the stacks below update (Up and Down recall earlier entries, Esc clears the prompt). The default stack is shown on a row of its own, top on the left and bottom on the right (the other stacks list their top item first, too).

## How it is organized

The mascot and title link to the website, bo-lang.org, in a new tab (the editor's program is not saved). 

### Editor

For longer programs, open the editor: the tab on the left edge of the window (`>`), or pick an example or "Write your own". It slides in as a sidebar with a debugger (step by op, by line, or by line plus user ops), the op about to run and the nested programs being executed. Pause pauses a running program, to look around and then step or go on; Abort drops the program and Restart loads it again, also while it runs. Drag the sidebar's edge to resize it (the width is remembered, double-click resets it). Where the window is 900px wide or less (a tablet, say), there is no room beside the page: the editor is stacked with it instead, after the prompt and the stacks, before the footer, and opened from the `+` menu. The prompt keeps working while a program is paused, evaluating at the pause point, and a breakpoint (`breakpoint`) pauses a program, from the editor or from the prompt itself (the prompt then turns yellow, and the ops `step`, `next`, `continue` and `stop` typed there act like the buttons); see [debugging](../doc/debugging.md).

### Prompt menu

The `+` in the prompt opens a menu: upload a file as standard input; reset everything (always a fresh machine, with the stacks, output, editor, standard input, picker and puzzle all cleared); fast run; show or hide the editor; and share the editor's program as a link. It also offers **Start here**, a short, skippable guide that points with an arrow at the prompt, the default stack, the editor, the picker and this menu (`onboarding.mjs` holds its steps, `arrow.mjs` the arrow's geometry). Where the page is a single column (900px wide or less: a tablet, or a phone, where the guide is a sheet along the bottom), the card stays at the bottom: each step scrolls its target above it, and the arrow stands below or above the target, pointing up or down. There, with the editor closed, the editor step points at the `+` menu, which opens it. Its steps follow the page, and it never loads or changes anything except when you ask it to run `1 2 +` for you. An idle visitor sees a quiet "Need help? Start here" link near the prompt, but the guide never starts automatically and does not store a preference. A shared link carries the program and the standard input text in the URL fragment (nothing is sent anywhere); opening it loads them into the editor without running anything.

On a phone (a narrow touch screen, `(max-width: 600px) and (pointer: coarse)` when the page loads) the playground is the prompt alone: no editor, so no examples, "Write your own", fast run, editor toggle or sharing, and the guide skips them. Puzzles stay, as they are played at the prompt. A shared link runs its program at the prompt, as if typed there, with its code shown below it. On any screen, a prompt run that has not ended after three seconds turns the send button into a stop button, which replaces the machine: the line's output is cleared, and the program the machine had loaded (an editor program that ran to its end, or a puzzle) is loaded again, so its ops are back, but what was on its stacks is lost (a chess game, say); a note says which. A stuck program of the editor keeps its output, to see how far it got.

On a touch screen (`pointer: coarse`, phones and tablets) the page never focuses the prompt or the editor by itself, since that would open the keyboard over the page: you tap them. On a phone, running a line also closes the keyboard so that the result shows. The prompt's text is 16px there, below which iPhones zoom into the field.

### Examples/puzzles picker

The program picker has four groups: **New puzzles** and **Past puzzles** (only when a provider supplies some, such as Playground+, whose are written for the player), **Practice puzzles** (the playground's own) and **Examples**. A provider marks a puzzle `recorded` and, once it was played, `played`. The goal panel counts the hints used so far ("3 hints available (1 used; the first is free)") from the runtime's hidden stacks. Selecting a puzzle starts a fresh machine and silently evaluates its setup source, then focuses the prompt. Read the level's comments and interact using its ops (for example, `42 (ANSWER) PUSH guess`). Its completion check is Bo code, so a puzzle needs no special playground API. 

Levels live in `examples/puzzles/`; put their title, goal, hint count, and optional multiline description in the opening `;@puzzle` comment header (it also accepts `;@tags`, `;@difficulty`, `;@solution`, `;@right` and `;@wrong`, which describe a puzzle for tools that check or record it and do not affect the page). `;@freehints N` (0 to 2) makes the first N hints free: the runtime reads `puzzle.free` and does not record those on `puzzle.hint-used`, and the goal panel says so. Use paired backticks to render inline Bo code in titles, goals, and descriptions. 

Active puzzles automatically hide `puzzle.*` implementation stacks; `@hide` remains available for other names. Add only its file name to `PUZZLE_FILES` in `playground/puzzles.mjs`, since a static browser cannot enumerate the directory. `puzzles/lib.bo` supplies the shared `guess`, `hint` and `reveal` ops (`filter` comes from the standard library); list it in `PUZZLE_SUPPORT_FILES`. A puzzle lists its hints, in order, as a list of texts pushed onto `puzzle.hints` (`("first" "second") (puzzle.hints) PUSH`; each `hint` shows the next one and then repeats the last, and the header's hint count should match). `reveal` gives up: it shows the text on `puzzle.reveal`, and a later correct `guess` reports that the solution was revealed. The runtime also keeps a record of the play on hidden stacks, for an application that observes it (see `onEvent`): `puzzle.last` holds each guess's result (0 missing, 1 wrong, 2 solved, 3 error), and `puzzle.mismatch` the first pair a check compared with `puzzle.eq` (an `=` that also remembers a failure) and found different.

Hidden-stack counts appear in the stack panel’s “Not shown” line without revealing their names or contents. If a player definition raises an error during `guess`, the checker restores the prompt stack and shows a generic retry message rather than raw diagnostics. Puzzles can also validate the default stack itself: `07-order-three.bo` uses `snapshot` to make the visible stack arrangement the goal. `09-submit-stack-program.bo` shows a puzzle-specific `restart` op, a visible submitted-program stack, and a custom scored completion message. `10-shunting-yard.bo` keeps its state on locked named stacks that only its own ops change (they unlock, move and lock again), so `guess` cannot be fooled by pushing the answer directly, and its ops draw the state with `display-html` where it exists and as text elsewhere. `11-weigh-the-shelves.bo` checks the definition itself as well as its effect: `weigh` may use lowercase ops only, so the player has to run it at the shelf with `@`, and a custom wrong message says why an otherwise working definition was refused.

Every puzzle ends by locking the ops it provides (`guess`, `hint`, `reveal`, and its own such as `restart`), so the stacks panel shows them as locked, after the stacks the player works on, and redefining one by accident raises `Permission-Error`; `TOP` still shows them. The hidden `puzzle.` stacks are left unlocked, since `guess` and `hint` record the play on some of them.

### Stacks panel

No stacks are displayed on a fresh page or after "Reset everything" (which `exit` typed at the prompt does too, with a message giving the exit status). Once something is on a stack they appear (the space above the title shrinks) and stay, showing "empty" when nothing is left. Each stack's title bar has a second row, at the right, with icons for quick operations, shown while the pointer is over the stack (always on touch screens): on a named stack, copy its top to the default stack (`TOP`) and move it there (`POP`); on every stack, duplicate the top, swap the top two, drop the top, and empty it. Clicking one writes the line it stands for under the prompt (for example `(s) TOP`, `1 () ROLL`, or `1 (s) PUSH (s) ROLL` for a stack named `s`, because `PICK` and `ROLL` read their index from the stack itself) and evaluates it like anything typed there. On a locked stack only Top, which just reads it, is enabled; a library op the program redefined offers Top, and Pop and Drop for what the program added.

Each stack's count shows how it changed with the last action, `+n` in green or `-n` in red. A stack that has just appeared counts as having been empty (`1 +1`), and its items are marked as new; a library op the program has just redefined counts from the library's own definitions.

Library and kernel stacks are hidden by default: open "Library and kernel stacks" and search to look at them.

**Locked stacks** have a purple outline and a `locked` badge in their header. A named stack's name runs its op when clicked: the line is just the name (`sq`), as if typed at the prompt. It is underlined under the pointer (dotted on touch screens), and disabled while the stack is empty.

**Strings** are lists of character codes, so the panel can read them as text. An item that is likely text (two characters or more, with an ASCII letter, and otherwise printable ASCII, newlines, tabs, or letters and symbols such as accents and chess pieces) gets its text as a grey hint beside it: `(72 105)` reads `"Hi"`, `((104 105) (121 111))` reads `("hi" "yo")`, with `\n`, `\t`, `\"` and `\\` escaped. Items longer than the panel shows (160 characters) end in "…", and so does their text.

### Fast run

Fast run: Run starts the program on a fresh machine without the stepper, which is faster (about 2x on the examples) but can only be paused by a breakpoint (`breakpoint`); while it runs, the Pause button reads Stop and restarts the machine. A program already loaded in the stepper (paused) is still finished by Run in the stepper.

### Prelude file

The prelude, `prelude.bo`, is loaded on every machine after the standard library, so its ops count as library; it holds the playground's own ops, which other runtimes do not have: `isplayground` ( -- 1 ), `display-html` ( H -- ) and `clear-output` ( -- ). A program that uses one and should also run elsewhere tests for it with `EXISTS`. Add further playground-only ops there.

### Rich output

`display-html` shows the HTML string `H` in the output, so a program can draw tables, colours or SVG. `examples/18-chess.bo` draws its board this way, and writes it as text elsewhere:

```
(((display-html) EXISTS) (nip display-html) (drop emits) ifte) (__display) PUSH   ; ( L H -- )
```

Each HTML output gets a frame of its own in the output, as tall as its content. The HTML is untrusted (it can come from a shared link), so the frame is sandboxed without scripts, and a content security policy lets it use only inline styles, `data:` images and fonts, and the playground's own fonts: nothing runs and nothing is fetched from elsewhere. Text in the frame is in the page's font and colour, and `code`, `pre`, `kbd` and `samp` in its monospace font; the program's styles can use them as `var(--sans)` and `var(--mono)`, and the page's accent colour as `var(--accent)` (give it a fallback, such as `var(--accent, #3b6fd4)`, for other hosts). The fonts and colours are those of the theme when the frame was shown.

`clear-output` lets the next output replace what the program has shown so far, as the output of a new prompt line does. What is shown stays until the new output has loaded, so a program that redraws a picture calls it before each one and the picture changes in place: `0 play` in the chess example shows one board, redrawn after each of Bo's moves. `wasm/bo.mjs` provides it as the device `/dev/clear` (the option `onClear`).

### Header

The header shows the state: green ready, yellow paused, blue running, red error.

Light and dark themes follow the system setting, with a toggle in the header.

### Footer

A footer links to the website, the docs, GitHub and the privacy notice (bo-lang.org/privacy.html).

## Running it

```
source ~/emsdk/emsdk_env.sh      # Emscripten, see the top-level README
make -C c wasm                   # builds wasm/build/ (git-ignored)
make playground                  # serves the repository root and opens http://localhost:8000/playground/
```

`make playground PORT=9000` picks another port, `OPEN=0` skips the browser (or run
`python3 tools/serve_playground.py [--port N] [--no-open]`; `python3 -m http.server 8000` from the
repository root also works). A static server is needed (browsers do not load ES modules or
WebAssembly from `file:`), and it must serve the repository root, because the page loads `../wasm/` and
fetches `examples/`, and `include/` is embedded in the WebAssembly build.

## Design

The layers are independent, so that the view can be replaced by a UI framework later without
touching the rest. The WebAssembly runtime itself, and its JavaScript wrapper `bo.mjs` (`eval`, `include`,
the debugger `debug.*`, `state()`, `stacks()`, `stack()`), are in [`../wasm/`](../wasm/README.md).

| File | Role |
|---|---|
| `session.mjs` | The operations a UI needs, as one async interface that carries only JSON. |
| `worker.mjs`, `client.mjs` | The session in a Web Worker (a stuck program cannot freeze the page), and clients with the same interface: `createWorkerClient` for the page, `createLocalClient` for Node tests. |
| `store.mjs` | Application state and actions (step, run in chunks, stop, restart, library search, ...). No DOM. An optional `onEvent` observer option receives one event per action (code, result, machine state before and after); the playground leaves it unset. |
| `views.mjs` | Pure functions from state to DOM nodes (`h()` builds elements). They only call the `actions` they receive. |
| `editor.mjs` | CodeMirror 6 with the Bo language and the current-line marker. |
| `stackops.mjs` | The Bo line behind each stack icon, and which icons a stack offers. |
| `history.mjs`, `share.mjs`, `menu.mjs`, `sidebar.mjs` | Prompt history (Up/Down), share links, the `+` menu and toast, and the sidebar's tab and resizing; none touches the machine. |
| `app.mjs`, `index.html`, `style.css` | Wiring and layout. |
| `config.mjs` | Optional extension points (`onEvent`, `puzzleProvider`, `beforeAction`) that an application built on the playground sets before importing `app.mjs`. The published page never sets them. |
| `examples.mjs` | The examples offered in the page. |
| `puzzles.mjs` | The puzzle header parser and the built-in puzzle provider (`createStaticPuzzleProvider`), which `app.mjs` uses unless `config.puzzleProvider` replaces it. A provider has `load()` and, optionally, `subscribe(callback)` to announce puzzles that arrive while the page is open (the page adds them to the picker and shows a toast). |

`store.mjs` and `views.mjs` map directly onto a framework: the store is the state container, each
view function is a component taking its props from the state.

## What is hidden, and why

The machine marks everything loaded at start (the standard library) as the baseline. Library files loaded later (`"include/constraint.bo" require`) count as library too: what they push is tagged with the file. A stack is shown if it is the default stack, new, or has definitions that neither the baseline nor a library file put there (`shadows`). Library, kernel and empty stacks are only counted. See `c/debugger.inc`.

The library's helpers are private ops (`__name`, owned by the file that defines them): they are real ops, neither listed nor counted (as `LEXICON` leaves them out), and stepping through a library op shows a helper by name. The search for library stacks does not offer them. The editor's program is loaded as a source file too, `editor.bo` (as `bo program.bo` loads one), so its private ops are hidden in the same way and cannot be called from the prompt, which is outside any file, like the REPL. Error messages name the line as `editor.bo:LINE`.

The stacks panel is updated in place: a stack whose contents have not changed keeps its element, and only the changed ones are drawn again. While a program runs, the page is redrawn once per frame, except the editor's marker of the line being run, which moves at most every 250 ms (`MARKER_RUNNING_MS` in `app.mjs`): placing it makes the browser lay out the whole page, which with many stacks took longer than the program itself. A step, a pause or the end of the program is drawn at once. Fast run (in the `+` menu) skips the stepper for programs that need no live view.

A prompt evaluation replaces the output, but only when it prints something, so the previous output stays in place while it runs (it is cleared at the end if nothing was printed). When the new output has HTML frames, it is laid out invisibly behind the old one and swapped in once its frames have loaded: a chess board drawn again after a move does not blink.

## Fonts

`fonts/` holds self-hosted woff2 files (latin subset, SIL Open Font License, licenses alongside):

- JetBrains Mono and Cousine for code (`--mono` in `style.css` picks one) 
- Truculenta, Voltaire and Mouse Memoirs for the title (`--title`). 

The page makes no request to a font service. `style.css` starts with a table of contents and comments on what each rule controls.

## Vendored editor

`vendor/codemirror.js` is a bundle of CodeMirror 6 and `jupyterlab/src/bo.ts` (the same generated Bo language the JupyterLab extension uses). To rebuild it:

```
cd playground/vendor-src && npm install && npm run build
```

## Tests


- `node playground/test_puzzles.mjs`: puzzle starter and intended solution
- `node playground/test_store.mjs`: the store through the in-process client
- `node playground/test_views.mjs`: pure view helpers
- `node playground/test_helpers.mjs`: prompt history and share links
- `node playground/test_stackops.mjs`: the stack icons (generated lines run against the machine)


`make test-playground` runs them, and `tests/test_wasm.py` from the normal Python test suite, when a
WebAssembly build exists. The runtime's own tests are in `wasm/`.
