// Runs every examples/*.bo under the WebAssembly runtime and compares stdout with examples/expected.
// Usage: node wasm/test_examples.mjs   (after `make -C c wasm`)
import { readFileSync, readdirSync, existsSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { createBo } from "./bo.mjs";

const root = join(dirname(fileURLToPath(import.meta.url)), "..");
const examples = join(root, "examples");
const expected = join(examples, "expected");
const sources = readdirSync(examples).filter((f) => f.endsWith(".bo"));
const skip = new Set((process.env.BO_WASM_SKIP ?? "").split(",").filter(Boolean));

let failed = 0;
for (const file of sources) {
    const name = file.slice(0, -3);
    if (skip.has(name)) {
        console.log(`skip ${name}`);
        continue;
    }
    let stdout = "";
    let stderr = "";
    const inputPath = join(expected, `${name}.in`);
    const bo = await createBo({
        autoload: "include/core.bo",
        input: existsSync(inputPath) ? readFileSync(inputPath, "utf8") : "",
        onOutput: (text, stream) => (stream === "stdout" ? (stdout += text) : (stderr += text)),
    });
    for (const source of sources) bo.writeFile(`examples/${source}`, readFileSync(join(examples, source), "utf8"));
    const ok = bo.include(`examples/${file}`);
    const want = readFileSync(join(expected, `${name}.out`), "utf8");
    const pass = ok && stderr === "" && stdout === want;
    if (!pass) failed++;
    console.log(`${pass ? "ok  " : "FAIL"} ${name}${pass || !stderr ? "" : `: ${stderr.trim().split("\n")[0]}`}`);
}

// the chess example's computer player: it plays a mate in one, answers a move in a game against it with
// one board and its note under it, answers as Black after playing White's move on request, and does
// not move after the end of the game
{
    let stdout = "";
    let stderr = "";
    const bo = await createBo({
        autoload: "include/core.bo",
        onOutput: (text, stream) => (stream === "stdout" ? (stdout += text) : (stderr += text)),
    });
    bo.writeFile("examples/18-chess.bo", readFileSync(join(examples, "18-chess.bo"), "utf8"));
    const play = (code) => {
        stdout = "";
        const ok = bo.eval(code);
        return ok && stderr === "" ? stdout : `error: ${stderr}`;
    };
    play('"examples/18-chess.bo" include');
    const checks = [
        [play("untimed 2 play e2 e4 move e7 e5 move f1 c4 move b8 c6 move d1 h5 move g8 f6 move bot-move"),
            /Bo played h5 f7\.\nCheckmate! White wins\.\n$/, "Bo mates in one"],
        [(play("untimed 1 play"), play("e2 e4 move")), /^8 (?:(?!\n8 )[^])*Move 2: White to move\nBo played [a-h][1-8] [a-h][1-8]\.\n$/,
            "Bo answers with one board"],
        [(play("untimed 1 play"), play("bot-move")), /^8 (?:(?!\n8 )[^])*Move 2: White to move\nBo played [a-h][12] [a-h][1-4]\.\nBo played [a-h][78] [a-h][5-8]\.\n$/,
            "bot-move plays White's move, then Bo answers"],
        [play("untimed fools-mate bot-move"), /The game is over/, "bot-move does not move after the end"],
        [play("play"), /^Use 2 play/, "play needs a number"],
    ];
    for (const [out, pattern, what] of checks) {
        const pass = pattern.test(out);
        if (!pass) failed++;
        console.log(`${pass ? "ok  " : "FAIL"} chess: ${what}${pass ? "" : `\n${out}`}`);
    }
}
process.exit(failed ? 1 : 0);
