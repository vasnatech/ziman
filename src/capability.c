/* `realpath` and `lstat` are XSI; see native_fs.c's first lines for why this spelling rather than
 * bare POSIX or _GNU_SOURCE. */
#define _XOPEN_SOURCE 700
#include "capability.h"

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "error.h"
#include "receipt.h"
#include "xalloc.h"

/* **The classes.** One name per kind of thing a program can reach beyond the values it holds and
 * the stdin/stdout it was handed. Chosen from a survey of every registered native (2026-12-28,
 * 440 of them), not in the abstract: a class exists where some native needs it, and each is a
 * thing a person running somebody else's program might reasonably want to forbid on its own.
 *
 * - `net`, `process`, `fs-write`, `fs-read`: the envelope everyone asks for first.
 * - `env` is environment variables alone, because that is where tokens and keys live. It is not
 *   the machine's facts, which are:
 * - `sysinfo`: host name, working directory, CPU, memory, disk, load. They are not secrets, but
 *   they identify the machine and differ between runs, and `os.cpu_count()` must not be refused
 *   by a deny written to keep `AWS_SECRET_ACCESS_KEY` in.
 * - `ui`: the desktop session -- windows, the clipboard, the input-method and accessibility buses.
 *   A terminal is not here: it is the program's own stdin/stdout.
 * - `clock` and `random`: what makes two runs of one program differ. Neither is dangerous; both
 *   are what a run that must be reproducible denies. `sleep` reads nothing and is pure.
 *
 * There is no `db`: sqlite is a file (`fs-write`), Postgres and MySQL are sockets (`net`), and a
 * class for the same effect reached a second way would let one of the two spellings be forgotten.
 * There is no `ffi`: no native loads foreign code. */
static const struct {
    const char *name;
    int bit;
    const char *does;
} CLASSES[] = {
    {"net", CAP_NET, "reaches the network"},
    {"process", CAP_PROCESS, "starts or signals other processes"},
    {"fs-write", CAP_FS_WRITE, "creates, changes or deletes files"},
    {"fs-read", CAP_FS_READ, "reads files or directories"},
    {"env", CAP_ENV, "reads or sets environment variables"},
    {"sysinfo", CAP_SYSINFO, "reads facts about the machine (host name, working directory, CPU, memory, disk)"},
    {"ui", CAP_UI, "uses the desktop session (windows, clipboard, input method, accessibility)"},
    {"clock", CAP_CLOCK, "reads the clock"},
    {"random", CAP_RANDOM, "draws from the system's random source"},
};
#define N_CLASSES ((int)(sizeof CLASSES / sizeof CLASSES[0]))

/* **Every registered native, by the name it is registered under, and its class.** The one place
 * this is decided. 0 is pure.
 *
 * **Fail closed.** A native registered and not named here is CAP_UNCLASSIFIED, which every policy
 * refuses, and `ziman --capabilities` -- which `make check-fast` runs -- exits 1 while one exists.
 * So adding a native without deciding its class fails the gate, and if that were ever skipped the
 * native would be refused under any --deny rather than allowed under all of them.
 *
 * Keyed by the registered C symbol, not the declared Ziman name: `native_resolve_decl` turns a
 * declaration into this symbol (with its world prefix), so a program cannot reach a native under a
 * name the table does not see. */
