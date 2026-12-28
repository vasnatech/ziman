"""Holds `#[derive(Json(schema: true))]` to the decoder it describes.

Run by tests/run_json_schema_tests.sh with the ziman binary and tests/integration/json_schema/cases.zm:

1. every schema is a valid Draft 2020-12 schema (`Draft202012Validator.check_schema`);
2. every document the encoder wrote for a sample is judged alike by the schema and the decoder;
3. from those samples, documents are made that the decoder should refuse -- each key dropped,
   set to null, given a value of every JSON kind and of every shape the bundled string types
   read, an unknown key added, a key the schema names added (one the encoder never writes, a
   `skip_write:` field's, included), array elements of the wrong kind -- and **the schema and the
   decoder must agree about every one**. A mismatch either way is a failure, except the three
   kinds the attributes doc names as beyond a schema: a calendar or zone the decoder checks
   (`2026-02-30`, `+19:00`, a zone name the machine's tzdata lacks), a whole number past int's
   64 bits, and the duration parser's `PT--5S`. Those are counted and printed, never silently passed;
4. each schema through `json.every_property_required` is valid, and accepts nothing the decoder
   refuses.
"""
import copy
import json
import os
import subprocess
import sys
import tempfile

import jsonschema

BIN, CASES = sys.argv[1], sys.argv[2]

# A string slot is given each of these: the shapes the bundled types read and the ones they refuse.
STRINGS = [
    "", "x", "Pending", "Circle",
    "2026-09-24", "+12026-01-01", "-2026-01-01", "12026-01-01", "2026-9-24", "20260924",
    "13:05:09", "13:05:09.5", "13:05", "13:05:09.", "13:05:09.1234567891", "13:05:09Z",
    "2026-09-24T13:05:09", "2026-09-24T13:05:09.123456789", "2026-09-24 13:05:09",
    "2026-09-24T13:05:09Z", "2026-09-24T13:05:09-00:00", "2026-09-24T13:05:09z",
    "2026-09-24T13:05:09+0200", "2026-09-24T13:05:09.5+05:30",
    "PT0S", "PT1.5S", "PT-0.500000000S", "PT1H", "P1D", "PT+5S", "PT.5S",
    "Z", "+02:00", "-05:30", "+0200", "+02", "z",
    "UTC", "Europe/Berlin",
    "123e4567-e89b-12d3-a456-426614174000", "123E4567-E89B-12D3-A456-426614174000",
    "123e4567e89b12d3a456426614174000", "123e4567-e89b-12d3-a456-42661417400g",
]
# Shaped right, refused by the decoder's own calendar, clock or zone table.
CALENDAR = ["2026-02-30", "2026-13-01", "24:00:00", "13:05:60", "2026-09-24T25:00:00",
            "2026-02-30T00:00:00Z", "+19:00", "+02:60", "2026-09-24T13:05:09+19:00",
            "Nowhere/City", "utc"]
QUIRKS = ["PT--5S"]
BEYOND_INT = [2 ** 63, -(2 ** 63) - 1, 10 ** 30]
OTHERS = [None, True, 7, -3, 3.0, 1.5, 0, [], {}, [1], {"a": 1}] + BEYOND_INT
KINDS = STRINGS + CALENDAR + QUIRKS + OTHERS
MAP_KEYS = ["007", "+5", "5 ", "x", "-0", "99999999999999999999"]


def run(*args):
    out = subprocess.run([BIN, CASES, "--", *args], capture_output=True, text=True, timeout=120)
    if out.returncode != 0:
        sys.exit(f"ziman {' '.join(args)} failed:\n{out.stderr}")
    return out.stdout


# A `ZoneId` field's key: the decoder takes the names this machine's tzdata has, which no schema
# written at compile time can list, so it is a string and any other string is a documented gap.
ZONE_KEYS = {"zone"}


def known(why):
    if isinstance(why, str) and why.startswith("zone:"):
        return True
    return why is not None and (why in CALENDAR or why in QUIRKS or why in BEYOND_INT
                                or why == "99999999999999999999")


def property_names(schema, out):
    """Every property name anywhere in `schema`: a key the encoder never writes (a `skip_write:`
    field's) is still one to add, or the checker would never ask about it."""
    if isinstance(schema, dict):
        for key, value in schema.items():
            if key == "properties" and isinstance(value, dict):
                out.update(value)
            property_names(value, out)
    elif isinstance(schema, list):
        for item in schema:
            property_names(item, out)
    return out


