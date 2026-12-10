/* The playground's starting examples, kept apart from the page so that something other than a
 * human can read them: each is a claim about what Ziman does, and a claim on a page about a
 * compiler should be checked by running it. `mode` says which button the example is written for --
 * "check" for the two that are meant to be refused, "run" for the two that work.
 */
/* Each one is run against the native compiler before it is put here -- the point of a starting
 * example is that it does what the page says it does. The second and third are meant to fail:
 * showing a reader what a Ziman diagnostic looks like is most of the argument for the language. */
export const EXAMPLES = [
    {
        name: "Hello",
        mode: "run",
        source: `fn greet(name: string) -> string {
    return format("hello, {}", name)
}

fn main() {
    print(greet("world"))
    for n in 1..4 {
        print(format("{} squared is {}", n, n * n))
    }
}
`,
    },
    {
        name: "A type error",
        mode: "check",
        source: `// 'greet' promises a string and hands back an int. Press Check.
fn greet(name: string) -> string {
    return 42
}

fn main() {
    print(greet("world"))
}
`,
    },
    {
        name: "Collections are values",
        mode: "check",
        source: `// 'push' does not change the array it is given -- it answers a new one. A
// language where that call quietly did nothing is a language where this
// function returns an empty list and every test passes. Press Check.
fn main() {
    var words: [string] = []
    push(words, "collections")
    push(words, "are")
    push(words, "values")
    print(words)
}
`,
    },
    {
        name: "Derived JSON",
        mode: "run",
        source: `// '#[derive(Json)]' writes 'patient_to_json' and 'patient_from_json' at
// compile time, in Ziman, by running a generator in this same interpreter.
use json

#[derive(Json)]
struct Patient {
    name: string
    age: int
}

fn main() {
    val ada = Patient { name: "Ada", age: 36 }
    print(json.format(patient_to_json(ada)))
}
`,
    },
];
