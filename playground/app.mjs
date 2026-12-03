// Wires the store, the editor and the views to the page.
import { createWorkerClient } from "./client.mjs";
import { config } from "./config.mjs";
import { createEditor } from "./editor.mjs";
import { EXAMPLES } from "./examples.mjs";
import { createStaticPuzzleProvider } from "./puzzles.mjs";
import { createHistory } from "./history.mjs";
import { createMenu, createToast } from "./menu.mjs";
import { ARROW, arrowPlacement, arrowRect, cardPlacement, narrowArrowPlacement, union } from "./arrow.mjs";
import { createOnboarding, describeStep, EXPRESSION, STEP_COUNT } from "./onboarding.mjs";
import { readShare, shareLink } from "./share.mjs";
import { createSidebar } from "./sidebar.mjs";
import { stackOperationCode } from "./stackops.mjs";
import { createStore } from "./store.mjs";
import { echoPanel, fitFrame, framesPanel, libraryResults, nextPanel, outputItem, outputPanel, promptPlaceholder, puzzleGoalPanel, stacksPanel } from "./views.mjs";

const $ = (id) => document.getElementById(id);
const examplesUrl = new URL("../examples/", import.meta.url);
const puzzlesUrl = new URL("../examples/puzzles/", import.meta.url);
const workerUrl = new URL("./worker.mjs", import.meta.url);
const MAX_UPLOAD = 2 * 1024 * 1024; // bytes; the file is shown in the standard input box
const sources = {};
const puzzles = new Map();

const fetchText = async (url) => {
    const response = await fetch(url);
    if (!response.ok) throw new Error(`${url}: ${response.status}`);
    return response.text();
};

const store = createStore((onOutput) => createWorkerClient(workerUrl, onOutput), { onEvent: config.onEvent });
const puzzleProvider = config.puzzleProvider ?? createStaticPuzzleProvider(puzzlesUrl, fetchText);
const { actions } = store;
const isActive = () => ["ready", "paused"].includes(store.getState().status);
const toast = createToast($("toast"));
// A phone gets the prompt alone: no editor (with its stepper), no examples (which open in the editor), and a
// shared program runs at the prompt. Decided once, so that turning the phone does not reshape the page.
const promptOnly = window.matchMedia("(max-width: 600px) and (pointer: coarse)").matches;
// On a touch screen (a phone or a tablet) focusing a field opens the keyboard, which covers much of the page: the
// page only focuses the prompt and the editor by itself where there is a pointer, and a touch user taps them.
const touchScreen = window.matchMedia("(pointer: coarse)").matches;
document.documentElement.classList.toggle("prompt-only", promptOnly);
// a prompt run that takes this long can be stopped from the prompt (by replacing the machine)
const STUCK_MS = 3000;
let onboarding = null;
const onboardingActivity = () => onboarding?.activity();

const remember = {
    get(key) {
        try {
            return localStorage.getItem(key);
        } catch (error) {
            return null;
        }
    },
    set(key, value) {
        try {
            localStorage.setItem(key, value);
        } catch (error) {
            // the choice just is not remembered
        }
    },
};

// ---------------------------------------------------------------- theme

$("theme").addEventListener("click", () => {
    const theme = document.documentElement.dataset.theme === "dark" ? "light" : "dark";
    document.documentElement.dataset.theme = theme;
    remember.set("bo-theme", theme);
    document.querySelectorAll("#output iframe.html").forEach(fitFrame);
});

// ---------------------------------------------------------------- editor sidebar and loaded program

let loadedDoc = null; // the text of the program loaded into the machine
// The program whose definitions the machine holds, loaded again when a stuck prompt line is stopped (which replaces
// the machine): an editor program that ran to its end, or a puzzle's setup. Null when there is none.
let reloadable = null;
let userEdited = false; // the editor holds text the user wrote
let settingDoc = false;

const editor = createEditor($("editor"), {
    doc: "",
    onChange: () => {
        onboardingActivity();
        if (!settingDoc) userEdited = true;
        render(store.getState());
    },
    keys: { "Mod-Enter": () => run(), F10: () => step(), "Shift-Enter": () => step() },
});

function setDoc(text, edited = false) {
    settingDoc = true;
    editor.setDoc(text);
    settingDoc = false;
    userEdited = edited;
}