static const struct {
    const char *name;
    int caps;
} NATIVES[] = {
    /* The prelude: collections, text, parsing, iteration. Pure computation over values the program
     * already holds. */
    {"array_concat", 0},
    {"array_filter", 0},
    {"array_flat_map", 0},
    {"array_insert", 0},
    {"array_map", 0},
    {"array_push", 0},
    {"array_remove", 0},
    {"array_reverse", 0},
    {"array_set", 0},
    {"array_slice", 0},
    {"array_swap", 0},
    {"array_to_mutable_set", 0},
    {"array_to_set", 0},
    {"byte_iter", 0},
    {"byte_len", 0},
    {"bytes_index_of", 0},
    {"bytes_to_string", 0},
    {"camel_case", 0},
    {"char_iter", 0},
    {"chars", 0},
    {"clear", 0},
    {"contains", 0},
    {"ends_with", 0},
    {"equals_ignore_case", 0},
    {"guard_new", 0},
    {"is_blank", 0},
    {"is_char_at", 0},
    {"is_empty", 0},
    {"is_sortable_scalars", 0},
    {"iter", 0},
    {"iter_close", 0},
    {"iter_from", 0},
    {"iter_next", 0},
    {"join", 0},
    {"kebab_case", 0},
    {"len", 0},
    {"map_filter", 0},
    {"map_get", 0},
    {"map_get_or", 0},
    {"map_keys", 0},
    {"map_keys_set", 0},
    {"map_merge", 0},
    {"map_remove", 0},
    {"map_remove_all", 0},
    {"map_remove_keys", 0},
    {"map_set", 0},
    {"map_values", 0},
    {"mutable_array_concat", 0},
    {"mutable_array_filled", 0},
    {"mutable_array_filter", 0},
    {"mutable_array_insert", 0},
    {"mutable_array_narrow", 0},
    {"mutable_array_new", 0},
    {"mutable_array_push", 0},
    {"mutable_array_remove", 0},
    {"mutable_array_slice", 0},
    {"mutable_array_sort_with", 0},
    {"mutable_array_swap", 0},
    {"mutable_array_to_mutable_set", 0},
    {"mutable_array_to_set", 0},
    {"mutable_get", 0},
    {"mutable_map_get", 0},
    {"mutable_map_get_or", 0},
    {"mutable_map_merge", 0},
    {"mutable_map_new", 0},
    {"mutable_map_remove", 0},
    {"mutable_map_remove_all", 0},
    {"mutable_map_set", 0},
    {"mutable_new", 0},
    {"mutable_set", 0},
    {"mutable_set_add", 0},
    {"mutable_set_difference", 0},
    {"mutable_set_intersect", 0},
    {"mutable_set_is_subset", 0},
    {"mutable_set_new", 0},
    {"mutable_set_remove", 0},
    {"mutable_set_remove_all", 0},
    {"mutable_set_to_array", 0},
    {"mutable_set_to_mutable_array", 0},
    {"mutable_set_union", 0},
    {"mutable_string_append", 0},
    {"mutable_string_append_byte", 0},
    {"mutable_string_char_at", 0},
    {"mutable_string_index_of", 0},
    {"mutable_string_is_alpha", 0},
    {"mutable_string_is_alpha_numeric", 0},
    {"mutable_string_is_char", 0},
    {"mutable_string_is_digit", 0},
    {"mutable_string_is_numeric", 0},
    {"mutable_string_last_index_of", 0},
    {"mutable_string_new", 0},
    {"mutable_string_set", 0},
    {"parse_bigint", 0},
    {"parse_decimal", 0},
    {"parse_float", 0},
    {"parse_int", 0},
    {"pascal_case", 0},
    {"permute", 0},
    {"replace", 0},
    {"set_add", 0},
    {"set_difference", 0},
    {"set_filter", 0},
    {"set_intersect", 0},
    {"set_is_subset", 0},
    {"set_remove", 0},
    {"set_remove_all", 0},
    {"set_to_array", 0},
    {"set_to_mutable_array", 0},
    {"set_union", 0},
    {"snake_case", 0},
    {"snapshot", 0},
    {"sort_positions", 0},
    {"sort_scalar_order", 0},
    {"sort_scalars", 0},
    {"split", 0},
    {"starts_with", 0},
    {"string_char_at", 0},
    {"string_concat", 0},
    {"string_index_of", 0},
    {"string_is_alpha", 0},
    {"string_is_alpha_numeric", 0},
    {"string_is_char", 0},
    {"string_is_digit", 0},
    {"string_is_numeric", 0},
    {"string_last_index_of", 0},
    {"string_reverse", 0},
    {"string_to_bytes", 0},
    {"string_truncate", 0},
    {"substring", 0},
    {"to_lower", 0},
    {"to_upper", 0},
    {"trim", 0},
    {"upper_kebab_case", 0},
    {"upper_snake_case", 0},

    /* The accessibility bus: a D-Bus connection to the desktop session that publishes what a window
     * shows and speaks announcements. `ui`, with the window it describes. */
    {"atspi::announce_raw", CAP_UI},
    {"atspi::publish_raw", CAP_UI},
    {"atspi::pump_raw", CAP_UI},

    /* Bit operations. Pure. */
    {"bits::bigint_and", 0},
    {"bits::bigint_bit_length", 0},
    {"bits::bigint_not", 0},
    {"bits::bigint_or", 0},
    {"bits::bigint_popcount", 0},
    {"bits::bigint_shift_left", 0},
    {"bits::bigint_shift_right", 0},
    {"bits::bigint_xor", 0},
    {"bits::byte_and", 0},
    {"bits::byte_not", 0},
    {"bits::byte_or", 0},
    {"bits::byte_popcount", 0},
    {"bits::byte_shift_left", 0},
    {"bits::byte_shift_right", 0},
    {"bits::byte_xor", 0},
    {"bits::int_and", 0},
    {"bits::int_not", 0},
    {"bits::int_or", 0},
    {"bits::int_popcount", 0},
    {"bits::int_shift_left", 0},
    {"bits::int_shift_right", 0},
    {"bits::int_xor", 0},

    /* Reading the time is `clock`: it is the commonest reason two runs of one program differ, and a
     * run that must be reproducible denies it. `sleep_millis` reads nothing and only waits, so it is
     * pure. */
    {"clock::monotonic_millis", CAP_CLOCK},
    {"clock::now_http_date", CAP_CLOCK},
    {"clock::now_iso", CAP_CLOCK},
    {"clock::now_raw", CAP_CLOCK},
    {"clock::sleep_millis", 0},

    /* Compression of bytes in memory. Pure. */
    {"compress::compress_raw", 0},
    {"compress::decompress_raw", 0},

    /* Hashes, MACs and key derivation are pure functions of their inputs. The four that draw from
     * the system's random source -- a bcrypt salt, an AES-GCM nonce, a fresh key, an ECDSA
     * signature's nonce -- are `random`, for the reason `random.bytes` is. */
    {"crypto::aes_gcm_decrypt", 0},
    {"crypto::aes_gcm_encrypt", CAP_RANDOM},
    {"crypto::argon2id_raw", 0},
    {"crypto::bcrypt_native", CAP_RANDOM},
    {"crypto::bcrypt_verify", 0},
    {"crypto::bytes_equal", 0},
    {"crypto::bytes_xor", 0},
    {"crypto::ecdsa_p256_generate", CAP_RANDOM},
    {"crypto::ecdsa_p256_public_pem", 0},
    {"crypto::ecdsa_p256_public_point", 0},
    {"crypto::ecdsa_p256_sign", CAP_RANDOM},
    {"crypto::ecdsa_p256_verify", 0},
    {"crypto::hmac_sha1", 0},
    {"crypto::hmac_sha256", 0},
    {"crypto::hmac_sha384", 0},
    {"crypto::hmac_sha512", 0},
    {"crypto::pbkdf2_hmac_sha256", 0},
    {"crypto::pbkdf2_hmac_sha512", 0},
    {"crypto::sha1", 0},
    {"crypto::sha256", 0},
    {"crypto::sha384", 0},
    {"crypto::sha512", 0},

    /* A cell scanner over a string. Pure. */
    {"csv::scan_cells", 0},

    /* Base64. Pure. */
    {"encoding::base64_decode", 0},
    {"encoding::base64_encode", 0},
    {"encoding::base64url_decode", 0},
    {"encoding::base64url_encode", 0},

    /* The file system. Everything that creates, changes or deletes an entry is `fs-write`;
     * everything that reads one, lists one or asks whether one exists is `fs-read` (a probe for a
     * file's existence is a read: it tells the program something about the disk). `copy_file` is
     * both. These are the natives `--allow-write` and `--allow-read` hold to their directories. */
    {"fs::append_bytes_raw", CAP_FS_WRITE},
    {"fs::append_text_raw", CAP_FS_WRITE},
    {"fs::chunks_raw", CAP_FS_READ},
    {"fs::copy_file_raw", CAP_FS_READ | CAP_FS_WRITE},
    {"fs::exists", CAP_FS_READ},
    {"fs::is_dir", CAP_FS_READ},
    {"fs::is_file", CAP_FS_READ},
    {"fs::is_symlink", CAP_FS_READ},
    {"fs::lines_raw", CAP_FS_READ},
    {"fs::list_dir_raw", CAP_FS_READ},
    {"fs::make_dir_raw", CAP_FS_WRITE},
    {"fs::make_dirs_raw", CAP_FS_WRITE},
    {"fs::make_symlink_raw", CAP_FS_WRITE},
    {"fs::modified_seconds_raw", CAP_FS_READ},
    {"fs::read_bytes_raw", CAP_FS_READ},
    {"fs::read_link_raw", CAP_FS_READ},
    {"fs::read_text_raw", CAP_FS_READ},
    {"fs::real_path_raw", CAP_FS_READ},
    {"fs::remove_all_raw", CAP_FS_WRITE},
    {"fs::remove_raw", CAP_FS_WRITE},
    {"fs::rename_raw", CAP_FS_WRITE},
    {"fs::size_raw", CAP_FS_READ},
    {"fs::walk_raw", CAP_FS_READ},
    {"fs::write_bytes_raw", CAP_FS_WRITE},
    {"fs::write_text_atomic_raw", CAP_FS_WRITE},
    {"fs::write_text_private_raw", CAP_FS_WRITE},
    {"fs::write_text_raw", CAP_FS_WRITE},

    /* Header-syntax validators over strings. Pure: the HTTP client and server reach the network
     * through `net`. */
    {"http::is_field_value", 0},
    {"http::is_token", 0},

    /* The input method: a D-Bus connection to the desktop session's IBus daemon. `ui`. */
    {"ibus::close_raw", CAP_UI},
    {"ibus::focus_raw", CAP_UI},
    {"ibus::key_raw", CAP_UI},
    {"ibus::kinds_raw", CAP_UI},
    {"ibus::numbers_raw", CAP_UI},
    {"ibus::open_raw", CAP_UI},
    {"ibus::pump_raw", CAP_UI},
    {"ibus::reset_raw", CAP_UI},
    {"ibus::texts_raw", CAP_UI},
    {"ibus::where_raw", CAP_UI},

    /* PNG and JPEG codecs over bytes in memory. Pure: the image module reads and writes files
     * through `fs`. */
    {"image::crc32_raw", 0},
    {"image::jpeg_decode_raw", 0},
    {"image::jpeg_encode_raw", 0},
    {"image::png_filtered_rows", 0},
    {"image::png_inflated_size", 0},
    {"image::png_pixels", 0},

    /* Standard input. Not a capability: stdin and stdout are what the person running the program
     * handed it, and `--deny` is about what it reaches beyond them. */
    {"io::stdin_read", 0},

    /* Parsing and printing over strings and bytes. Pure. */
    {"json::parse_bytes_native", 0},
    {"json::parse_native", 0},
    {"json::to_string_native", 0},

    /* Collation and names from the C library's own locale data. Pure: `default_raw`/`env_name_raw`
     * read only the LANG/LC_* variables, which name a language rather than hold a secret, and
     * denying `env` should not change how a program sorts. */
    {"locale::collate_raw", 0},
    {"locale::day_name_raw", 0},
    {"locale::default_raw", 0},
    {"locale::env_name_raw", 0},
    {"locale::first_weekday_raw", 0},
    {"locale::month_name_raw", 0},
    {"locale::name_raw", 0},
    {"locale::open_raw", 0},
    {"locale::radix_raw", 0},
    {"locale::root_raw", 0},
    {"locale::set_default_raw", 0},
    {"locale::thousep_raw", 0},

    /* Pure. */
    {"math::abs", 0},
    {"math::acos", 0},
    {"math::asin", 0},
    {"math::atan", 0},
    {"math::atan2", 0},
    {"math::ceil_float", 0},
    {"math::cos", 0},
    {"math::decimal_ceil", 0},
    {"math::decimal_floor", 0},
    {"math::decimal_pow", 0},
    {"math::decimal_round", 0},
    {"math::exp", 0},
    {"math::float_ceil", 0},
    {"math::float_floor", 0},
    {"math::float_pow", 0},
    {"math::float_round", 0},
    {"math::floor_float", 0},
    {"math::log", 0},
    {"math::log10", 0},
    {"math::log2", 0},
    {"math::max", 0},
    {"math::min", 0},
    {"math::round_float", 0},
    {"math::sign", 0},
    {"math::sin", 0},
    {"math::sqrt", 0},
    {"math::tan", 0},

    /* An in-process registry of counters. Pure: nothing leaves the process until a program serves
     * it, which is `net`. */
    {"metrics::add_at_raw", 0},
    {"metrics::add_raw", 0},
    {"metrics::declare_raw", 0},
    {"metrics::gauge_add_at_raw", 0},
    {"metrics::gauge_add_raw", 0},
    {"metrics::observe_at_raw", 0},
    {"metrics::observe_raw", 0},
    {"metrics::render_raw", 0},
    {"metrics::reset_raw", 0},
    {"metrics::runtime_collections_raw", 0},
    {"metrics::runtime_heap_bytes_raw", 0},
    {"metrics::series_raw", 0},
    {"metrics::set_at_raw", 0},
    {"metrics::set_raw", 0},

    /* `records_raw` opens a file by path and streams it, so it is `fs-read` and held to `--allow-
     * read`. */
    {"ndjson::records_raw", CAP_FS_READ},

    /* Sockets, TCP, TLS and Unix-domain. All of it `net`, including the housekeeping natives
     * (`close_raw`, the idle pool), which only ever see a socket a `net` call made. Postgres and
     * MySQL are pure Ziman over these, so `--deny net` covers them. */
    {"net::accept_raw", CAP_NET},
    {"net::close_raw", CAP_NET},
    {"net::connect_raw", CAP_NET},
    {"net::connect_timeout_raw", CAP_NET},
    {"net::connect_unix_raw", CAP_NET},
    {"net::idle_clear_raw", CAP_NET},
    {"net::idle_put_raw", CAP_NET},
    {"net::idle_take_raw", CAP_NET},
    {"net::listen_raw", CAP_NET},
    /* A TLS listener always reads its certificate and key (and a client-CA file when given): files
     * the program names, so fs-read as well, and each path held to --allow-read at the call. */
    {"net::listen_tls_raw", CAP_NET | CAP_FS_READ},
    {"net::listen_unix_raw", CAP_NET},
    {"net::listener_port_raw", CAP_NET},
    {"net::negotiated_protocol_raw", CAP_NET},
    {"net::peer_address_raw", CAP_NET},
    {"net::peer_certificate_raw", CAP_NET},
    {"net::read_exact_raw", CAP_NET},
    {"net::read_raw", CAP_NET},
    {"net::read_text_raw", CAP_NET},
    {"net::set_timeout_raw", CAP_NET},
    /* Not fs-read: it reads a file only when given a CA, certificate or key path -- the system's
     * own trust store is not the program's choice -- so under --deny fs-read the path is refused
     * at the call (capability_fs_path), and a plain HTTPS client is not refused before it runs. */
    {"net::start_tls_raw", CAP_NET},
    {"net::wait_readable_raw", CAP_NET},
    {"net::write_raw", CAP_NET},
    {"net::write_text_raw", CAP_NET},

    /* Number formatting and byte layouts. Pure. */
    {"number::byte_from_hex", 0},
    {"number::byte_to_hex", 0},
    {"number::bytes_from_hex", 0},
    {"number::bytes_to_hex", 0},
    {"number::f32_from_bytes", 0},
    {"number::f64_from_bytes", 0},
    {"number::f64_to_bytes", 0},
    {"number::float_to_text", 0},
    {"number::i32_from_bytes", 0},
    {"number::i64_from_bytes", 0},
    {"number::int_from_hex", 0},
    {"number::int_to_hex", 0},
    {"number::u16_from_bytes", 0},
    {"number::u16_to_bytes", 0},
    {"number::u32_from_bytes", 0},
    {"number::u32_to_bytes", 0},

    /* Split three ways. `getenv_raw` and `set_env` are `env`: environment variables are where tokens
     * and keys live. The machine's own facts -- host name, working directory, CPU, memory, disk,
     * load, uptime, this process's figures -- are `sysinfo`: they read nothing the program was
     * given, and they identify the machine. Arguments, exit, stdout/stderr, the collector and the
     * shutdown flag are the program's own and pure. */
    {"os::arch", 0},
    {"os::args", 0},
    {"os::collect_garbage", 0},
    {"os::collector_enabled", 0},
    {"os::cpu_count", CAP_SYSINFO},
    {"os::cpu_times_raw", CAP_SYSINFO},
    {"os::cwd_raw", CAP_SYSINFO},
    /* A path the program names, and whether it exists is in the answer -- as `fs.exists` is a read. */
    {"os::disk_free", CAP_SYSINFO | CAP_FS_READ},
    {"os::disk_total", CAP_SYSINFO | CAP_FS_READ},
    {"os::disk_used", CAP_SYSINFO | CAP_FS_READ},
    {"os::exit", 0},
    {"os::getenv_raw", CAP_ENV},
    {"os::hostname", CAP_SYSINFO},
    {"os::install_shutdown_handler", 0},
    {"os::load_average", CAP_SYSINFO},
    {"os::memory_available", CAP_SYSINFO},
    {"os::memory_total", CAP_SYSINFO},
    {"os::name", 0},
    {"os::open_descriptors", CAP_SYSINFO},
    {"os::pid", CAP_SYSINFO},
    {"os::process_cpu_seconds", CAP_SYSINFO},
    {"os::process_memory", CAP_SYSINFO},
    {"os::process_uptime_seconds", CAP_SYSINFO},
    {"os::set_env", CAP_ENV},
    {"os::shutdown_requested", 0},
    {"os::thread_count", CAP_SYSINFO},
    {"os::uptime_seconds", CAP_SYSINFO},
    {"os::write_stderr", 0},
    {"os::write_stdout", 0},

    /* A float formatter shared with sqlite. Pure. */
    {"pg::float_to_text", 0},

    /* Starting, waiting for and signalling child processes: `process`. A child is outside every
     * other check here, so a run that denies anything should usually deny this too. */
    {"process::interrupt_raw", CAP_PROCESS},
    {"process::kill_raw", CAP_PROCESS},
    {"process::pid_raw", CAP_PROCESS},
    {"process::release_raw", CAP_PROCESS},
    {"process::start_raw", CAP_PROCESS},
    {"process::terminate_raw", CAP_PROCESS},
    {"process::wait_for_raw", CAP_PROCESS},
    {"process::wait_raw", CAP_PROCESS},

    /* The system's random source. `random`: denied, a program draws nothing that differs between
     * runs. */
    {"random::bytes", CAP_RANDOM},

    /* Pixel compositing in memory. Pure. */
    {"raster::add_span", 0},
    {"raster::clear_premul", 0},
    {"raster::clear_range", 0},
    {"raster::composite_row_flat", 0},
    {"raster::composite_row_gradient", 0},
    {"raster::composite_row_image", 0},
    {"raster::composite_span_flat", 0},
    {"raster::row_coverage_raw", 0},
    {"raster::to_bytes_premul", 0},

    /* Pure. */
    {"regex::compile_raw", 0},
    {"regex::group_count_raw", 0},
    {"regex::group_names_raw", 0},
    {"regex::search_all_raw", 0},
    {"regex::search_raw", 0},

    /* In-process connection and rate counters for the HTTP server, and a malloc tuning knob. Pure:
     * the server's sockets are `net`. */
    {"server::bound_malloc_arenas", 0},
    {"server::conn_acquire_raw", 0},
    {"server::conn_count_raw", 0},
    {"server::conn_release_raw", 0},
    {"server::rate_allow_raw", 0},
    {"server::rate_reset_raw", 0},

    /* `open_raw` opens (and creates) a database file read-write, so it is `fs-read` and `fs-write`,
     * and `--allow-write` holds the path to its directories. Every other sqlite native works on a
     * handle `open_raw` gave, so it needs no class of its own. */
    {"sqlite::close_raw", 0},
    {"sqlite::cursor_close_raw", 0},
    {"sqlite::cursor_columns_raw", 0},
    {"sqlite::cursor_next_raw", 0},
    {"sqlite::cursor_open_raw", 0},
    {"sqlite::execute_raw", 0},
    {"sqlite::float_to_text", 0},
    {"sqlite::open_raw", CAP_FS_READ | CAP_FS_WRITE},
    {"sqlite::query_raw", 0},

    /* The terminal the program was started in: its size, whether it is a tty, raw mode and key
     * input. Not a capability, for the reason stdin is not one. */
    {"terminal::is_tty", 0},
    {"terminal::raw_mode_available", 0},
    {"terminal::read_raw", 0},
    {"terminal::set_raw", 0},
    {"terminal::set_screen", 0},
    {"terminal::size_raw", 0},

    /* Thread identity and thread-local slots. Pure. */
    {"thread::id", 0},
    {"thread::is_main", 0},
    {"thread::name", 0},
    {"thread::next_key", 0},
    {"thread::set_name", 0},
    {"thread::slot_get", 0},
    {"thread::slot_has", 0},
    {"thread::slot_remove", 0},
    {"thread::slot_set", 0},
    {"thread::stack_remaining", 0},

    /* Windows on the display server, and the clipboard (which another program owns and can read
     * back). `ui`. */
    {"window::clipboard_get_raw", CAP_UI},
    {"window::clipboard_put_raw", CAP_UI},
    {"window::close_raw", CAP_UI},
    {"window::color_scheme_raw", CAP_UI},
    {"window::display_scale_raw", CAP_UI},
    {"window::frame_actions_raw", CAP_UI},
    {"window::frame_gesture_raw", CAP_UI},
    {"window::frame_state_raw", CAP_UI},
    {"window::id_raw", CAP_UI},
    {"window::minimize_raw", CAP_UI},
    {"window::open_raw", CAP_UI},
    {"window::origin_raw", CAP_UI},
    {"window::poll_raw", CAP_UI},
    {"window::present_premul_raw", CAP_UI},
    {"window::present_premul_regions_raw", CAP_UI},
    {"window::present_raw", CAP_UI},
    {"window::set_cursor_raw", CAP_UI},
    {"window::set_decorated_raw", CAP_UI},
    {"window::set_icon_raw", CAP_UI},
    {"window::set_maximized_raw", CAP_UI},
    {"window::size_raw", CAP_UI},
};
#define N_NATIVES ((int)(sizeof NATIVES / sizeof NATIVES[0]))

