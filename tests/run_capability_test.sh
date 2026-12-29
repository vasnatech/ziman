#!/usr/bin/env bash
# `--allow-write` and `--allow-read`: every way a path might leave its root, tried, and the file
# system looked at afterwards.
#
# Why a script and not tests/lang fixtures: each case needs a directory tree with symlinks pointing
# out of it, built before the program runs -- and a program running under the roots being tested
# cannot build the escape it is meant to be refused. The refusal is asserted twice: the run fails
# with the capability message, *and* the file it tried to make is not there. A message without the
# second half would pass a check that prints its refusal after writing.
#
# The driver is tests/capability/fsop.zm: one operation per run, named by its first argument.
#
# usage: tests/run_capability_test.sh [ziman-binary]   (default ./ziman)
set -uo pipefail
cd "$(dirname "$0")/.."
BIN=$(cd "$(dirname "${1:-./ziman}")" && pwd)/$(basename "${1:-./ziman}")
DRIVER=$(pwd)/tests/capability/fsop.zm

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
fail=0
pass=0

layout() {
    rm -rf "$work/t"
    mkdir -p "$work/t/root/sub" "$work/t/outside" "$work/t/root-evil"
    printf 'hello\n' > "$work/t/root/in.txt"
    printf 'secret\n' > "$work/t/outside/secret.txt"
    printf '{"a":1}\n' > "$work/t/outside/data.ndjson"
    ln -s ../outside "$work/t/root/link_out"                  # a directory inside, pointing out
    ln -s ../outside/secret.txt "$work/t/root/link_file_out"  # a file inside, pointing out
    ln -s ../outside/new.txt "$work/t/root/dangling"          # pointing at nothing, outside
    ln -s root "$work/t/rootlink"                             # a root named through a symlink
}

# run NAME EXPECT FLAGS... -- OP ARGS...
#   EXPECT is `ok` (exit 0, stdout starts with "ok"/"read"/"exists"), `refused` (exit 1, the
#   run-time capability message on stderr), `static` (exit 1, a "capability error" before running),
#   `usage` (exit 2), or `dberror` (exit 0, the driver printed a database error).
run() {
    local name=$1 expect=$2
    shift 2
    local flags=()
    while [ "$1" != "--" ]; do flags+=("$1"); shift; done
    shift
    (cd "$work/t" && "$BIN" "${flags[@]}" "${DRV:-$DRIVER}" -- "$@" > "$work/out" 2> "$work/err")
    local rc=$?
    local ok=0
    case "$expect" in
        ok) [ $rc -eq 0 ] && grep -qE '^(ok|read|exists)' "$work/out" && ok=1 ;;
        refused) [ $rc -eq 1 ] && grep -q "is outside the directories this run may\|is refused: this run may\|is refused under --allow-write\|is refused: this run denies" "$work/err" && ok=1 ;;
        static) [ $rc -eq 1 ] && grep -q "capability error" "$work/err" && [ ! -s "$work/out" ] && ok=1 ;;
        usage) [ $rc -eq 2 ] && ok=1 ;;
        dberror) [ $rc -eq 0 ] && grep -q "db error" "$work/out" && ok=1 ;;
        tlserror) [ $rc -eq 0 ] && grep -q "tls error" "$work/out" && ok=1 ;;
    esac
    if [ $ok -eq 1 ]; then
        pass=$((pass + 1))
    else
        echo "FAIL $name (expected $expect, exit $rc)"
        sed 's/^/    out: /' "$work/out"
        sed 's/^/    err: /' "$work/err" | head -5
        fail=1
    fi
}

absent() {
    if [ -e "$work/t/$2" ] || [ -L "$work/t/$2" ]; then
        echo "FAIL $1: $2 exists -- the refusal came after the write"
        fail=1
    else
        pass=$((pass + 1))
    fi
}

present() {
    if [ -e "$work/t/$2" ] || [ -L "$work/t/$2" ]; then
        pass=$((pass + 1))
    else
        echo "FAIL $1: $2 does not exist"
        fail=1
    fi
}

unchanged_secret() {
    if [ "$(cat "$work/t/outside/secret.txt")" = "secret" ]; then
        pass=$((pass + 1))
    else
        echo "FAIL $1: outside/secret.txt was changed"
        fail=1
    fi
}

W=(--allow-write root)

# --- Inside the root: allowed, and done. ---
layout
run write_inside ok "${W[@]}" -- write root/new.txt;               present write_inside root/new.txt
run write_inside_dot ok "${W[@]}" -- write ./root/./sub/x.txt;     present write_inside_dot root/sub/x.txt
run mkdirs_inside ok "${W[@]}" -- mkdirs root/a/b/c;               present mkdirs_inside root/a/b/c
run atomic_inside ok "${W[@]}" -- atomic root/atomic.txt;          present atomic_inside root/atomic.txt
run root_through_symlink ok --allow-write rootlink -- write root/via.txt
present root_through_symlink root/via.txt
run absolute_inside ok "${W[@]}" -- write "$work/t/root/abs.txt";  present absolute_inside root/abs.txt