const beforeAction = config.beforeAction ?? (async () => true);
let pickerChoice = ""; // the picker's current choice, put back if the player declines to leave a puzzle
const sidebar = createSidebar({
    layout: $("layout"),
    content: $("editor-content"),
    toggle: $("editor-toggle"),
    resizer: $("resizer"),
    beforeOpen: () => beforeAction("editor"),
    onChange(open) {
        onboardingActivity();
        $("menu-editor")?.replaceChildren(open ? "Hide editor" : "Show editor");
        if (open) editor.measure();
        if (onboarding) renderOnboarding(onboarding.getState());
    },
    onResize: () => editor.measure(),
});

// Where the page is too narrow for the editor beside it (900px, see style.css), the editor is stacked with the page:
// after the prompt and the stacks, before the footer, rather than above everything. Moving it keeps its content.
const stackedLayout = window.matchMedia("(max-width: 900px)");
const editorPanel = $("editor-panel");
const editorHome = editorPanel.nextElementSibling;
function placeEditorPanel() {
    if (stackedLayout.matches) $("content").insertBefore(editorPanel, document.querySelector(".page-foot"));
    else editorHome.before(editorPanel);
    editor.measure();
}
stackedLayout.addEventListener("change", placeEditorPanel);
placeEditorPanel();

async function openEditor({ focus = false } = {}) {
    if (promptOnly) return;
    if (!sidebar.isOpen() && !(await beforeAction("editor"))) return;
    sidebar.open();
    if (focus && !touchScreen) requestAnimationFrame(() => editor.focus());
}

async function startFresh() {
    loadStdin(""); // the text box too, not only what the machine reads
    await actions.reset();
    actions.clearOutput();
    actions.setHiddenStacks([]);
    actions.setHiddenStackPrefixes([]);
    actions.setPuzzleGoal(null);
    actions.setPuzzleDescription(null);
    actions.setPuzzleHints(0);
    actions.setPuzzleTitle(null);
    setDoc("");
    loadedDoc = null;
    reloadable = null;
    $("example").value = "";
    pickerChoice = "";
    sidebar.close();
}

// the sidebar slides: the editor measures itself again when the slide ends
$("layout").addEventListener("transitionend", (event) => {
    if (event.propertyName === "grid-template-columns") editor.measure();
});

async function step() {
    const code = editor.getDoc();
    if (!isActive()) {
        loadedDoc = code; // before the action: renders during it show this program
        reloadable = null;
    }
    await actions.step(code);
}

async function run() {
    const code = editor.getDoc();
    const fresh = !isActive();
    if (fresh) {
        loadedDoc = code;
        reloadable = null;
    }
    // a program already loaded in the stepper is finished there; fast run starts new ones
    if (fresh && store.getState().fastRun) await actions.runFast(code);
    else await actions.run(code);
    if (fresh && store.getState().status === "done") reloadable = { code, setup: false };
}

async function restart() {
    const code = editor.getDoc();
    loadedDoc = code;
    reloadable = null;
    await actions.restart(code);
}

/**
 * Replaces a machine that does not respond. When it was stuck on a prompt line, the output of that line is cleared,
 * since nothing can go on from it, and the program it had loaded (see reloadable) is loaded again, so that its ops
 * are back; what was on its stacks is lost. A stuck program of the editor keeps its output, to see how far it got.
 */
async function stopMachine() {
    const again = store.getState().source === "prompt" ? reloadable : null;
    await actions.kill("stopped");
    if (store.getState().source === "prompt") actions.clearOutput();
    if (again?.setup) await actions.setup(again.code);
    else if (again) {
        loadedDoc = again.code;
        await actions.runFast(again.code);
    }
    toast(again
        ? "Stopped: the machine was restarted and the program loaded again. Its stacks start afresh."
        : "Stopped: the machine was restarted. Everything is empty.", { ms: 6000 });
}

// ---------------------------------------------------------------- rendering

let lastMarker = "";
let markedAt = 0;
const MARKER_RUNNING_MS = 250;
const PROMPT_PLACEHOLDER = $("repl-input").placeholder;

/** The dot and the word in the header: ready, running, paused or error. */
function statusView(state) {
    if (state.error) return { kind: "failed", text: state.error };
    if (state.running) return { kind: "running", text: "running" };
    if (state.busy) return { kind: "working", text: "working" };
    if (state.status === "paused" || state.status === "ready") {
        const stale = loadedDoc !== null && editor.getDoc() !== loadedDoc && !state.pausedAtPrompt;
        if (stale) return { kind: "paused", text: "paused, source edited: Restart to load it" };
        return { kind: "paused", text: state.machine?.breakpoint ? "paused at a breakpoint" : "paused" };
    }
    if (state.status === "error") return { kind: "error", text: "error" };
    if (state.status === "exit") return { kind: "exit", text: "exited" };
    return { kind: "ready", text: "ready" };
}