int capability_of_native(const char *qualified_name) {
    for (int i = 0; i < N_NATIVES; i++) {
        if (strcmp(NATIVES[i].name, qualified_name) == 0) return NATIVES[i].caps;
    }
    return CAP_UNCLASSIFIED;
}

int capability_class_count(void) { return N_CLASSES; }
const char *capability_class_name(int index) { return CLASSES[index].name; }
int capability_class_bit(int index) { return CLASSES[index].bit; }

const char *capability_name_of_bit(int bit) {
    for (int i = 0; i < N_CLASSES; i++) {
        if (CLASSES[i].bit == bit) return CLASSES[i].name;
    }
    return "unclassified";
}

const char *capability_does(int bit) {
    for (int i = 0; i < N_CLASSES; i++) {
        if (CLASSES[i].bit == bit) return CLASSES[i].does;
    }
    return "has no class in the capability table (src/capability.c), so no policy can allow it";
}

int capability_parse_list(const char *list, int *mask, char *bad, size_t bad_size) {
    int m = 0;
    const char *p = list;
    for (;;) {
        const char *end = strchr(p, ',');
        size_t n = end != NULL ? (size_t)(end - p) : strlen(p);
        int found = 0;
        if (n == 3 && strncmp(p, "all", 3) == 0) {
            m |= CAP_ALL;
            found = 1;
        }
        for (int i = 0; i < N_CLASSES && !found; i++) {
            if (strlen(CLASSES[i].name) == n && strncmp(p, CLASSES[i].name, n) == 0) {
                m |= CLASSES[i].bit;
                found = 1;
            }
        }
        if (!found) {
            snprintf(bad, bad_size, "%.*s", (int)n, p);
            return -1;
        }
        if (end == NULL) break;
        p = end + 1;
    }
    *mask = m;
    return 0;
}