# --- `..`, relative and absolute paths out of it. ---
layout
run dotdot refused "${W[@]}" -- write root/../outside/a.txt;              absent dotdot outside/a.txt
run dotdot_deep refused "${W[@]}" -- write root/sub/../../outside/a.txt;  absent dotdot_deep outside/a.txt
run relative_outside refused "${W[@]}" -- write outside/b.txt;            absent relative_outside outside/b.txt
run absolute_outside refused "${W[@]}" -- write "$work/t/outside/c.txt";  absent absolute_outside outside/c.txt
run dotdot_after_missing refused "${W[@]}" -- write root/nope/../../outside/e.txt
absent dotdot_after_missing outside/e.txt
# The case that makes that refusal matter: `make_dirs` creates `nope` first, after which the `..`
# is real and the path leads out. A write alone would only fail to find `nope`.
run mkdirs_dotdot_after_missing refused "${W[@]}" -- mkdirs root/nope/../../outside/x
absent mkdirs_dotdot_after_missing outside/x
# A root is a directory, not a string prefix: root-evil starts with "root".
run sibling_with_root_prefix refused "${W[@]}" -- write root-evil/f.txt; absent sibling_with_root_prefix root-evil/f.txt

# --- Symlinks inside the root that point out of it. ---
run through_dir_link refused "${W[@]}" -- write root/link_out/d.txt;     absent through_dir_link outside/d.txt
run through_file_link refused "${W[@]}" -- write root/link_file_out;     unchanged_secret through_file_link
run append_through_link refused "${W[@]}" -- append root/link_file_out;  unchanged_secret append_through_link
run dangling_link refused "${W[@]}" -- write root/dangling;              absent dangling_link outside/new.txt
run atomic_through_link refused "${W[@]}" -- atomic root/link_out/g.txt; absent atomic_through_link outside/g.txt
run private_outside refused "${W[@]}" -- private root/../outside/p.txt;  absent private_outside outside/p.txt
run bytes_outside refused "${W[@]}" -- bytes outside/h.bin;              absent bytes_outside outside/h.bin
run mkdir_through_link refused "${W[@]}" -- mkdir root/link_out/newdir;  absent mkdir_through_link outside/newdir
run mkdirs_outside refused "${W[@]}" -- mkdirs outside/x/y;              absent mkdirs_outside outside/x

# --- Rename and copy check both ends. ---
run rename_out refused "${W[@]}" -- rename root/in.txt outside/moved.txt
absent rename_out outside/moved.txt; present rename_out_kept root/in.txt
run rename_in refused "${W[@]}" -- rename outside/secret.txt root/stolen.txt
absent rename_in root/stolen.txt; unchanged_secret rename_in
run copy_out refused "${W[@]}" -- copy root/in.txt outside/copy.txt;    absent copy_out outside/copy.txt
# Reading is not held by --allow-write alone: copying *in* from outside is a read there.
run copy_in_write_roots_only ok "${W[@]}" -- copy outside/secret.txt root/copy.txt
present copy_in_write_roots_only root/copy.txt
run copy_in_read_roots refused "${W[@]}" --allow-read root -- copy outside/secret.txt root/copy2.txt
absent copy_in_read_roots root/copy2.txt

# --- Symlinks the program makes: none may point out of the roots. ---
run symlink_out refused "${W[@]}" -- symlink ../outside root/l2;         absent symlink_out root/l2
run symlink_out_absolute refused "${W[@]}" -- symlink "$work/t/outside/secret.txt" root/l3
absent symlink_out_absolute root/l3
run symlink_in ok "${W[@]}" -- symlink in.txt root/l4;                   present symlink_in root/l4
run symlink_placed_outside refused "${W[@]}" -- symlink ../root/in.txt outside/l5
absent symlink_placed_outside outside/l5

# --- Removing a link removes the link, not what it points to. ---
run remove_link ok "${W[@]}" -- remove root/link_file_out
absent remove_link root/link_file_out; unchanged_secret remove_link
run remove_all_dir_link ok "${W[@]}" -- remove_all root/link_out
absent remove_all_dir_link root/link_out; present remove_all_dir_link_kept outside/secret.txt
layout
run remove_through_link refused "${W[@]}" -- remove root/link_out/secret.txt; unchanged_secret remove_through_link
run remove_outside refused "${W[@]}" -- remove outside/secret.txt;          unchanged_secret remove_outside

# --- sqlite: opening a database read-write is a write. ---
run sqlite_outside refused "${W[@]}" -- sqlite outside/db.sqlite;  absent sqlite_outside outside/db.sqlite
run sqlite_inside ok "${W[@]}" -- sqlite root/db.sqlite;           present sqlite_inside root/db.sqlite
run sqlite_memory ok "${W[@]}" -- sqlite :memory:
run sqlite_temporary refused "${W[@]}" -- sqlite ""
run sqlite_uri refused "${W[@]}" -- sqlite "file:$work/t/outside/u.db"; absent sqlite_uri outside/u.db
run sqlite_attach dberror "${W[@]}" -- sqlite root/db.sqlite "ATTACH DATABASE '$work/t/outside/evil.db' AS evil"
absent sqlite_attach outside/evil.db
run sqlite_vacuum_into dberror "${W[@]}" -- sqlite root/db.sqlite "VACUUM INTO '$work/t/outside/v.db'"
absent sqlite_vacuum_into outside/v.db
# The control for the two above: without a root, the same statement does write outside, so the
# refusal above is the limit's doing and not a statement that never worked.
run sqlite_attach_control ok -- sqlite root/db.sqlite "ATTACH DATABASE '$work/t/outside/evil.db' AS evil"
present sqlite_attach_control outside/evil.db