function markerFor(state) {
    const line = state.fast ? state.fast.line : state.machine?.line;
    if (!line || state.status === "idle" || state.status === "ready" || state.pausedAtPrompt) return null;
    return { line, kind: state.status };
}

/** An icon of a stack was pressed: its line is shown under the prompt and evaluated like typed text. */
async function runStackOperation(name, op) {
    const find = () => store.getState().machine?.stacks.find((s) => s.name === name);
    const before = find();
    await actions.evaluate(stackOperationCode(name, op));
    // a named stack can leave the list without having been deleted: say why
    if (name === "" || find() || !before) return;
    toast(before.origin === "shadows"
        ? `${name} is back to the library's own definition, so it is no longer listed here. It is still under "Library and kernel stacks".`
        : `${name} is empty, so it is not shown.`, { ms: 6000 });
}

function show(container, node) {
    container.replaceChildren(...(node ? [node] : []));
    container.hidden = !node;
}

// The stacks panel is the largest part of the page (thousands of elements for a program with many stacks), so it is
// updated only when what it shows has changed, not for every line of output, and then in place: only the stacks
// that changed are replaced (stacksCache).
let stacksShownFor = null;
let stacksNode = null;
const stacksCache = {};
function stacksView(state) {
    const inputs = [state.stacksShown, state.machine, state.previous, state.busy || !state.ready,
        state.hiddenStacks, state.hiddenStackPrefixes];
    if (stacksShownFor?.every((value, i) => value === inputs[i])) return stacksNode;
    stacksShownFor = inputs;
    stacksNode = state.stacksShown ? stacksPanel(state.machine, state.previous,
        { onOperation: runStackOperation, disabled: state.busy || !state.ready },
        state.hiddenStacks, state.hiddenStackPrefixes, stacksCache) : null;
    if ($("stacks").firstChild !== stacksNode) show($("stacks"), stacksNode);
    else $("stacks").hidden = !stacksNode;
    return stacksNode;
}

// The output grows a line at a time, so only what is new is added. Rebuilding it would also reload the frame of
// every HTML output (moving an iframe in the page reloads it). When the output is replaced by one with frames (a
// chess board drawn again after a move), the previous output stays visible until the new frames have loaded and
// taken their height, so the board is swapped in one go instead of blinking.
let outputShown = [];
let outputNode = null;
let outputVisible = null; // the panel on screen; outputNode may still be loading behind it
function outputView(output) {
    if (output === outputShown) return;
    const box = $("output");
    let kept = 0;
    if (outputNode) while (kept < outputShown.length && kept < output.length && outputShown[kept] === output[kept]) kept++;
    outputShown = output;
    if (kept) {
        while (outputNode.childNodes.length > kept) outputNode.lastChild.remove();
        outputNode.append(...output.slice(kept).map(outputItem));
    } else {
        outputNode = outputPanel(output);
        const frames = [...(outputNode?.querySelectorAll("iframe.html") ?? [])];
        if (outputVisible && frames.length) {
            for (const child of [...box.children]) if (child !== outputVisible) child.remove();
            const node = outputNode;
            node.classList.add("loading");
            box.append(node);
            const loaded = frames.map((frame) => new Promise((resolve) => frame.addEventListener("load", resolve, { once: true })));
            Promise.all(loaded).then(() => {
                if (node !== outputNode) return; // replaced again meanwhile
                node.classList.remove("loading");
                outputVisible.remove();
                outputVisible = node;
                box.scrollTop = box.scrollHeight;
            });
        } else {
            outputVisible = outputNode;
            show(box, outputNode);
        }
    }
    box.scrollTop = box.scrollHeight;
}