/* ---------------------------------------------------------------------------------------------
 * The policy. Set once, from main.c, before anything is loaded; read-only afterwards, so threads
 * read it without a lock. */

static int g_denied = 0;      /* what --deny named */
static int g_denied_all = 0;  /* the bits that came from `all`, so a message names the flag as written */

#define MAX_ROOTS 32
static char *g_write_roots[MAX_ROOTS];
static int g_n_write_roots = 0;
static char *g_read_roots[MAX_ROOTS];
static int g_n_read_roots = 0;

void capability_deny(int mask, int named_all) {
    g_denied |= mask;
    if (named_all) g_denied_all |= mask;
}

int capability_add_roots(const char *list, int write, char *err, size_t err_size) {
    const char *p = list;
    for (;;) {
        const char *end = strchr(p, ',');
        size_t n = end != NULL ? (size_t)(end - p) : strlen(p);
        char dir[PATH_MAX];
        char resolved[PATH_MAX];
        if (n == 0 || n >= sizeof dir) {
            snprintf(err, err_size, "%s takes one or more directories separated by commas, and '%s' has an empty or overlong one",
                     write ? "--allow-write" : "--allow-read", list);
            return -1;
        }
        memcpy(dir, p, n);
        dir[n] = '\0';
        struct stat st;
        if (realpath(dir, resolved) == NULL || stat(resolved, &st) != 0 || !S_ISDIR(st.st_mode)) {
            snprintf(err, err_size, "%s %s: not an existing directory -- each root must exist when the run starts, so that it can be resolved once, through every symlink, before the program can change anything",
                     write ? "--allow-write" : "--allow-read", dir);
            return -1;
        }
        int *count = write ? &g_n_write_roots : &g_n_read_roots;
        char **roots = write ? g_write_roots : g_read_roots;
        if (*count == MAX_ROOTS) {
            snprintf(err, err_size, "%s: more than %d directories", write ? "--allow-write" : "--allow-read", MAX_ROOTS);
            return -1;
        }
        roots[(*count)++] = ziman_xstrdup(resolved);
        if (end == NULL) break;
        p = end + 1;
    }
    return 0;
}