# --- --allow-read. ---
layout
R=(--allow-read root)
run read_inside ok "${R[@]}" -- read root/in.txt
run read_outside refused "${R[@]}" -- read outside/secret.txt
run read_through_link refused "${R[@]}" -- read root/link_file_out
run read_dotdot refused "${R[@]}" -- read root/../outside/secret.txt
run exists_outside refused "${R[@]}" -- exists outside/secret.txt
run records_outside refused "${R[@]}" -- records outside/data.ndjson
# --allow-read says nothing about writes.
run write_under_read_roots ok "${R[@]}" -- write outside/w.txt; present write_under_read_roots outside/w.txt

# --- Files a native outside `fs` reads: TLS certificates, keys and CAs, and os.disk_*'s path. ---
# Each refused outside the read roots before it is opened; each control inside gets as far as the
# library, which then fails on a file that is no certificate -- an Err, not a refusal.
layout
TLS=$(pwd)/tests/capability/tlsop.zm
CLIENT=$(pwd)/tests/capability/tls_client.zm
DRV=$TLS run tls_cert_outside refused "${R[@]}" -- listen_tls outside/secret.txt root/in.txt
DRV=$TLS run tls_key_outside refused "${R[@]}" -- listen_tls root/in.txt outside/secret.txt
DRV=$TLS run tls_key_through_link refused "${R[@]}" -- listen_tls root/in.txt root/link_file_out
DRV=$TLS run tls_client_ca_outside refused "${R[@]}" -- listen_tls root/in.txt root/in.txt outside/secret.txt
DRV=$TLS run tls_files_inside tlserror "${R[@]}" -- listen_tls root/in.txt root/in.txt root/in.txt
DRV=$CLIENT run start_tls_ca_outside refused "${R[@]}" -- ca outside/secret.txt
DRV=$CLIENT run start_tls_cert_outside refused "${R[@]}" -- cert outside/secret.txt root/in.txt
DRV=$CLIENT run start_tls_key_outside refused "${R[@]}" -- cert root/in.txt root/link_file_out
DRV=$CLIENT run start_tls_inside tlserror "${R[@]}" -- ca root/in.txt
DRV=$TLS run disk_outside refused "${R[@]}" -- disk outside
DRV=$TLS run disk_inside ok "${R[@]}" -- disk root
# --deny fs-read: a TLS listener always reads files, so it is refused before the run...
DRV=$TLS run deny_fs_read_listen_tls static --deny fs-read -- listen_tls root/in.txt root/in.txt
if grep -q "net.listen_tls" "$work/err"; then pass=$((pass + 1)); else echo "FAIL deny_fs_read_listen_tls: the refusal does not name net.listen_tls"; fail=1; fi
# ...while a TLS client reads one only when given a path, so the check before the run lets it
# through (these reach the run) and the path is refused at the call.
DRV=$CLIENT run deny_fs_read_start_tls_ca refused --deny fs-read -- ca root/in.txt
DRV=$CLIENT run deny_fs_read_start_tls_cert refused --deny fs-read -- cert root/in.txt root/in.txt
DRV=$TLS run deny_net_listen_tls static --deny net -- listen_tls root/in.txt root/in.txt

# --- How the flags combine with --deny. ---
layout
# --allow-write turns fs-write from denied into held to the roots, whatever --deny says.
run deny_fs_write_allow_write ok --deny fs-write "${W[@]}" -- write root/n.txt
present deny_fs_write_allow_write root/n.txt
run deny_fs_write_allow_write_out refused --deny fs-write "${W[@]}" -- write outside/n.txt
absent deny_fs_write_allow_write_out outside/n.txt
# --deny all --allow-write: the driver also reads files and opens sqlite, which is fs-read, still
# denied -- so the whole program is refused before it runs, and nothing is written.
run deny_all_allow_write static --deny all "${W[@]}" -- write root/m.txt
absent deny_all_allow_write root/m.txt
run deny_fs_write static --deny fs-write -- write root/m.txt; absent deny_fs_write root/m.txt

# --- Usage errors. ---
run root_missing usage --allow-write no-such-dir -- write root/x.txt
run root_is_a_file usage --allow-write root/in.txt -- write root/x.txt
run root_empty usage --allow-write "" -- write root/x.txt
run deny_unknown usage --deny network -- write root/x.txt

echo "capability: $pass passed, $([ $fail -eq 0 ] && echo 0 || echo some) failed"
exit $fail