function render(state) {
    $("version").textContent = state.version ? `Bo runtime ${state.version}` : "";
    // hints asked for so far: the puzzle runtime counts them on a hidden stack
    const stackDepth = (name) => state.machine?.stacks.find((s) => s.name === name)?.depth;
    const hintsUsed = stackDepth("puzzle.hint-shown") ?? stackDepth("puzzle.hint-used") ?? 0;
    show($("puzzle-goal"), puzzleGoalPanel(
        state.puzzleTitle, state.puzzleGoal, state.puzzleDescription, state.puzzleHints, state.puzzleFreeHints, hintsUsed));

    const status = statusView(state);
    $("status").className = `status ${status.kind}`;
    $("status").textContent = status.text;

    show($("echo"), echoPanel(state, loadedDoc?.split("\n")));
    outputView(state.output);
    $("clear-row").hidden = $("echo").hidden && $("output").hidden;

    $("next").replaceChildren(nextPanel(state));
    $("frames").replaceChildren(framesPanel(state.machine));
    const stacks = stacksView(state);
    $("stacks-heading").hidden = !stacks;
    $("content").classList.toggle("has-stacks", Boolean(stacks)); // the space above the title shrinks
    $("library").replaceChildren(...[libraryResults(state.library, actions)].filter(Boolean));

    const waiting = state.busy && !state.running;
    $("step").disabled = state.busy || !state.ready;
    $("run").disabled = state.busy || !state.ready;
    $("run").classList.toggle("fast", state.fastRun);
    $("run").title = state.fastRun ? "Run to the end, fast (Ctrl+Enter)" : "Run to the end (Ctrl+Enter)";
    // Restart and Abort also interrupt a stepped run (after its current chunk); a fast run never yields
    $("restart").disabled = state.running ? state.fastRunning : state.busy || !state.ready;
    $("abort").disabled = state.running ? state.fastRunning : state.busy || !isActive();
    // a stepped run is paused where it is (to look around, then step or go on); a fast run can only be stopped,
    // by replacing the machine. Idle, the button names what Run would start: fast only if nothing is loaded.
    const fast = state.running ? state.fastRunning : state.fastRun && !isActive();
    $("stop").disabled = !state.running;
    $("stop").textContent = fast ? "Stop" : "Pause";
    $("stop").title = fast ? "Stop the fast run: restart the machine" : "Pause the running program";
    $("mode").disabled = state.busy;
    $("example").disabled = state.busy;
    $("repl-input").disabled = state.busy || !state.ready;
    // a paused program (a breakpoint, or a step) makes the prompt a debugger: what is typed runs at the pause point
    const debugging = ["paused", "ready"].includes(state.status);
    $("repl").classList.toggle("debugging", debugging);
    $("repl-input").placeholder = promptPlaceholder(state, PROMPT_PLACEHOLDER);
    // a run that does not end turns the send button into a stop button: the editor's own may be out of reach
    const stuck = waiting && Date.now() - state.busySince > STUCK_MS;
    $("send").disabled = !stuck && (state.busy || !state.ready);
    $("send").classList.toggle("stop", stuck);
    $("send").setAttribute("aria-label", stuck ? "Stop: restart the machine" : "Run");
    $("send").title = stuck ? "Stop: restart the machine" : "Run (Enter)";
    $("plus").disabled = state.busy || !state.ready;
    $("kill").hidden = !stuck;
    $("menu-fast")?.setAttribute("aria-checked", String(state.fastRun));

    const marker = markerFor(state);
    const key = marker ? `${marker.line}:${marker.kind}:${state.machine?.steps}` : "";
    // Marking the line measures the editor, which makes the browser lay out the whole page: with many stacks that
    // takes longer than a chunk of the program, so while a program runs the marker moves at most every
    // MARKER_RUNNING_MS. Everything else is drawn every frame; when the program stops, the marker follows at once.
    if (key !== lastMarker && !(state.running && performance.now() - markedAt < MARKER_RUNNING_MS)) {
        lastMarker = key;
        markedAt = performance.now();
        editor.mark(marker);
    }
}

// While an action runs, its state changes (busy, each line of output, the refreshed machine) are drawn at most once
// per frame; the change that ends it is drawn at once, so the controls it enables can take the focus right away.
let renderFrame = 0;
store.subscribe((state) => {
    if (state.busy) {
        renderFrame ||= requestAnimationFrame(() => {
            renderFrame = 0;
            render(store.getState());
        });
        return;
    }
    cancelAnimationFrame(renderFrame);
    renderFrame = 0;
    render(state);
});
// the busy-too-long button depends on time, not on state changes
setInterval(() => {
    const state = store.getState();
    if (state.busy && !state.running) render(state);
}, 500);

// ---------------------------------------------------------------- controls

$("step").addEventListener("click", step);
$("run").addEventListener("click", run);
$("stop").addEventListener("click", () => actions.stop());
$("restart").addEventListener("click", restart);
$("abort").addEventListener("click", () => actions.abort());
$("kill").addEventListener("click", stopMachine);
$("mode").addEventListener("change", (event) => actions.setMode(event.target.value));
$("stdin").addEventListener("change", (event) => actions.setInput(event.target.value));
$("stdin-clear").addEventListener("click", () => {
    $("stdin").value = "";
    actions.setInput("");
    if (!touchScreen) $("stdin").focus();
});
$("editor-clear").addEventListener("click", () => {
    onboardingActivity();
    setDoc("");
    render(store.getState());
    if (!touchScreen) editor.focus();
});
$("clear").addEventListener("click", () => {
    actions.clearOutput();
    focusPrompt();
});