int capability_denied_mask(void) { return g_denied; }
int capability_root_count(int write) { return write ? g_n_write_roots : g_n_read_roots; }
const char *capability_root_at(int write, int i) { return write ? g_write_roots[i] : g_read_roots[i]; }

int capability_has_write_roots(void) { return g_n_write_roots > 0; }
int capability_has_read_roots(void) { return g_n_read_roots > 0; }

int capability_policy_active(void) {
    return g_denied != 0 || g_n_write_roots > 0 || g_n_read_roots > 0;
}

/* **An --allow-* flag turns its class from "denied" into "held to these directories"**, whatever
 * --deny said. So `--deny all --allow-write out` reads the way it is meant: nothing but pure
 * computation, and writes under `out`. The alternative -- calling the pair a contradiction -- would
 * make the strictest useful envelope impossible to write without listing every other class. */
int capability_refused(void) {
    if (!capability_policy_active()) return 0;
    int refused = g_denied;
    if (g_n_write_roots > 0) refused &= ~CAP_FS_WRITE;
    if (g_n_read_roots > 0) refused &= ~CAP_FS_READ;
    return refused | CAP_UNCLASSIFIED;
}

const char *capability_denied_by(int bit, char *buf, size_t size) {
    if (bit == CAP_UNCLASSIFIED) snprintf(buf, size, "any --deny, --allow-write or --allow-read");
    else if (g_denied_all & bit) snprintf(buf, size, "--deny all");
    else snprintf(buf, size, "--deny %s", capability_name_of_bit(bit));
    return buf;
}

const char *capability_how_to_allow(int bit, char *buf, size_t size) {
    const char *name = capability_name_of_bit(bit);
    char drop[256];
    if (g_denied_all & bit) {
        snprintf(drop, sizeof drop, "replace 'all' in --deny with the classes you mean, leaving out '%s' ('ziman --capabilities' lists them)", name);
    } else {
        snprintf(drop, sizeof drop, "drop '%s' from --deny", name);
    }
    if (bit == CAP_UNCLASSIFIED) {
        snprintf(buf, size, "Give the native a class in src/capability.c's table: one without a class is refused under every policy.");
    } else if (bit == CAP_FS_WRITE) {
        snprintf(buf, size, "To allow writes under one directory only, add --allow-write DIR; to allow them anywhere, %s.", drop);
    } else if (bit == CAP_FS_READ) {
        snprintf(buf, size, "To allow reads under one directory only, add --allow-read DIR; to allow them anywhere, %s.", drop);
    } else {
        snprintf(buf, size, "To allow it, %s.", drop);
    }
    return buf;
}

/* The refused classes of `caps` as "'net' and 'fs-write'", and the flags as "--deny net, --deny
 * fs-write" -- for the call-time message, which has room for one sentence. */
static void describe_bits(int caps, char *names, size_t names_size) {
    names[0] = '\0';
    int written = 0;
    for (int i = 0; i <= 30; i++) {
        int bit = 1 << i;
        if (!(caps & bit)) continue;
        size_t used = strlen(names);
        snprintf(names + used, names_size - used, "%s'%s'", written ? ", " : "", capability_name_of_bit(bit));
        written++;
    }
}

_Noreturn void capability_refuse_native(const char *native_name, int caps, int line, int col) {
    int refused = caps & capability_refused();
    int first = refused & -refused;
    char names[256], flag[128], how[512], shown[256];
    describe_bits(refused, names, sizeof names);
    /* As a program would write it: `net.connect_raw`, not the registry's `net::connect_raw`. */
    size_t j = 0;
    for (size_t i = 0; native_name[i] != '\0' && j + 1 < sizeof shown; i++) {
        if (native_name[i] == ':' && native_name[i + 1] == ':') {
            shown[j++] = '.';
            i++;
        } else {
            shown[j++] = native_name[i];
        }
    }
    shown[j] = '\0';
    /* In the receipt before the error, which on a spawned thread does not end the run. */
    receipt_note(first, "call", shown, 1);
    ziman_error("runtime", line, col,
                "capability %s refused at run time: the native '%s' %s, and this run was started with %s. "
                "The check before the run refuses every call it can see that reaches a refused native; this "
                "one was reached another way, so the native refuses here instead and does nothing. %s",
                names, shown, capability_does(first), capability_denied_by(first, flag, sizeof flag),
                capability_how_to_allow(first, how, sizeof how));
}

