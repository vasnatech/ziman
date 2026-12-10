/* The playground's compiler, off the main thread.
 *
 * Three reasons it is a worker rather than a promise on the page. A Ziman program can loop for
 * ever, and a worker can be terminated where a running wasm instance on the main thread would
 * freeze the tab with no way back. The compiler's own stack-depth guard cannot report politely
 * here -- V8 caps a wasm call stack at about a megabyte whatever -sSTACK_SIZE says, so deep
 * recursion raises a RangeError instead of Ziman's "stack depth exceeded" -- and terminating is
 * the honest answer to that too. And the module is about 1.4 MB over the wire -- measured on the
 * live site, where Cloudflare compresses it on the fly at a lower quality than `brotli -q 11`'s
 * 1.09 MB -- which is paid on the first press rather than on every page view.
 *
 * ziman-check.mjs and its .wasm are NOT in the repository: they are what `make wasm` produces,
 * copied in by the deploy workflow. Imported dynamically, so the page is useful (and this file is
 * parsed) before any of it is fetched.
 *
 * Protocol. In: {id, source, mode} where mode is "check" or "run". Out: {id, lines, status, ms},
 * or {id, error} when the module itself could not be loaded. One instance per request, because a
 * Ziman diagnostic ends in exit(1) and this build frees nothing -- a fresh instance is both the
 * correct way to get a second exit status and the only thing that gives the memory back. */

let factory = null;

async function compiler() {
    if (factory === null) {
        const loaded = await import("./playground/ziman-check.mjs");
        factory = loaded.default;
    }
    return factory;
}

self.onmessage = async (event) => {
    const { id, source, mode } = event.data;
    let make;
    try {
        make = await compiler();
    } catch (cause) {
        self.postMessage({ id, error: String(cause) });
        return;
    }

    const lines = [];
    /* `onExit` and not the thrown ExitStatus: in a browser Emscripten's `quit_` throws it,
     * `callMain` catches it and returns, and the code it carried is kept in a variable the module
     * does not expose -- which is how the status line came to read "exit 0" under a diagnostic
     * that had just failed. `Module.onExit` is called by exitJS with the real code, on the way
     * out, for success and failure alike. (Under node the same build sets process.exitCode, which
     * is why this only ever looked right there.) */
    let exited = null;
    const module = await make({
        print: (text) => lines.push(text),
        printErr: (text) => lines.push(text),
        onExit: (code) => { exited = code; },
    });
    module.FS.writeFile("/main.zm", source);

    /* The argument list the real binary takes. `main.zm` is named relatively, with the file
     * written at the root, so a diagnostic says "in main.zm" and not "/main.zm". */
    const args = mode === "check" ? ["--check", "main.zm"] : ["main.zm"];
    const started = performance.now();
    try {
        module.callMain(args);
    } catch (cause) {
        /* Nothing that exits normally arrives here -- callMain handles that. A RangeError is the
         * browser's own call stack running out, which the compiler's stack-depth guard cannot
         * report because it cannot measure that stack; anything else is a genuine trap. */
        if (cause instanceof RangeError) {
            lines.push("ziman: out of stack -- this build runs on the browser's own call stack, " +
                       "which is far smaller than the native compiler's (deep or endless recursion?)");
        } else {
            lines.push("ziman: the compiler stopped unexpectedly: " + String(cause));
        }
        if (exited === null) exited = 1;
    }
    self.postMessage({ id, lines, status: exited === null ? 0 : exited, ms: performance.now() - started });
};