window.addEventListener("keydown", (event) => {
    if (event.key === "F10" && !event.defaultPrevented) {
        event.preventDefault();
        step();
    }
});

let filterTimer = 0;
$("library-filter").addEventListener("input", (event) => {
    clearTimeout(filterTimer);
    filterTimer = setTimeout(() => actions.setLibraryFilter(event.target.value), 150);
});
$("library-box").addEventListener("toggle", (event) => actions.setLibraryOpen(event.target.open));

// ---------------------------------------------------------------- prompt

const safeSessionStorage = () => {
    try {
        return window.sessionStorage;
    } catch (error) {
        return null; // blocked: the history then only lives in memory
    }
};
const promptHistory = createHistory(safeSessionStorage());
const promptInput = $("repl-input");
const focusPrompt = () => {
    if (!touchScreen) promptInput.focus();
};
promptInput.addEventListener("input", onboardingActivity);

/** Runs `code` as if typed at the prompt; a program that exits empties everything. */
async function runAtPrompt(code) {
    const exited = await actions.evaluate(code);
    if (typeof exited === "number") {
        await startFresh();
        toast(`Exited with status ${exited}. Everything is empty.`);
    }
}

$("repl").addEventListener("submit", async (event) => {
    onboardingActivity();
    event.preventDefault();
    if ($("send").classList.contains("stop")) return stopMachine();
    const code = promptInput.value;
    if (!code.trim()) return;
    promptHistory.add(code);
    promptInput.value = ""; // the text moves below the prompt, which is free for the next one
    await runAtPrompt(code);
    // on a phone the keyboard closes, so that the result shows; tap the prompt for the next line
    if (promptOnly) promptInput.blur();
    else focusPrompt();
});

promptInput.addEventListener("keydown", (event) => {
    if (event.key === "Escape") {
        promptInput.value = "";
        promptHistory.reset();
    } else if (event.key === "ArrowUp" || event.key === "ArrowDown") {
        const text = event.key === "ArrowUp" ? promptHistory.previous(promptInput.value) : promptHistory.next();
        if (text === null) return;
        event.preventDefault();
        promptInput.value = text;
        promptInput.setSelectionRange(text.length, text.length);
    }
});

// ---------------------------------------------------------------- the "+" menu

function loadStdin(text, message) {
    $("stdin").value = text;
    $("stdin-box").open = text !== "";
    actions.setInput(text);
    if (message) toast(message);
}

$("upload").addEventListener("change", async (event) => {
    const file = event.target.files[0];
    event.target.value = ""; // the same file can be chosen again
    if (!file) return;
    if (file.size > MAX_UPLOAD) {
        toast(`${file.name} is larger than ${MAX_UPLOAD / 1024 / 1024} MB; choose a smaller file.`);
        return;
    }
    loadStdin(await file.text(), `Loaded ${file.name} (${(file.size / 1024).toFixed(1)} KB) into standard input.`);
});

async function share() {
    const program = editor.getDoc();
    if (!program.trim()) return toast("The editor is empty: there is nothing to share.");
    const base = `${location.origin}${location.pathname}${location.search}`;
    const link = await shareLink(base, { program, input: $("stdin").value });
    try {
        await navigator.clipboard.writeText(link);
        const kb = (link.length / 1024).toFixed(1);
        toast(`Link copied: the editor's program${$("stdin").value ? " and the standard input" : ""} (${kb} KB).` +
              (link.length > 8000 ? " It is long; some apps may cut it." : ""), { ms: 6000 });
    } catch (error) {
        window.prompt("Copy this link:", link); // no clipboard access
    }
}

function toggleFastRun() {
    const on = !store.getState().fastRun;
    actions.setFastRun(on);
    remember.set("bo-fast-run", on ? "1" : "0");
    toast(on ? "Fast run on: Run starts programs without the stepper. Stop restarts the machine."
             : "Fast run off: Run steps through the program again.", { ms: 5000 });
}

