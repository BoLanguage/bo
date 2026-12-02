// The quick operations offered on a stack (the icons on the second row of its title bar).
// Each one is turned into a line of Bo, which the page shows under the prompt and evaluates like
// anything typed there, so the icons double as a way to learn the ops.
//
// PICK and ROLL read their index from the selected stack itself, so on a named stack
// the index is pushed onto it first; on the default stack it is simply written before `()`.

export const OPERATIONS = ["top", "pop", "dup", "swap", "drop", "clear"];

const LABELS = {
    top: { name: "Copy the top to the default stack", op: "TOP" },
    pop: { name: "Move the top to the default stack", op: "POP" },
    dup: { name: "Duplicate the top", op: "PICK" },
    swap: { name: "Swap the top two", op: "ROLL" },
    drop: { name: "Drop the top", op: "DROP" },
    clear: { name: "Empty the stack", op: "CLEAR" },
};

// only a named stack has a default stack to copy or move its top to
const NAMED_ONLY = new Set(["top", "pop"]);

/**
 * The Bo line for operation `op` on the stack named `name` ("" is the default stack). Besides the icons'
 * operations, "run" (clicking a stack's name) runs the op: its line is just the name.
 */
export function stackOperationCode(name, op) {
    const selector = name === "" ? "()" : `(${name})`;
    const withIndex = (index, stackOp) => name === ""
        ? `${index} () ${stackOp}`
        : `${index} ${selector} PUSH ${selector} ${stackOp}`;
    switch (op) {
        case "dup": return withIndex(0, "PICK");
        case "swap": return withIndex(1, "ROLL");
        case "drop": return `${selector} DROP`;
        case "top": return `${selector} TOP`;
        case "pop": return `${selector} POP`;
        case "run":
            if (name === "") throw new Error("the default stack is not an op");
            return name;
        case "clear": return `${selector} CLEAR`;
        default: throw new Error(`unknown stack operation: ${op}`);
    }
}

/**
 * The operations to offer for a stack of the machine's state, each enabled or not, with a title.
 * Top and Pop are for named stacks only. A locked stack accepts none but Top, which only reads it.
 * A library stack the program changed (origin "shadows") offers Top, and Pop and Drop only for
 * what the program added: emptying it would remove the library op.
 */
export function availableOperations(stack) {
    const shadowsOps = new Set(["top", "pop", "drop"]);
    return OPERATIONS.map((op) => {
        const { name, op: stackOp } = LABELS[op];
        let reason = "";
        if (stack.locked && op !== "top") reason = "the stack is locked";
        else if (stack.origin === "shadows" && op !== "top" && stack.depth <= (stack.baseDepth ?? 0)) reason = "nothing the program added";
        else if (op === "swap" ? stack.depth < 2 : stack.depth < 1) reason = op === "swap" ? "needs two items" : "the stack is empty";
        const undo = stack.origin === "shadows" && op !== "top" ? " (undoes the program's last redefinition)" : "";
        return { op, enabled: reason === "", title: reason ? `${name}: ${reason}` : `${name}${undo} (${stackOp})` };
    }).filter(({ op }) => (stack.name !== "" || !NAMED_ONLY.has(op)) && (stack.origin !== "shadows" || shadowsOps.has(op)));
}