/* ---------------------------------------------------------------------------------------------
 * Paths. */

static int under_root(const char *resolved, const char *root) {
    size_t n = strlen(root);
    if (strncmp(resolved, root, n) != 0) return 0;
    if (resolved[n] == '\0') return 1;
    return resolved[n] == '/' || (n == 1 && root[0] == '/');
}

/* `path` made absolute and resolved through `..` and every symlink, into `out`. Answers 0, or -1
 * with the reason in `why` -- every case it cannot resolve with certainty is a refusal, never a
 * guess. */
static int resolve_path(const char *path, int nofollow, char *out, char *why, size_t why_size) {
    char abs[PATH_MAX];
    if (path[0] == '\0') {
        snprintf(why, why_size, "an empty path names nothing");
        return -1;
    }
    if (path[0] == '/') {
        if (snprintf(abs, sizeof abs, "%s", path) >= (int)sizeof abs) goto too_long;
    } else {
        char cwd[PATH_MAX];
        if (getcwd(cwd, sizeof cwd) == NULL) {
            snprintf(why, why_size, "the working directory cannot be read (%s), so a relative path cannot be resolved", strerror(errno));
            return -1;
        }
        if (snprintf(abs, sizeof abs, "%s/%s", cwd, path) >= (int)sizeof abs) goto too_long;
    }
    /* Trailing slashes off, so the last component is a name (`dir/` is `dir`). */
    size_t len = strlen(abs);
    while (len > 1 && abs[len - 1] == '/') abs[--len] = '\0';

    struct stat lst;
    int exists = lstat(abs, &lst) == 0;

    /* **The entry itself, not what it points to**, for an operation on the link: removing or
     * renaming `root/link` touches only `root`, wherever the link points. */
    if (nofollow && exists && S_ISLNK(lst.st_mode)) {
        char *slash = strrchr(abs, '/');
        const char *base = slash + 1;
        char parent[PATH_MAX], real_parent[PATH_MAX];
        if (slash == abs) snprintf(parent, sizeof parent, "/");
        else snprintf(parent, sizeof parent, "%.*s", (int)(slash - abs), abs);
        if (realpath(parent, real_parent) == NULL) {
            snprintf(why, why_size, "its directory cannot be resolved (%s)", strerror(errno));
            return -1;
        }
        if (snprintf(out, PATH_MAX, "%s%s%s", real_parent, strcmp(real_parent, "/") == 0 ? "" : "/", base) >= PATH_MAX) goto too_long;
        return 0;
    }
    if (realpath(abs, out) != NULL) return 0;
    if (errno != ENOENT) {
        snprintf(why, why_size, "it cannot be resolved (%s)", strerror(errno));
        return -1;
    }
    /* **A symlink whose target does not exist** would be followed by the open that creates the
     * file, so the file would appear wherever it points. Its target cannot be resolved, so it is
     * refused rather than guessed at. */
    if (exists) {
        snprintf(why, why_size, "it is a symlink to something that does not exist, and creating that would put a file wherever the link points");
        return -1;
    }
    /* **A name that does not exist yet**: the nearest ancestor that does is resolved, and the
     * rest -- which cannot hold a symlink, since none of it exists -- is appended as written. */
    char work[PATH_MAX];
    memcpy(work, abs, len + 1);
    size_t cut = len;
    for (;;) {
        char *slash = strrchr(work, '/');
        if (slash == NULL) {
            snprintf(why, why_size, "no part of it exists");
            return -1;
        }
        if (slash == work) {
            work[1] = '\0';
        } else {
            *slash = '\0';
        }
        cut = (size_t)(slash - work);
        struct stat st;
        if (lstat(work, &st) == 0) break;
        if (slash == work) {
            snprintf(why, why_size, "no part of it exists");
            return -1;
        }
    }
    char base[PATH_MAX];
    if (realpath(work, base) == NULL) {
        snprintf(why, why_size, "'%s' is a symlink to something that does not exist", work);
        return -1;
    }
    const char *rest = abs + cut + 1;
    if (cut == 0) rest = abs + 1;
    /* The tail, one component at a time: `.` is dropped, and `..` refused -- after a directory
     * that does not exist it could only mean "back out of what was just named", which is never
     * needed and is exactly how a path is made to look inside a root while leaving it. */
    size_t out_len = strlen(base);
    if (out_len >= PATH_MAX) goto too_long;
    memcpy(out, base, out_len + 1);
    while (*rest != '\0') {
        const char *next = strchr(rest, '/');
        size_t n = next != NULL ? (size_t)(next - rest) : strlen(rest);
        if (n == 2 && rest[0] == '.' && rest[1] == '.') {
            snprintf(why, why_size, "it uses '..' after a directory that does not exist");
            return -1;
        }
        if (n > 0 && !(n == 1 && rest[0] == '.')) {
            if (out_len + 1 + n >= PATH_MAX) goto too_long;
            if (!(out_len == 1 && out[0] == '/')) out[out_len++] = '/';
            memcpy(out + out_len, rest, n);
            out_len += n;
            out[out_len] = '\0';
        }
        if (next == NULL) break;
        rest = next + 1;
    }
    return 0;
too_long:
    snprintf(why, why_size, "it is longer than PATH_MAX");
    return -1;
}

static void roots_text(char **roots, int n, char *buf, size_t size) {
    buf[0] = '\0';
    for (int i = 0; i < n; i++) {
        size_t used = strlen(buf);
        snprintf(buf + used, size - used, "%s%s", i > 0 ? ", " : "", roots[i]);
    }
}

/* ---------------------------------------------------------------------------------------------
 * **What a receipt records for a path** (src/receipt.h): the operation, as one word, from the name
 * a native gives its own message -- so native_fs.c says what it is doing once, for both. */