createMenu({
    button: $("plus"),
    menu: $("menu"),
    async onChoose(action) {
        if (action === "onboarding") startGuide();
        else if (action === "upload") $("upload").click();
        else if (action === "clear") {
            if (!(await beforeAction("clear"))) return;
            await startFresh();
            toast("Everything is reset.");
        } else if (action === "fast") toggleFastRun();
        else if (action === "editor") {
            if (sidebar.isOpen()) sidebar.close();
            else {
                await openEditor({ focus: true });
                // below the stacks it would open out of sight
                if (stackedLayout.matches && sidebar.isOpen()) editorPanel.scrollIntoView({ behavior: "smooth", block: "start" });
            }
        } else if (action === "share") {
            if (await beforeAction("share")) share();
        }
    },
});
$("plus").addEventListener("click", onboardingActivity);
$("onboarding-start").addEventListener("click", () => startGuide());
$("onboarding-dismiss").addEventListener("click", () => onboarding?.dismiss());
$("onboarding-skip").addEventListener("click", () => onboarding?.dismiss());
$("onboarding-back").addEventListener("click", () => onboarding?.back());
$("onboarding-next").addEventListener("click", () => onboarding?.next());
$("onboarding-helper").addEventListener("click", async () => {
    const { helper } = describeStep(onboarding.getState().step, onboardingContext());
    if (helper?.action === "fill") {
        promptInput.value = EXPRESSION;
        focusPrompt();
    } else if (helper?.action === "run") {
        await actions.evaluate(EXPRESSION);
    }
});

if (remember.get("bo-fast-run") === "1") actions.setFastRun(true);

// ---------------------------------------------------------------- examples

for (const example of promptOnly ? [] : EXAMPLES) {
    const option = document.createElement("option");
    option.value = example.file;
    option.textContent = example.title;
    $("examples").append(option);
}
if (promptOnly) {
    // what needs the editor goes: examples open in it, and these menu items act on it
    for (const id of ["examples", "example-own", "menu-editor", "menu-share", "menu-fast"]) $(id).remove();
    $("example-none").textContent = "Puzzle\u2026";
    $("example-label").textContent = "Puzzle";
}

$("example").addEventListener("change", async (event) => {
    onboardingActivity();
    const choice = event.target.value;
    if (!choice) return;
    // an application may want to ask first (Playground+ does while a recorded puzzle is being played)
    if (!(await beforeAction("load"))) {
        $("example").value = pickerChoice;
        return;
    }
    pickerChoice = choice;
    if (choice === "own") {
        actions.setHiddenStacks([]);
        actions.setHiddenStackPrefixes([]);
        actions.setPuzzleGoal(null);
        actions.setPuzzleDescription(null);
        actions.setPuzzleHints(0);
        actions.setPuzzleTitle(null);
        if (!userEdited) setDoc(""); // an example is replaced; text the user wrote stays
        openEditor({ focus: true });
        return;
    }
    if (choice.startsWith("puzzle:")) {
        const puzzle = puzzles.get(choice.slice("puzzle:".length));
        sidebar.close();
        loadStdin("");
        actions.setHiddenStacks(puzzle.hiddenStacks ?? []);
        actions.setHiddenStackPrefixes(["puzzle."]);
        actions.setPuzzleGoal(puzzle.goal);
        actions.setPuzzleDescription(puzzle.description || null);
        actions.setPuzzleHints(puzzle.hints, puzzle.freeHints);
        actions.setPuzzleTitle(puzzle.title);
        const code = puzzle.source;
        setDoc(code);
        loadedDoc = null;
        reloadable = null;
        await actions.setup(code);
        reloadable = { code, setup: true };
        focusPrompt();
        toast("Puzzle ready: enter a value at the prompt, then run guess.", { ms: 6000 });
        return;
    }
    const example = EXAMPLES.find((e) => e.file === choice);
    const input = example.input ? await fetchText(new URL(`expected/${example.input}`, examplesUrl)) : "";
    loadStdin(input);
    actions.setHiddenStacks([]);
    actions.setHiddenStackPrefixes([]);
    actions.setPuzzleGoal(null);
    actions.setPuzzleDescription(null);
    actions.setPuzzleHints(0);
    actions.setPuzzleTitle(null);
    setDoc(sources[`examples/${example.file}`]);
    loadedDoc = null;
    reloadable = null;
    await actions.reset();
    openEditor({ focus: true });
});

/**
 * Adds a puzzle to the picker (at the top of its group when `first`, as for one that just arrived). The
 * playground's own puzzles are "Practice puzzles"; those a provider marks `recorded` (Playground+'s,
 * written for the player) are "New puzzles", or "Past puzzles" once played (`played`).
 */
