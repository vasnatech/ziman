#!/usr/bin/env bash
# Holds `#[derive(Json(schema: true))]` to the decoder it describes, with an implementation of JSON
# Schema this project did not write: python3's `jsonschema` (Draft 2020-12). Not part of
# `make test`, because it needs that package; run by `make json-schema-if-available`, which says so
# and passes when it is missing.
#
# Why beside tests/lang/derive_json_schema.zm: that fixture pins the schema text, which says the
# generator wrote what it meant to. It cannot say the schema means what the decoder does -- that
# takes a validator, and thousands of documents both are asked about. See
# tests/integration/json_schema/check.py for what is asked.
#
# Usage: tests/run_json_schema_tests.sh [ziman-binary]
set -uo pipefail
cd "$(dirname "$0")/.."

BIN=${1:-./ziman}
exec python3 -I tests/integration/json_schema/check.py "$BIN" tests/integration/json_schema/cases.zm