typedef struct {
    const char *op;
    const char *operation;
} FsOperation;
/* Sorted once, then searched: a linear scan of strcmps here was a tenth of a write loop's time. */
static FsOperation FS_OPERATIONS[] = {
    {"fs.write_text", "write"}, {"fs.write_bytes", "write"}, {"fs.write_text_atomic", "write"},
    {"fs.write_text_private", "write"}, {"fs.copy_file (to)", "write"}, {"fs.append_text", "append"},
    {"fs.append_bytes", "append"}, {"fs.remove", "delete"}, {"fs.remove_all", "delete-tree"},
    {"fs.make_dir", "make-dir"}, {"fs.make_dirs", "make-dir"}, {"fs.rename (from)", "rename-from"},
    {"fs.rename (to)", "rename-to"}, {"fs.make_symlink", "symlink"},
    {"fs.make_symlink (its target)", "symlink-target"}, {"fs.read_text", "read"},
    {"fs.read_bytes", "read"}, {"fs.lines", "read"}, {"fs.chunks", "read"}, {"fs.copy_file (from)", "read"},
    {"ndjson.records", "read"}, {"fs.list_dir", "list"}, {"fs.walk", "walk"}, {"fs.exists", "stat"},
    {"fs.is_dir", "stat"}, {"fs.is_file", "stat"}, {"fs.size", "stat"}, {"fs.modified_seconds", "stat"},
    {"fs.is_symlink", "stat"}, {"fs.real_path", "stat"}, {"fs.read_link", "read-link"},
    {"sqlite.open", "open"}, {"net.listen_unix", "bind"}, {"process.start (stdout)", "write"},
    {"process.start (stderr)", "write"}, {"net.listen_tls (certificate)", "read"}, {"net.listen_tls (key)", "read"},
    {"net.listen_tls (client CA)", "read"}, {"net.start_tls (CA file)", "read"},
    {"net.start_tls (certificate)", "read"}, {"net.start_tls (key)", "read"}, {"os.disk", "stat"},
};

#define N_FS_OPERATIONS (sizeof FS_OPERATIONS / sizeof FS_OPERATIONS[0])
static pthread_once_t g_fs_operations_sorted = PTHREAD_ONCE_INIT;

static int compare_fs_operation(const void *a, const void *b) {
    return strcmp(((const FsOperation *)a)->op, ((const FsOperation *)b)->op);
}

static void sort_fs_operations(void) { qsort(FS_OPERATIONS, N_FS_OPERATIONS, sizeof FS_OPERATIONS[0], compare_fs_operation); }

static const char *fs_operation(const char *op) {
    pthread_once(&g_fs_operations_sorted, sort_fs_operations);
    FsOperation key = {op, NULL};
    const FsOperation *found = bsearch(&key, FS_OPERATIONS, N_FS_OPERATIONS, sizeof FS_OPERATIONS[0], compare_fs_operation);
    return found != NULL ? found->operation : op;
}

/* The receipt's spelling of a path: resolved as the check resolves it, or -- when it cannot be (a
 * dangling link, `..` after a missing directory) -- made absolute and otherwise as written. */
/* **A path resolved once, re-checked with two `stat`s.** Resolving through every component cost a
 * `readlink` each -- nine for a file eight directories down -- and a loop of small writes ran 2.6x
 * slower under --receipt for it. A path the program uses again is looked up here by the text it
 * wrote, and the remembered answer is used only while it is still the answer: the directory part
 * still names the same directory (`stat`, which follows every symlink on the way, so a link swapped
 * anywhere above changes what it finds), and the last name is not a symlink (`lstat`), so the
 * resolved path is that directory's and that name. What this cannot see is the directory's own
 * name changing under it (an ancestor renamed mid-run): the receipt then shows the path it had
 * when first used, which is where the program reached at that time. */
typedef struct {
    char *raw;
    int nofollow;
    dev_t dev;
    ino_t ino;
    char *resolved;
} PathMemo;
#define PATH_MEMO_SLOTS 1024
static PathMemo g_memo[PATH_MEMO_SLOTS];
static pthread_mutex_t g_memo_mu = PTHREAD_MUTEX_INITIALIZER;

/* The directory part of `path` ("." for a bare name) and whether the last name is one a memo can
 * stand for: not empty, `.` or `..`. */
static int memo_split(const char *path, char *dir, size_t size) {
    const char *slash = strrchr(path, '/');
    const char *base = slash != NULL ? slash + 1 : path;
    if (base[0] == '\0' || strcmp(base, ".") == 0 || strcmp(base, "..") == 0) return 0;
    if (slash == NULL) snprintf(dir, size, ".");
    else if (slash == path) snprintf(dir, size, "/");
    else if (snprintf(dir, size, "%.*s", (int)(slash - path), path) >= (int)size) return 0;
    return 1;
}

static size_t memo_slot(const char *path, int nofollow) {
    uint64_t h = 1469598103934665603ULL ^ (uint64_t)nofollow;
    for (const unsigned char *p = (const unsigned char *)path; *p != '\0'; p++) h = (h ^ *p) * 1099511628211ULL;
    return (size_t)(h % PATH_MEMO_SLOTS);
}

static void receipt_path(const char *path, int nofollow, char *out) {
    char why[PATH_MAX + 256];
    char dir[PATH_MAX];
    struct stat dst, lst;
    int memoable = memo_split(path, dir, sizeof dir) && stat(dir, &dst) == 0 &&
                   (nofollow || lstat(path, &lst) != 0 || !S_ISLNK(lst.st_mode));
    size_t slot = memoable ? memo_slot(path, nofollow) : 0;
    if (memoable) {
        pthread_mutex_lock(&g_memo_mu);
        PathMemo *m = &g_memo[slot];
        int hit = m->raw != NULL && m->nofollow == nofollow && m->dev == dst.st_dev && m->ino == dst.st_ino &&
                  strcmp(m->raw, path) == 0;
        if (hit) snprintf(out, PATH_MAX, "%s", m->resolved);
        pthread_mutex_unlock(&g_memo_mu);
        if (hit) return;
    }
    if (resolve_path(path, nofollow, out, why, sizeof why) == 0) {
        if (memoable) {
            char *raw = ziman_xstrdup(path), *resolved = ziman_xstrdup(out);
            pthread_mutex_lock(&g_memo_mu);
            g_memo[slot] = (PathMemo){raw, nofollow, dst.st_dev, dst.st_ino, resolved};
            pthread_mutex_unlock(&g_memo_mu);
        }
        return;
    }
    char cwd[PATH_MAX];
    if (path[0] == '/' || getcwd(cwd, sizeof cwd) == NULL) snprintf(out, PATH_MAX, "%s", path);
    else if (snprintf(out, PATH_MAX, "%s/%s", cwd, path) >= PATH_MAX) snprintf(out, PATH_MAX, "%s", path);
}

static void note_path(const char *op, const char *path, const char *resolved, int write, int nofollow, int refused) {
    char buf[PATH_MAX];
    if (resolved == NULL) {
        receipt_path(path, nofollow, buf);
        resolved = buf;
    }
    receipt_note(write ? CAP_FS_WRITE : CAP_FS_READ, fs_operation(op), resolved, refused);
}

void capability_fs_note(const char *op, const char *path, int access) {
    if (!receipt_active() || path[0] == '\0') return;
    note_path(op, path, NULL, (access & CAP_PATH_WRITE) != 0, (access & CAP_PATH_NOFOLLOW) != 0, 0);
}

