// Browser/Node loader for the WebAssembly build of the Bo C runtime (`make -C c wasm`).
import createBoModule from "./build/bo-core.mjs";

/**
 * Creates an isolated Bo machine.
 * @param {object} [options]
 * @param {(text: string, stream: "stdout"|"stderr") => void} [options.onOutput] receives output
 *   line by line (and any partial line when a call returns).
 * @param {string} [options.autoload] module to load at start, after "include/core.bo" which it needs:
 *   "include/std.bo" (default), "include/core.bo" alone, or "" for the kernel primitives only.
 * @param {string} [options.input] text served on standard input (EOF once consumed).
 * @param {(html: string) => void} [options.onDisplay] receives what a program writes to the device
 *   `/dev/html` (which exists only with it), each time the program closes it: HTML to show, which the host
 *   must render isolated (it is the program's, untrusted). The playground's `display-html` writes there.
 * @param {() => void} [options.onClear] is called each time a program closes the device `/dev/clear`
 *   (which exists only with it): what it showed so far may be cleared, as the next output replaces it.
 *   The playground's `clear-output` opens and closes it.
 */
export async function createBo({ onOutput = () => {}, autoload = "include/std.bo", input = "", onDisplay = null, onClear = null } = {}) {
    const decoder = new TextDecoder();
    const encoder = new TextEncoder();
    let stdin = encoder.encode(input);
    let stdinPos = 0;
    const pending = { stdout: [], stderr: [] };

    const flush = (stream) => {
        const bytes = pending[stream];
        if (!bytes.length) return;
        pending[stream] = [];
        onOutput(decoder.decode(new Uint8Array(bytes)), stream);
    };
    const sink = (stream) => (byte) => {
        if (byte === null) return flush(stream);
        pending[stream].push(byte & 255);
        if (byte === 10) flush(stream);
    };

    // `/dev/html` collects what a program writes to it and hands it to onDisplay when closed.
    const htmlDevice = (FS) => {
        const device = FS.makedev(64, 0);
        FS.registerDevice(device, {
            open: (stream) => {
                Module._fflush(0); // what the program wrote before goes out first, even a partial line
                stream.html = [];
            },
            write: (stream, buffer, offset, length) => {
                for (let i = 0; i < length; i++) stream.html.push(buffer[offset + i]);
                return length;
            },
            close: (stream) => {
                flush("stdout");
                flush("stderr");
                onDisplay(decoder.decode(new Uint8Array(stream.html)));
            },
        });
        FS.mkdev("/dev/html", device);
    };
    // `/dev/clear` calls onClear when closed, after what the program wrote before; what is written to it is ignored.
    const clearDevice = (FS) => {
        const device = FS.makedev(64, 1);
        FS.registerDevice(device, {
            open: () => Module._fflush(0),
            write: (stream, buffer, offset, length) => length,
            close: () => {
                flush("stdout");
                flush("stderr");
                onClear();
            },
        });
        FS.mkdev("/dev/clear", device);
    };

    const Module = await createBoModule({
        noInitialRun: true,
        preRun: [(m) => {
            m.FS.init(() => (stdinPos < stdin.length ? stdin[stdinPos++] : null), sink("stdout"), sink("stderr"));
            if (onDisplay) htmlDevice(m.FS);
            if (onClear) clearDevice(m.FS);
        }],
    });
    // ccall copies string arguments onto the small wasm stack, which long programs overflow.
    const invoke = (name, returns, types, args) => {
        const allocated = [];
        const values = args.map((arg, i) => {
            if (types[i] !== "string" || arg === null) return arg;
            const pointer = Module.stringToNewUTF8(arg);
            allocated.push(pointer);
            return pointer;
        });
        try {
            return Module.ccall(name, returns, types.map((t) => (t === "string" ? "number" : t)), values);
        } finally {
            allocated.forEach((pointer) => Module._free(pointer));
            flush("stdout");
            flush("stderr");
        }
    };
    const call = (name, types, args) => invoke(name, "number", types, args);

    if (!call("bo_init", ["string"], [autoload])) throw new Error(`cannot load ${autoload}`);
    // What is loaded now is "library"; the visualizer shows only later stacks by default.
    Module.ccall("bo_mark_baseline", null, [], []);
    const json = (name, types, args) => JSON.parse(invoke(name, "string", types, args));
    const STATES = ["idle", "ready", "paused", "done", "error", "exit"];
    // "ops": every op call; "lines": the first op of each top-level line;
    // "user": lines plus calls of user-defined ops (library ops and primitives run through).
    // "free": nothing counts, so a program only pauses at a BREAKPOINT (`breakpoint`).
    // "over": like "ops", but the calls they make run without stopping.
    const MODES = { ops: 0, lines: 1, user: 2, free: 3, over: 6 };

    return {
        version: Module.ccall("bo_version", "string", [], []),
        /** Runs top-level code; false if an uncaught error was reported. With `{file: name}` the code
         *  runs as that source file (which need not exist), as `include` would: its private ops
         *  (`__name`) are its own, so they are hidden from the state and the prompt. */
        eval: (code, { file = null } = {}) => file
            ? !!call("bo_eval_file", ["string", "string"], [code, file])
            : !!call("bo_eval", ["string"], [code]),
        /** Includes a file from the virtual file system; false on error. */
        include: (path) => !!call("bo_include", ["string"], [path]),
        /** Status requested by `exit` during the last call, or null. A program that exits stops the
         *  current evaluation only; the machine stays usable. */
        exitCode: () => {
            const code = Module.ccall("bo_exit_code", "number", [], []);
            return code < 0 ? null : code;
        },
        /** Empties the default stack and the program's stacks; library stacks the program changed
         *  get their library definitions back. */
        clearStacks: () => Module.ccall("bo_clear_stacks", null, [], []),
        /** Treats everything defined so far as library (call after including your own prelude). */
        markBaseline: () => Module.ccall("bo_mark_baseline", null, [], []),
        /**
         * Stepping debugger. `load` prepares a program without running it; `step(n)` lets n ops
         * run and pauses before the next (`step(0)` only reaches the first op). Nested runs such
         * as INCLUDE and PARALLEL count as one op. Returns the status:
         * "idle" | "ready" | "paused" | "done" | "error" | "exit". `step(n, mode)` counts steps
         * as ops, lines or user ops (see MODES). A program also pauses at a BREAKPOINT (`breakpoint`):
         * `state().breakpoint` then tells it from a step. `load(code, {fast: true})` keeps the
         * optimized operations until the program is stepped, so that `step(0, "free")` runs it at
         * full speed up to a breakpoint, as the prompt of the native runtime does; with
         * `{scratch: true}` (a prompt line) the status afterwards is the previous program's. With `{file: name}` the
         * program is loaded as that source file (which need not exist), as `include` would: its private ops
         * (`__name`) are its own, so they are hidden from the state and the prompt. While a program
         * is paused, `eval` runs at the pause point, and the ops step, next, continue and stop
         * typed there only record what to do: `resume()` does it and returns the new status (null
         * if nothing was asked for).
         */
        debug: {
            load: (code, { fast = false, scratch = false, file = null } = {}) => file
                ? !!call("bo_debug_load_file", ["string", "string", "number"], [code, file, fast ? 1 : 0])
                : (fast || scratch)
                    ? !!call("bo_debug_load_fast", ["string", "number"], [code, scratch ? 1 : 0])
                    : !!call("bo_debug_load", ["string"], [code]),
            resume: () => {
                const state = call("bo_debug_resume", [], []);
                return state < 0 ? null : STATES[state];
            },
            step: (n = 1, mode = "ops") => STATES[call("bo_debug_step", ["number", "number"], [n, MODES[mode]])],
            /** Runs up to `limit` ops; "paused" means the limit was reached. */
            run: (limit = 1e6) => STATES[call("bo_debug_step", ["number", "number"], [limit, 0])],
            abort: () => call("bo_debug_abort", [], []),
        },
        /**
         * Visualizer state: status, current line, the op about to run, the control stack, and
         * the default stack plus the user's stacks (origin "user" or "shadows" for a changed
         * library stack). Library, kernel and empty stacks are only counted in `counts`.
         */
        state: ({ maxItems = 200, maxChars = 120 } = {}) =>
            json("bo_state_json", ["number", "number"], [maxItems, maxChars]),
        /** Lists stacks (name, origin, depth) whose name contains `filter`; reveals library on demand. */
        stacks: (filter = "", { includeEmpty = false } = {}) =>
            json("bo_stacks_json", ["string", "number"], [filter, includeEmpty ? 1 : 0]),
        /** One stack by op name ("" is the default stack) with its top items, or null. */
        stack: (name = "", { maxItems = 200, maxChars = 400 } = {}) =>
            json("bo_stack_json", ["string", "number", "number"], [name, maxItems, maxChars]),
        /** Creates or replaces a file in the virtual file system (relative paths are under "/"). */
        writeFile: (path, text) => {
            const dir = path.split("/").slice(0, -1).join("/");
            if (dir) Module.FS.mkdirTree(dir);
            Module.FS.writeFile(path, text);
        },
        /** Replaces the standard input text. */
        setInput: (text) => {
            stdin = encoder.encode(text);
            stdinPos = 0;
        },
    };
}
