/* The playground's page logic: the examples, the worker, and the watchdog.
 *
 * The compiler itself runs in playground-worker.js. See its header for why it is a worker and
 * what the protocol is. Nothing here fetches the 1.1 MB module until someone presses a button. */

import { EXAMPLES } from "./playground-examples.js";

const source = document.getElementById("src");
const out = document.getElementById("out");
const status = document.getElementById("status");
const checkButton = document.getElementById("check");
const runButton = document.getElementById("run");
const stopButton = document.getElementById("stop");
const exampleBar = document.getElementById("examples");

/* How long a program may run before the worker is killed. Generous for a snippet -- a check is
 * single-digit milliseconds and the heaviest example is about 70 -- and the only defence against
 * `for { }`, which no amount of care inside the compiler can interrupt. */
const PATIENCE_MS = 10000;

let worker = null;
let pending = null;
let nextId = 1;

function makeWorker() {
    const w = new Worker("playground-worker.js", { type: "module" });
    w.onmessage = (event) => {
        if (pending === null || event.data.id !== pending.id) return;
        clearTimeout(pending.watchdog);
        const { lines, status: code, ms, error } = event.data;
        if (error !== undefined) {
            out.textContent = "The compiler could not be loaded: " + error;
            status.textContent = "failed to load";
        } else {
            out.textContent = lines.length > 0
                ? lines.join("\n")
                : (code === 0 ? "This program type-checks, and printed nothing." : "(no output)");
            status.textContent = `exit ${code} · ${ms.toFixed(0)} ms`;
        }
        settle();
    };
    w.onerror = (event) => {
        if (pending !== null) clearTimeout(pending.watchdog);
        out.textContent = "The compiler could not be loaded: " + (event.message || "worker error");
        status.textContent = "failed to load";
        settle();
    };
    return w;
}

function settle() {
    pending = null;
    checkButton.disabled = false;
    runButton.disabled = false;
    stopButton.disabled = true;
}

function send(mode) {
    if (pending !== null) return;
    const doing = mode === "check" ? "checking" : "running";
    if (worker === null) {
        /* Both halves, because the first press pays for the download as well: saying only
         * "fetching" leaves the status stuck on that for the whole of the first run. */
        status.textContent = "fetching the compiler, then " + doing + "…";
        worker = makeWorker();
    } else {
        status.textContent = doing + "…";
    }
    const id = nextId++;
    checkButton.disabled = true;
    runButton.disabled = true;
    stopButton.disabled = false;
    /* The watchdog has to kill the worker rather than ask it to stop: it is inside a wasm call and
     * will not read another message until it returns, which is the whole problem. */
    const watchdog = setTimeout(() => {
        worker.terminate();
        worker = null;
        out.textContent = `Stopped after ${PATIENCE_MS / 1000} seconds. An endless loop cannot be ` +
            "interrupted from outside, so the compiler was killed; press Run to start a fresh one.";
        status.textContent = "stopped";
        settle();
    }, PATIENCE_MS);
    pending = { id, watchdog };
    worker.postMessage({ id, source: source.value, mode });
}

stopButton.addEventListener("click", () => {
    if (pending === null) return;
    clearTimeout(pending.watchdog);
    worker.terminate();
    worker = null;
    out.textContent = "Stopped.";
    status.textContent = "stopped";
    settle();
});

checkButton.addEventListener("click", () => send("check"));
runButton.addEventListener("click", () => send("run"));

/* Tab indents instead of leaving the editor, which is what anyone typing code in a textarea
 * expects -- and four spaces, because that is what `ziman --fmt` writes. Shift+Tab is left alone
 * so the keyboard can still get out of the field. */
source.addEventListener("keydown", (event) => {
    if (event.key !== "Tab" || event.shiftKey) return;
    event.preventDefault();
    const at = source.selectionStart;
    const end = source.selectionEnd;
    source.value = source.value.slice(0, at) + "    " + source.value.slice(end);
    source.selectionStart = source.selectionEnd = at + 4;
});

EXAMPLES.forEach((example, i) => {
    const button = document.createElement("button");
    button.type = "button";
    button.textContent = example.name;
    button.setAttribute("aria-pressed", i === 0 ? "true" : "false");
    button.addEventListener("click", () => {
        source.value = example.source;
        out.textContent = "";
        status.textContent = example.mode === "check"
            ? "Press Check." : "Press Run.";
        for (const other of exampleBar.children) other.setAttribute("aria-pressed", "false");
        button.setAttribute("aria-pressed", "true");
    });
    exampleBar.appendChild(button);
});
source.value = EXAMPLES[0].source;