/* Checks `path` against one kind of root; answers the resolved path (heap) or refuses. */
static const char *check_against(const char *op, const char *path, int write, int nofollow, int line, int col) {
    char **roots = write ? g_write_roots : g_read_roots;
    int n = write ? g_n_write_roots : g_n_read_roots;
    const char *flag = write ? "--allow-write" : "--allow-read";
    const char *verb = write ? "write" : "read";
    char resolved[PATH_MAX];
    char why[PATH_MAX + 256];
    char listed[4096];
    roots_text(roots, n, listed, sizeof listed);
    if (resolve_path(path, nofollow, resolved, why, sizeof why) != 0) {
        if (receipt_active()) note_path(op, path, NULL, write, nofollow, 1);
        ziman_error("runtime", line, col,
                    "%s: '%s' is refused: this run may %s only under %s (%s), and the path cannot be "
                    "checked against them because %s. Nothing was %s",
                    op, path, verb, listed, flag, why, write ? "written" : "read");
    }
    for (int i = 0; i < n; i++) {
        if (under_root(resolved, roots[i])) return ziman_xstrdup(resolved);
    }
    int moved = strcmp(resolved, path) != 0;
    if (receipt_active()) note_path(op, path, resolved, write, nofollow, 1);
    ziman_error("runtime", line, col,
                "%s: '%s'%s%s%s is outside the directories this run may %s (%s %s). Nothing was %s. "
                "Use a path under one of them, or add the directory to %s",
                op, path, moved ? " resolves to '" : "", moved ? resolved : "", moved ? "', which" : "", verb,
                flag, listed, write ? "written" : "read", flag);
}

/* **A path the class itself is refused for.** An fs native of a refused class never gets here --
 * it is refused before the run, or at its first call -- but a native of another class that also
 * opens a path the program names (`net.start_tls`'s CA file, `net.listen_unix`'s socket) does, and
 * `--deny fs-read` must hold it too, roots or no roots. */
static void refuse_class(const char *op, const char *path, int bit, int nofollow, int line, int col) {
    if (receipt_active()) note_path(op, path, NULL, bit == CAP_FS_WRITE, nofollow, 1);
    char flag[128], how[512];
    ziman_error("runtime", line, col, "%s: '%s' is refused: this run denies '%s' (%s), and this %s it. Nothing was %s. %s",
                op, path, capability_name_of_bit(bit), capability_denied_by(bit, flag, sizeof flag),
                bit == CAP_FS_WRITE ? "would write" : "would read", bit == CAP_FS_WRITE ? "written" : "read",
                capability_how_to_allow(bit, how, sizeof how));
}

const char *capability_fs_path(const char *op, const char *path, int access, int line, int col) {
    int nofollow = (access & CAP_PATH_NOFOLLOW) != 0;
    int refused = capability_refused();
    if ((access & CAP_PATH_WRITE) && (refused & CAP_FS_WRITE)) refuse_class(op, path, CAP_FS_WRITE, nofollow, line, col);
    if ((access & CAP_PATH_READ) && (refused & CAP_FS_READ)) refuse_class(op, path, CAP_FS_READ, nofollow, line, col);
    const char *use = path;
    if ((access & CAP_PATH_WRITE) && g_n_write_roots > 0) use = check_against(op, path, 1, nofollow, line, col);
    if ((access & CAP_PATH_READ) && g_n_read_roots > 0) {
        const char *read_use = check_against(op, path, 0, nofollow, line, col);
        if (use == path) use = read_use;
    }
    /* **The receipt's half**, after the checks so a refusal is recorded as one (check_against) and
     * not also as the crossing it never became. A path the check resolved is not resolved twice. */
    if (receipt_active()) note_path(op, path, use != path ? use : NULL, (access & CAP_PATH_WRITE) != 0, nofollow, 0);
    return use;
}

void capability_check_symlink_target(const char *target, const char *link, int line, int col) {
    if (g_n_write_roots == 0) return;
    /* A relative target is relative to the link's own directory, as the kernel will read it. */
    char joined[PATH_MAX];
    if (target[0] == '/') {
        snprintf(joined, sizeof joined, "%s", target);
    } else {
        const char *slash = strrchr(link, '/');
        int dir_len = slash != NULL ? (int)(slash - link) : 0;
        if (snprintf(joined, sizeof joined, "%.*s/%s", dir_len, link, target) >= (int)sizeof joined) {
            ziman_error("runtime", line, col, "fs.make_symlink: the target '%s' is longer than PATH_MAX", target);
        }
    }
    /* A link pointing out of the roots is refused even though making it writes only inside them:
     * the next write through it would land outside, and a check made then could be raced. */
    (void)check_against("fs.make_symlink (its target)", joined, 1, 0, line, col);
}

/* ---------------------------------------------------------------------------------------------
 * `ziman --capabilities`. */

int capability_report(const CapabilityListing *natives, int count) {
    int status = 0;
    for (int i = 0; i < N_NATIVES; i++) {
        for (int j = i + 1; j < N_NATIVES; j++) {
            if (strcmp(NATIVES[i].name, NATIVES[j].name) == 0) {
                fprintf(stderr, "ziman --capabilities: '%s' is in the table twice (src/capability.c)\n", NATIVES[i].name);
                status = 1;
            }
        }
    }
    printf("Capability classes, for --deny (or 'all'). A program that can reach a native of a denied\n"
           "class is refused before it runs; see docs/syntax/system.md, \"Capabilities\".\n\n");
    int pure = 0;
    for (int c = 0; c < N_CLASSES; c++) {
        printf("%-9s %s:\n", CLASSES[c].name, CLASSES[c].does);
        int col = 0;
        for (int i = 0; i < count; i++) {
            if (natives[i].caps == CAP_UNCLASSIFIED || !(natives[i].caps & CLASSES[c].bit)) continue;
            /* Duplicate registrations (one symbol registered twice) are listed once. */
            int seen = 0;
            for (int j = 0; j < i && !seen; j++) seen = strcmp(natives[j].name, natives[i].name) == 0;
            if (seen) continue;
            char shown[128];
            snprintf(shown, sizeof shown, "%s", natives[i].name);
            char *sep = strstr(shown, "::");
            if (sep != NULL) {
                sep[0] = '.';
                memmove(sep + 1, sep + 2, strlen(sep + 2) + 1);
            }
            int w = (int)strlen(shown);
            if (col > 0 && col + w + 2 > 100) {
                printf("\n");
                col = 0;
            }
            printf("%s%s", col == 0 ? "          " : "  ", shown);
            col += (col == 0 ? 10 : 2) + w;
        }
        printf("\n");
    }
    int unclassified = 0;
    for (int i = 0; i < count; i++) {
        if (natives[i].caps == 0) pure++;
        if (natives[i].caps == CAP_UNCLASSIFIED) {
            fprintf(stderr, "ziman --capabilities: native '%s' is registered but has no class in src/capability.c's table -- "
                            "every native must be classified (0 for pure), or it is refused under any policy\n",
                    natives[i].name);
            unclassified++;
        }
    }
    printf("\n%d natives are pure (no class).\n", pure);
    if (unclassified > 0) status = 1;
    return status;
}