function addPuzzle(puzzle, { first = false } = {}) {
    puzzles.set(puzzle.id, puzzle);
    const option = document.createElement("option");
    option.value = `puzzle:${puzzle.id}`;
    option.textContent = puzzle.title;
    const group = $(puzzle.recorded || puzzle.played ? (puzzle.played ? "past" : "puzzles") : "practice");
    group.hidden = false;
    if (first) group.prepend(option);
    else group.append(option);
}

// ---------------------------------------------------------------- start

try {
    // all fetched together, not one after the other: the page waits for them before it can be used
    const [texts, provided] = await Promise.all([
        Promise.all(EXAMPLES.map((e) => fetchText(new URL(e.file, examplesUrl)))),
        puzzleProvider.load(),
    ]);
    EXAMPLES.forEach((e, i) => { sources[`examples/${e.file}`] = texts[i]; });
    Object.assign(sources, provided.files);
    for (const puzzle of provided.puzzles) addPuzzle(puzzle);
    actions.setFiles(sources);
    // a provider may announce puzzles that arrive while the page is open
    puzzleProvider.subscribe?.((puzzle) => {
        addPuzzle(puzzle, { first: true });
        toast(`New puzzle: ${puzzle.title}`, { ms: 8000 });
    });
} catch (error) {
    // the page still works without the examples (for instance when only playground/ is served)
    for (const option of $("example").options) if (option.value && option.value !== "own") option.disabled = true;
    console.warn(`examples are not available: ${error.message}`);
}

/**
 * Loads the program in a share link (the URL fragment) into the editor, without running it. Without an editor
 * (prompt only) the program runs at the prompt instead, once the machine is there.
 */
let started = false;
let pendingShared = null;
async function loadShared() {
    const shared = await readShare(location.hash);
    if (!shared) return;
    window.history.replaceState(null, "", `${location.pathname}${location.search}`);
    if (promptOnly) {
        if (started) await startFresh(); // a link opened in a tab already in use: nothing of before stays
        loadStdin(shared.input);
        pendingShared = shared.program;
        if (started) runShared();
        return;
    }
    setDoc(shared.program, true);
    loadStdin(shared.input);
    openEditor();
    toast("Loaded a shared program into the editor. Step or Run to try it.", { ms: 6000 });
}
// not awaited: a program that does not end must not hold up the page (the send button stops it)
function runShared() {
    const program = pendingShared;
    pendingShared = null;
    if (program === null) return;
    toast("Running a shared program; its code is shown under the prompt.", { ms: 6000 });
    runAtPrompt(program);
}
// a link pasted into a tab that already shows the playground only changes the fragment
window.addEventListener("hashchange", loadShared);
try {
    await loadShared();
    await actions.start();
    started = true;
    render(store.getState());
} finally {
    // the page stays covered and inert (see index.html) until the examples, puzzles and machine are there
    $("layout").inert = false;
    $("layout").removeAttribute("aria-busy");
    $("loading").hidden = true;
}
focusPrompt();
runShared();

// ---------------------------------------------------------------- the optional guide

let tourTarget = null; // the element the current step points at
let tourArrow = null; // where the arrow stands on it: {side, along}, or null for none
let tourKey = ""; // what the card shows, so that it is only rewritten when it changes
let arrowKey = ""; // where the arrow stands, so that it is only moved when that changes
let arrowFrame = 0;

function onboardingContext() {
    const state = store.getState();
    return {
        stackItems: state.machine?.stacks?.[0]?.depth ?? 0,
        stackVisible: state.stacksShown,
        editorOpen: sidebar.isOpen(),
        editorAvailable: !promptOnly,
        editorStacked: !promptOnly && stackedLayout.matches,
        puzzleActive: Boolean(state.puzzleGoal),
    };
}

function hideArrow() {
    $("onboarding-arrow").hidden = true;
    arrowKey = "";
}

/** Shows the arrow at `placement` (see arrow.mjs), or hides it for null. */
function showArrow(placement) {
    if (!placement) return hideArrow();
    const key = `${placement.x},${placement.y},${placement.rotate}`;
    if (key !== arrowKey) {
        const arrow = $("onboarding-arrow");
        arrow.style.left = `${placement.x}px`;
        arrow.style.top = `${placement.y}px`;
        arrow.style.transform = `translate(-50%, -50%) rotate(${placement.rotate}deg)`;
        arrowKey = key;
    }
    $("onboarding-arrow").hidden = false;
}

/**
 * Where the page is a single column (a phone, where the card is a sheet along the bottom, or a tablet, see
 * stackedLayout), the card stays at the bottom: the target is scrolled into the part of the window above it (once
 * per step, so that the visitor can still scroll), and the arrow stands above or below the target, pointing at it,
 * since the prompt and the panels are as wide as the page and leave no room beside them.
 */