def mutations(doc, names, depth=0):
    """(document, the value it was given or None) for every single change below `doc`."""
    if depth > 4:
        return
    if isinstance(doc, dict):
        for key in list(doc):
            gone = dict(doc)
            del gone[key]
            yield gone, None
            for value in KINDS:
                changed = dict(doc)
                changed[key] = value
                if key in ZONE_KEYS and isinstance(value, str):
                    yield changed, "zone:" + value
                else:
                    yield changed, value if isinstance(value, (str, int)) and not isinstance(value, bool) else None
            for inner, why in mutations(doc[key], names, depth + 1):
                changed = dict(doc)
                changed[key] = inner
                yield changed, why
        for key in ["zzUnknown", "type", "value"] + MAP_KEYS + sorted(names):
            if key not in doc:
                for value in [1, None, "s"]:
                    added = dict(doc)
                    added[key] = value
                    yield added, key if key in MAP_KEYS else None
    elif isinstance(doc, list):
        for value in [None, "s", 7, 1.5, {}, []]:
            yield doc + [value], None
        if doc:
            yield doc + [copy.deepcopy(doc[0])], None
            for inner, why in mutations(doc[0], names, depth + 1):
                yield [inner] + doc[1:], why


def main():
    data = json.loads(run("schemas"))
    schemas, strict, samples = data["schemas"], data["strict"], data["samples"]
    failures = []
    for name, schema in sorted(schemas.items()):
        jsonschema.Draft202012Validator.check_schema(schema)
        jsonschema.Draft202012Validator.check_schema(strict[name])
    print(f"check_schema: {len(schemas)} schemas and {len(strict)} strict forms are valid Draft 2020-12")

    cases = []  # (type, document, why)
    seen = set()
    for name, docs in sorted(samples.items()):
        names = property_names(schemas[name], set(data["unwritten"].get(name, [])))
        for doc in docs:
            for candidate, why in [(doc, None)] + list(mutations(doc, names)) + [(None, None), ([], None), ("x", None)]:
                text = json.dumps(candidate, sort_keys=False)
                if (name, text) not in seen:
                    seen.add((name, text))
                    cases.append((name, candidate, why))
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as f:
        for name, candidate, _ in cases:
            f.write(f"{name}\t{json.dumps(candidate)}\n")
        path = f.name
    try:
        verdicts = run("decode", path).split()
    finally:
        os.unlink(path)
    if len(verdicts) != len(cases):
        sys.exit(f"decoder answered {len(verdicts)} of {len(cases)} documents")

    validators = {n: jsonschema.Draft202012Validator(s) for n, s in schemas.items()}
    strict_validators = {n: jsonschema.Draft202012Validator(s) for n, s in strict.items()}
    tally = {"both accept": 0, "both refuse": 0}
    allowed = {}
    strict_accepts = 0
    samples_valid = 0
    for (name, candidate, why), verdict in zip(cases, verdicts):
        decoder = verdict == "1"
        schema = validators[name].is_valid(candidate)
        if strict_validators[name].is_valid(candidate):
            strict_accepts += 1
            if (not decoder or not schema) and not known(why):
                failures.append(f"{name}: strict form accepts what the decoder refuses: {json.dumps(candidate)}")
        if decoder == schema:
            tally["both accept" if decoder else "both refuse"] += 1
        elif known(why):
            shown = "a zone name this machine has no tzdata for" if str(why).startswith("zone:") else repr(why)
            label = f"schema {'accepts' if schema else 'refuses'}, decoder {'accepts' if decoder else 'refuses'}: {shown}"
            allowed[label] = allowed.get(label, 0) + 1
        else:
            side = "schema accepts, decoder refuses" if schema else "decoder accepts, schema refuses"
            failures.append(f"{name}: {side}: {json.dumps(candidate)}")
    for name, docs in samples.items():
        for doc in docs:
            if validators[name].is_valid(doc):
                samples_valid += 1
    total = sum(len(d) for d in samples.values())
    print(f"samples: {samples_valid} of {total} encoder outputs validate")
    print(f"documents: {len(cases)} -- {tally['both accept']} both accept, {tally['both refuse']} both refuse, "
          f"{sum(allowed.values())} documented gaps, {len(failures)} failures")
    print(f"strict forms: {strict_accepts} documents accepted, every one by the decoder too (gaps aside)"
          if not any("strict" in f for f in failures) else "strict forms: FAILED")
    for label, count in sorted(allowed.items()):
        print(f"  gap x{count}: {label}")
    for line in failures[:40]:
        print(f"FAIL {line}")
    if failures:
        sys.exit(1)


main()