let tourScrolledFor = null;
function forgetTourScroll() {
    tourScrolledFor?.style.removeProperty("scroll-margin-top");
    tourScrolledFor?.style.removeProperty("scroll-margin-bottom");
    tourScrolledFor = null;
}
function placeNarrowArrow(card, box) {
    card.style.left = "";
    card.classList.remove("at-top");
    const above = { width: window.innerWidth, height: card.getBoundingClientRect().top };
    if (tourScrolledFor !== tourTarget) {
        forgetTourScroll();
        tourScrolledFor = tourTarget;
        // whatever scrolls the page: keep the target clear of the sheet, with room for an arrow below it
        tourTarget.style.scrollMarginTop = "16px";
        tourTarget.style.scrollMarginBottom = `${window.innerHeight - above.height + ARROW.length + ARROW.gap + 8}px`;
        tourTarget.scrollIntoView({ block: "nearest", behavior: "smooth" });
    }
    showArrow(tourArrow ? narrowArrowPlacement(box, tourArrow.side, above, { along: tourArrow.along }) : null);
}

/** Stands the small arrow beside the target, and puts the card where it covers neither. */
function placeArrow() {
    const card = $("onboarding");
    const box = tourTarget?.getBoundingClientRect();
    if (card.hidden || !box || box.width < 2 || box.height < 2) {
        card.style.left = "";
        return hideArrow();
    }
    if (stackedLayout.matches) return placeNarrowArrow(card, box);
    // centred on the page beside the editor, not on the window, so that the card never covers the sidebar
    const page = document.querySelector(".page").getBoundingClientRect();
    const half = card.offsetWidth / 2 + 8;
    const middle = Math.min(Math.max(page.left + page.width / 2, half), window.innerWidth - half);
    card.style.left = `${Math.round(middle)}px`;

    const view = { width: window.innerWidth, height: window.innerHeight };
    const placement = tourArrow ? arrowPlacement(box, tourArrow.side, view, { along: tourArrow.along }) : null;
    const region = placement ? union(box, arrowRect(placement)) : box;
    card.classList.toggle("at-top", cardPlacement(region, view.height, card.getBoundingClientRect()) === "top");
    showArrow(placement);
}

// the page moves under the arrow (the editor slides, the stacks appear), so it follows frame by frame
function followArrow() {
    placeArrow();
    arrowFrame = requestAnimationFrame(followArrow);
}

function renderOnboarding(state) {
    const active = state.phase === "active";
    $("onboarding-invite").hidden = state.phase !== "invited";
    $("onboarding").hidden = !active;
    document.body.classList.toggle("touring", active); // room below the page, to scroll a target above the sheet
    if (!active) {
        forgetTourScroll();
        cancelAnimationFrame(arrowFrame);
        arrowFrame = 0;
        tourTarget = null;
        tourArrow = null;
        tourKey = "";
        hideArrow();
        return;
    }
    const step = describeStep(state.step, onboardingContext());
    const key = JSON.stringify([state.step, step]);
    tourTarget = document.querySelector(step.target);
    tourArrow = step.arrow;
    if (key !== tourKey) {
        const newStep = !tourKey.startsWith(`[${state.step},`);
        tourKey = key;
        $("onboarding-progress").textContent = `Step ${state.step + 1} of ${STEP_COUNT}`;
        $("onboarding-title").textContent = step.title;
        $("onboarding-body").textContent = step.body;
        $("onboarding-helper").hidden = !step.helper;
        $("onboarding-helper").textContent = step.helper?.label ?? "";
        $("onboarding-back").hidden = state.step === 0;
        $("onboarding-next").textContent = state.last ? "Done" : "Next";
        if (newStep) tourTarget?.scrollIntoView({ block: "nearest" });
    }
    if (!arrowFrame) followArrow();
}

/**
 * Starts the guide from the very beginning, so a replay finds an empty stack again. The stacks and output are
 * emptied, except where that would cost the visitor something: during a puzzle, or while a program is paused.
 */
async function startGuide() {
    const state = store.getState();
    if (state.stacksShown && !state.puzzleGoal && !isActive()) {
        await actions.clearStacks();
        actions.clearOutput();
    }
    onboarding.start();
}

onboarding = createOnboarding({ onChange: renderOnboarding });
renderOnboarding(onboarding.getState());
// the steps follow the page: a stack that fills, the editor that opens
store.subscribe(() => renderOnboarding(onboarding.getState()));
window.setTimeout(() => onboarding.invite(), 5000);
