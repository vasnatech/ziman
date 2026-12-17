#define _POSIX_C_SOURCE 200809L
#include "format.h"
#include "xalloc.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { K_WORD, K_NUMBER, K_STRING, K_PUNCT, K_COMMENT } Kind;

typedef struct {
    Kind kind;
    const char *s;
    int len;
    int nl_before;      /* newlines since the previous item */
    int spaces_before;  /* blanks on the same line since the previous item (0 if a newline came first) */
} Item;

typedef struct { Item *v; int n, cap; } Items;

static void push(Items *it, Item x) {
    if (it->n == it->cap) {
        it->cap = it->cap ? it->cap * 2 : 256;
        it->v = ziman_xrealloc(it->v, (size_t)it->cap * sizeof(Item));
    }
    it->v[it->n++] = x;
}

/* ------------------------------------------------------------------ scan */

static int scan(const char *src, size_t len, Items *out, char *err, size_t err_size) {
    size_t i = 0;
    int nl = 0, spaces = 0;
    int line = 1;
    while (i < len) {
        char c = src[i];
        if (c == '\n') { nl++; spaces = 0; line++; i++; continue; }
        if (c == ' ' || c == '\t' || c == '\r') { if (nl == 0) spaces++; i++; continue; }
        Item it = { K_PUNCT, src + i, 1, nl, spaces };
        if (c == '/' && i + 1 < len && src[i + 1] == '/') {
            size_t j = i;
            while (j < len && src[j] != '\n') j++;
            while (j > i && (src[j - 1] == ' ' || src[j - 1] == '\t' || src[j - 1] == '\r')) j--;
            it.kind = K_COMMENT;
            it.len = (int)(j - i);
            i = j;
        } else if (c == '"' && i + 2 < len && src[i + 1] == '"' && src[i + 2] == '"') {
            /* a text block runs to its closing """ and is kept exactly as written */
            size_t j = i + 3;
            int start_line = line;
            while (j + 2 < len && !(src[j] == '"' && src[j + 1] == '"' && src[j + 2] == '"')) {
                if (src[j] == '\\' && j + 1 < len) j++;
                else if (src[j] == '\n') line++;
                j++;
            }
            if (j + 2 >= len) {
                snprintf(err, err_size, "line %d: unterminated text block", start_line);
                return 0;
            }
            it.kind = K_STRING;
            it.len = (int)(j + 3 - i);
            i = j + 3;
        } else if (c == '"') {
            size_t j = i + 1;
            while (j < len && src[j] != '"' && src[j] != '\n') {
                if (src[j] == '\\' && j + 1 < len) j++;
                j++;
            }
            if (j >= len || src[j] != '"') {
                snprintf(err, err_size, "line %d: unterminated string literal", line);
                return 0;
            }
            it.kind = K_STRING;
            it.len = (int)(j + 1 - i);
            i = j + 1;
        } else if (isalpha((unsigned char)c) || c == '_') {
            size_t j = i;
            while (j < len && (isalnum((unsigned char)src[j]) || src[j] == '_')) j++;
            it.kind = K_WORD;
            it.len = (int)(j - i);
            i = j;
        } else if (isdigit((unsigned char)c)) {
            size_t j = i;
            /* `0x1F`, `0XFFFF_FFFF`: a hex literal has to scan as one item, or
             * the scan would end at the `x` and the printer would put a space
             * in the middle of a number. The formatter re-prints each item's
             * own source text, so a literal's spelling survives -- and has
             * to: rewriting `0x02014b50` as 33639248 would destroy the one
             * notation its specification is written in. A `_` separator is
             * part of the number for the same reason. */
            if (src[j] == '0' && j + 2 < len && (src[j + 1] == 'x' || src[j + 1] == 'X') &&
                isxdigit((unsigned char)src[j + 2])) {
                j += 2;
                while (j < len && (isxdigit((unsigned char)src[j]) || src[j] == '_')) j++;
            } else {
                while (j < len && (isdigit((unsigned char)src[j]) || src[j] == '_')) j++;
                if (j + 1 < len && src[j] == '.' && isdigit((unsigned char)src[j + 1])) {
                    j++;
                    while (j < len && (isdigit((unsigned char)src[j]) || src[j] == '_')) j++;
                }
                if (j < len && (src[j] == 'e' || src[j] == 'E')) {
                    size_t k = j + 1;
                    if (k < len && (src[k] == '+' || src[k] == '-')) k++;
                    if (k < len && isdigit((unsigned char)src[k])) {
                        while (k < len && (isdigit((unsigned char)src[k]) || src[k] == '_')) k++;
                        j = k;
                    }
                }
                if (j < len && (src[j] == 'n' || src[j] == 'd' || src[j] == 'b') &&
                    !(j + 1 < len && (isalnum((unsigned char)src[j + 1]) || src[j + 1] == '_'))) j++;
            }
            it.kind = K_NUMBER;
            it.len = (int)(j - i);
            i = j;
        } else {
            static const char *two[] = {"==", "!=", "<=", ">=", "&&", "||", "->", "..", "::"};
            int l = 1;
            for (size_t k = 0; k < sizeof two / sizeof two[0]; k++) {
                if (i + 1 < len && src[i] == two[k][0] && src[i + 1] == two[k][1]) l = 2;
            }
            it.len = l;
            i += (size_t)l;
        }
        push(out, it);
        nl = 0;
        spaces = 0;
    }
    return 1;
}

/* --------------------------------------------------------------- classify */

static int is(const Item *t, const char *p) {
    return t->kind == K_PUNCT && (int)strlen(p) == t->len && memcmp(t->s, p, (size_t)t->len) == 0;
}

static int word_is(const Item *t, const char *w) {
    return t->kind == K_WORD && (int)strlen(w) == t->len && memcmp(t->s, w, (size_t)t->len) == 0;
}

static const char *const KEYWORDS[] = {"fn", "val", "var", "if", "else", "while", "for", "in", "break", "continue", "spawn", "defer", "try",
                                       "switch", "return", "as", "struct", "enum", "with", "pub", "use", "native", "variadic"};

static int is_keyword(const Item *t) {
    if (t->kind != K_WORD) return 0;
    for (size_t i = 0; i < sizeof KEYWORDS / sizeof KEYWORDS[0]; i++) {
        if (word_is(t, KEYWORDS[i])) return 1;
    }
    return 0;
}

/* Something a binary operator can follow: a value, a name, or a closing bracket. */
static int ends_operand(const Item *t) {
    if (t->kind == K_NUMBER || t->kind == K_STRING) return 1;
    if (t->kind == K_WORD) return !is_keyword(t);
    return is(t, ")") || is(t, "]") || is(t, "}");
}

static int is_binary_op(const Item *t) {
    static const char *ops[] = {"+", "*", "/", "%", "==", "!=", "<=", ">=", "&&", "||", "=", "->"};
    for (size_t i = 0; i < sizeof ops / sizeof ops[0]; i++) if (is(t, ops[i])) return 1;
    return is(t, "-");
}

/* Whether a space goes between two items on the same line. `prev_prev` decides
 * whether a '-' is unary. */
static int is_op_char(const Item *t) {
    return t->kind == K_PUNCT && t->len == 1 && strchr("+-*/%=<>!&|", t->s[0]) != NULL;
}

static int need_space(const Item *p, const Item *c, const Item *pp, int in_use_line) {
    int orig = c->spaces_before > 0;
    /* `use models/user`: a path, not a division */
    if (in_use_line && (is(p, "/") || is(c, "/"))) return 0;
    /* two operator characters written together (`++`, `=-`) stay together, so a
     * formatter never turns one token pair into another */
    if (!orig && is_op_char(p) && is_op_char(c)) return 0;
    /* `Type::field` binds as tight as `.` on both sides. It is listed before the two-operator
     * rule's reach because `:` is not an operator character, so nothing else would have kept the
     * pair together, and `--fmt` printing `Row:: dept` is how this was noticed. */
    if (is(c, "::") || is(p, "::")) return 0;
    /* nothing before these */
    if (is(c, ",") || is(c, ")") || is(c, "]") || is(c, ":") || is(c, ".") || is(c, "..")) return 0;
    if (is(p, "(") || is(p, "[") || is(p, ".") || is(p, "..") || is(p, "#") || is(p, "!")) return 0;
    /* braces */
    if (is(p, "{")) return !is(c, "}");
    if (is(c, "}")) return !is(p, "{");
    if (is(c, "{")) return 1;
    if (is(p, "}")) return 1;
    /* '(' and '[' */
    if (is(c, "(")) {
        if (is(p, ">")) return orig;                                  /* f<T>(x) or a > (b) */
        if (p->kind == K_WORD && !is_keyword(p)) return 0;             /* a call */
        if (word_is(p, "fn")) return 0;                                /* fn(A) -> R, a lambda */
        if (is(p, ")") || is(p, "]")) return 0;
        if (is(p, "-") && pp != NULL && !ends_operand(pp)) return 0;   /* unary minus */
        return 1;
    }
    if (is(c, "[")) {
        if (is(p, "<")) return orig;
        if (ends_operand(p) && !is(p, "}")) return 0;                  /* indexing */
        return 1;
    }
    /* angle brackets: generic or comparison, cannot tell -- keep the source's spacing */
    if (is(p, "<") || is(p, ">") || is(c, "<") || is(c, ">")) return orig;
    /* unary minus */
    if (is(p, "-") && (pp == NULL || !ends_operand(pp))) return 0;
    if (is(c, "-") && !ends_operand(p)) return 1;
    if (is(c, "!")) return 1;
    if (is(p, ",") || is(p, ":")) return 1;
    if (is_binary_op(p) || is_binary_op(c)) return 1;
    if ((p->kind == K_WORD || p->kind == K_NUMBER || p->kind == K_STRING) &&
        (c->kind == K_WORD || c->kind == K_NUMBER || c->kind == K_STRING)) return 1;
    if (is(p, ")") || is(p, "]")) return c->kind == K_WORD || c->kind == K_NUMBER || c->kind == K_STRING;
    return orig;
}

/* ------------------------------------------------------------------ emit */

/* The ceiling on one formatted document. The nesting limit above bounds *depth*, which is only one
 * factor of the cost: the output is O(lines x depth), so a document of ordinary depth and very many
 * lines passes that check and still blows up -- 764 KB of input at depth 190 formats to 45 MB at
 * 235 MB of peak memory, and a 10 MB document reached 4.78 GB through the language server before
 * its reply cap refused it, because that cap is tested against a string that has already been built
 * (docs/reviews/tasks/ A27, correcting A18). This is the axis that matters, checked as the output
 * is produced rather than afterwards.
 *
 * 16 MB leaves a formatted document larger than any editor will happily open, and the margin over
 * real files is checked rather than quoted: `make format-cap-check` divides the cap by the largest
 * `.zm` in the tree and fails if the ratio falls under 10x.
 *
 * **The number used to be written here and went stale twice.** It said "about 180x the largest file
 * in this project or the reference backend (`lib/http/server.zm`, 89 KB)"; that path no longer
 * exists -- the module is eight files under `lib/http/server/` -- the 2026-11-16 review re-measured
 * it at 90.3x, and by 2026-12-17 the largest file was `lib/ui/controls.zm` and the real figure
 * 31.1x (the style report's finding 4). A ratio to a named file is a ratio to a file that can be
 * split or outgrown, so this one is computed. */
#define FORMAT_MAX_OUTPUT (16u * 1024u * 1024u)

typedef struct { char *s; size_t n, cap; int over; } Buf;

static void put(Buf *b, const char *s, size_t n) {
    /* Once over the ceiling, stop appending rather than grow: the caller checks `over` and refuses,
     * and nothing downstream needs the truncated text. */
    if (b->over) return;
    if (b->n + n + 1 > FORMAT_MAX_OUTPUT) { b->over = 1; return; }
    if (b->n + n + 1 > b->cap) {
        b->cap = (b->n + n + 1) * 2;
        b->s = ziman_xrealloc(b->s, b->cap);
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = '\0';
}

typedef struct {
    char kind;
    int opener_level;
    int angle;     /* unmatched '<' at this bracket level (a generic list, or a comparison) */
    int after_fn;  /* the bracket was opened right after the keyword `fn` */
    int vertical;  /* the bracket opens a function declaration's parameters (`fn name(`) or a call's arguments (`name(`) */
} Open;

static int opens(const Item *t) { return is(t, "(") || is(t, "[") || is(t, "{"); }
static int closes(const Item *t) { return is(t, ")") || is(t, "]") || is(t, "}"); }

/* Whether the `{` at items[idx] opens a struct or map literal (`Point { x: 1 }`, `Map<K, V> { "a": 1 }`) and not a
 * block: its first entry is not a keyword and has a `:` at the group's own level before any `,` or the closing brace. A
 * block's first item is a statement, which starts with a keyword or has no such `:`. */
static int is_literal_brace(const Items *items, int idx) {
    if (idx + 1 >= items->n) return 0;
    const Item *first = &items->v[idx + 1];
    if (first->kind == K_COMMENT || is(first, "}") || is_keyword(first)) return 0;
    int depth = 0;
    for (int i = idx + 1; i < items->n; i++) {
        const Item *t = &items->v[i];
        if (t->kind == K_COMMENT) continue;
        if (opens(t)) depth++;
        else if (closes(t)) {
            if (depth == 0) return 0;
            depth--;
        } else if (depth == 0 && is(t, ",")) return 0;
        else if (depth == 0 && is(t, ":")) return 1;
    }
    return 0;
}

/* Where an item ended up in one emission pass, and what surrounds it. */
typedef struct {
    size_t start, end;   /* the item's text in the output */
    size_t line_start;   /* start of its output line */
    int depth;           /* bracket depth around it */
    char innermost;      /* innermost open bracket: '(' '[' '{' or 0 */
    int angle_open;
    int after_fn;
    int vertical;        /* inside a parameter list or an argument list */
    int in_attr;         /* on a line that starts with `#` (an attribute) */
} ItemPos;

/* One pass: lays `items` out into `out`, recording positions. */
static void emit_pass(const Items *items, Buf *out, ItemPos *pos) {
    out->n = 0;
    out->over = 0; /* each pass starts fresh; the caller refuses after the pass that trips it */
    put(out, "", 0);
    out->s[0] = '\0';
    Open *stack = ziman_xmalloc((size_t)(items->n + 1) * sizeof(Open));
    int depth = 0;
    int cur_level = 0;
    int prev_line_continues = 0; /* the previous code line ended with an operator */
    const Item *last_code = NULL, *before_last_code = NULL;
    int wrote_any = 0;
    int line_ends_with_open = 0;
    int line_is_use = 0;
    int line_is_attr = 0;
    size_t line_start = 0;

    for (int idx = 0; idx < items->n; idx++) {
        const Item *it = &items->v[idx];
        int new_line = it->nl_before > 0 || wrote_any == 0;

        if (new_line) {
            if (wrote_any) {
                put(out, "\n", 1);
                int next_closes = it->kind == K_PUNCT && closes(it);
                if (it->nl_before >= 2 && !line_ends_with_open && !next_closes) put(out, "\n", 1);
            }
            line_start = out->n;
            int level;
            int first_is_closer = it->kind == K_PUNCT && closes(it);
            if (first_is_closer && depth > 0) level = stack[depth - 1].opener_level;
            else level = depth == 0 ? 0 : stack[depth - 1].opener_level + 1;
            /* A line continuing the previous one (which ended with a binary operator) is indented one
             * level past it, and *every* line of the run gets the same one level -- `level` is
             * recomputed from the bracket stack each time round, so this never accumulates.
             *
             * It used to carry a `cont_from_prev` flag meant to stop exactly that accumulation, and it
             * did so by skipping the increment on the second line of a run, clearing the flag, and
             * indenting the third again: `+1, +0, +1, +0`. A five-term sum therefore zigzagged between
             * 8 and 4 spaces, and because the output was *stable*, `--fmt --check` required the zigzag
             * of anyone who had written it aligned. The library only ever escaped it by having no
             * continuation run longer than one line (docs/reviews/tasks/ F72). */
            if (!first_is_closer && prev_line_continues) level += 1;
            cur_level = level;
            line_is_use = it->kind == K_WORD && word_is(it, "use");
            line_is_attr = is(it, "#");
            for (int i = 0; i < level; i++) put(out, "    ", 4);
            prev_line_continues = 0;
        } else if (it->kind == K_COMMENT) {
            int gap = it->spaces_before > 0 ? it->spaces_before : 1;
            for (int i = 0; i < gap; i++) put(out, " ", 1);
        } else if (last_code != NULL) {
            if (need_space(last_code, it, before_last_code, line_is_use)) put(out, " ", 1);
        }

        pos[idx].start = out->n;
        put(out, it->s, (size_t)it->len);
        pos[idx].end = out->n;
        pos[idx].line_start = line_start;
        pos[idx].depth = depth;
        pos[idx].innermost = depth > 0 ? stack[depth - 1].kind : 0;
        pos[idx].angle_open = depth > 0 ? stack[depth - 1].angle > 0 : 0;
        pos[idx].after_fn = depth > 0 ? stack[depth - 1].after_fn : 0;
        pos[idx].vertical = depth > 0 ? stack[depth - 1].vertical : 0;
        pos[idx].in_attr = line_is_attr;
        wrote_any = 1;

        if (it->kind != K_COMMENT) {
            if (opens(it)) {
                stack[depth].kind = it->s[0];
                /* a `{` opened on a continuation line (after a parameter list or condition that wrapped) still
                 * indents its block from the statement's own level, not from the continuation's */
                stack[depth].opener_level = cur_level;
                if (is(it, "{")) {
                    int base = depth == 0 ? 0 : stack[depth - 1].opener_level + 1;
                    if (base < cur_level) stack[depth].opener_level = base;
                }
                stack[depth].angle = 0;
                stack[depth].after_fn = last_code != NULL && word_is(last_code, "fn");
                {
                    int named = is(it, "(") && last_code != NULL && last_code->kind == K_WORD && !is_keyword(last_code);
                    int generic_call = is(it, "(") && last_code != NULL && is(last_code, ">") && it->spaces_before == 0 && it->nl_before == 0;
                    stack[depth].vertical = named || generic_call || (is(it, "{") && is_literal_brace(items, idx));
                }
                depth++;
            } else if (closes(it) && depth > 0) {
                depth--;
            } else if (depth > 0 && is(it, "<")) {
                stack[depth - 1].angle++;
            } else if (depth > 0 && is(it, ">") && stack[depth - 1].angle > 0) {
                stack[depth - 1].angle--;
            }
            before_last_code = last_code;
            last_code = it;
            /* A `\` ending a line continues a string literal onto the next one (2026-10-29), so the
             * continuation is indented a level past the line it continues -- the same treatment a
             * line ending in a binary operator gets, and for the same reason: at the statement's
             * own level it would read as a new statement. */
            prev_line_continues = is_binary_op(it) && !is(it, "->") ? 1
                                : is(it, "\\") ? 1
                                : is(it, "->");
            line_ends_with_open = opens(it);
        } else if (it->nl_before > 0 || idx == 0) {
            prev_line_continues = 0;
            line_ends_with_open = 0;
        }
    }
    if (wrote_any) put(out, "\n", 1);
    free(stack);
}

static size_t char_count(const char *s, size_t from, size_t to) {
    size_t n = 0;
    for (size_t i = from; i < to; i++) if (((unsigned char)s[i] & 0xC0) != 0x80) n++;
    return n;
}

/* Breaks lines that are wider than `width` (comments not counted) after a comma of
 * their outermost bracket group, by asking the next item to start a line. Only
 * commas whose bracket is a call, an array literal or a struct literal, and that are
 * not inside a generic list or a `fn(...)` type, are used -- the places the parser
 * accepts a newline. Returns whether anything changed. */
static int wrap_once(Items *items, const ItemPos *pos, const Buf *out, int width) {
    int changed = 0;
    int idx = 0;
    while (idx < items->n) {
        int end = idx;
        size_t ls = pos[idx].line_start;
        while (end < items->n && pos[end].line_start == ls) end++;
        /* items idx..end-1 are on one output line */
        int last_code = -1;
        for (int i = idx; i < end; i++) if (items->v[i].kind != K_COMMENT) last_code = i;
        if (last_code >= 0 && (int)char_count(out->s, ls, pos[last_code].end) > width && !pos[idx].in_attr) {
            int best = -1, best_depth = 1 << 30;
            int first = -1;
            /* **The width of each candidate is carried forward, not recounted.**
             * `char_count` walks bytes from `ls`, and this loop used to call it with the same `ls`
             * once per candidate comma: for a line with M commas that is sum(i) = O(M^2), and it
             * was the only thing the C review's fuzzer found that actually *hung* -- 20,000
             * elements on one line took 5.08 s to format, 40,000 took 27.5 s, a clean x4 per
             * doubling. `--fmt` is `make fmt-check` and runs in the language server, so a generated
             * table in a source file stalls an editor.
             *
             * Items on a line are visited in source order and `pos[i].end` rises with them, so one
             * cursor over the line answers every candidate: the loop below counts each byte once.
             * The rewind is defensive -- if that ordering ever stops holding, this recounts from
             * the line start and stays correct rather than silently under-counting. */
            size_t cc_at = ls, cc_n = 0;
            for (int i = idx; i + 1 < end; i++) {
                const Item *c = &items->v[i];
                if (!is(c, ",") || pos[i].depth < 1 || pos[i].innermost == 0 || pos[i].angle_open || pos[i].after_fn) continue;
                if (items->v[i + 1].nl_before > 0 || items->v[i + 1].kind == K_COMMENT) continue;
                if (pos[i].depth < best_depth) { best_depth = pos[i].depth; best = -1; first = -1; }
                if (pos[i].depth == best_depth) {
                    if (first < 0) first = i;
                    size_t upto = pos[i].end;
                    if (upto < cc_at) { cc_at = ls; cc_n = 0; }
                    while (cc_at < upto) {
                        if (((unsigned char)out->s[cc_at] & 0xC0) != 0x80) cc_n++;
                        cc_at++;
                    }
                    if ((int)cc_n <= width) best = i;
                }
            }
            int at = best >= 0 ? best : first;
            if (at >= 0 && pos[at].vertical) {
                /* a declaration's parameters go one per line, the parentheses on lines of their own:
                 *   fn name(
                 *       a: A,
                 *       b: B
                 *   ) -> R { */
                const char *open_tok = pos[at].innermost == '{' ? "{" : "(";
                const char *close_tok = pos[at].innermost == '{' ? "}" : ")";
                int open = at, close = at;
                while (open > 0 && !(is(&items->v[open], open_tok) && pos[open].depth == pos[at].depth - 1)) open--;
                while (close + 1 < items->n && !(is(&items->v[close], close_tok) && pos[close].depth == pos[at].depth)) close++;
                for (int k = open + 1; k <= close; k++) {
                    int starts_param = k == open + 1 || (is(&items->v[k - 1], ",") && pos[k - 1].depth == pos[at].depth && !pos[k - 1].angle_open) || k == close;
                    if (starts_param && items->v[k].nl_before == 0 && items->v[k].kind != K_COMMENT) {
                        items->v[k].nl_before = 1;
                        changed = 1;
                    }
                }
            } else if (at >= 0) {
                items->v[at + 1].nl_before = 1;
                changed = 1;
            }
        }
        idx = end;
    }
    return changed;
}

/* A parameter list or a call's argument list that is already wrapped between its arguments is laid out one to a line,
 * the parentheses on lines of their own (a list holding a comment is left as written; a call whose only line breaks
 * are inside a lambda or another bracket is not wrapped between arguments and stays as it is). Returns whether
 * anything changed. */
static int normalize_vertical(Items *items, const ItemPos *pos) {
    int changed = 0;
    for (int i = 0; i + 1 < items->n; i++) {
        int paren = is(&items->v[i], "(");
        if (!((paren || is(&items->v[i], "{")) && pos[i + 1].vertical && pos[i + 1].depth == pos[i].depth + 1 &&
              !is(&items->v[i + 1], paren ? ")" : "}"))) continue;
        int inner = pos[i].depth + 1;
        int close = i + 1;
        while (close < items->n && !(is(&items->v[close], paren ? ")" : "}") && pos[close].depth == inner)) close++;
        if (close >= items->n) continue;
        int multiline = 0, has_comment = 0;
        for (int k = i + 1; k <= close; k++) {
            int starts = k == i + 1 || (is(&items->v[k - 1], ",") && pos[k - 1].depth == inner && !pos[k - 1].angle_open) || k == close;
            if (starts && items->v[k].nl_before > 0) multiline = 1;
            if (items->v[k].kind == K_COMMENT) has_comment = 1;
        }
        if (!multiline || has_comment) continue;
        for (int k = i + 1; k <= close; k++) {
            int starts = k == i + 1 || (is(&items->v[k - 1], ",") && pos[k - 1].depth == inner && !pos[k - 1].angle_open) || k == close;
            if (starts && items->v[k].nl_before == 0) {
                items->v[k].nl_before = 1;
                changed = 1;
            }
        }
    }
    return changed;
}

/* Lines a trailing comment ends: consecutive ones are aligned to one column. */
static char *align_trailing_comments(const Buf *out, const Items *items, const ItemPos *pos) {
    /* line start offsets */
    int n_lines = 0;
    for (size_t i = 0; i < out->n; i++) if (out->s[i] == '\n') n_lines++;
    size_t *starts = ziman_xmalloc((size_t)(n_lines + 1) * sizeof(size_t));
    size_t *cstart = ziman_xmalloc((size_t)(n_lines + 1) * sizeof(size_t));
    int line = 0;
    starts[0] = 0;
    for (size_t i = 0; i < out->n; i++) if (out->s[i] == '\n') starts[++line] = i + 1;
    for (int i = 0; i <= n_lines; i++) cstart[i] = (size_t)-1;
    int li = 0;
    for (int idx = 0; idx < items->n; idx++) {
        if (items->v[idx].kind != K_COMMENT || items->v[idx].nl_before > 0 || idx == 0) continue;
        while (li + 1 <= n_lines && starts[li + 1] <= pos[idx].start) li++;
        cstart[li] = pos[idx].start;
    }
    Buf res = {0};
    put(&res, "", 0);
    int i = 0;
    while (i < n_lines) {
        size_t line_end = starts[i + 1] - 1; /* the '\n' */
        if (cstart[i] == (size_t)-1) {
            put(&res, out->s + starts[i], line_end + 1 - starts[i]);
            i++;
            continue;
        }
        int j = i;
        size_t max_code = 0;
        while (j < n_lines && cstart[j] != (size_t)-1) {
            size_t code_end = cstart[j];
            while (code_end > starts[j] && out->s[code_end - 1] == ' ') code_end--;
            size_t w = char_count(out->s, starts[j], code_end);
            if (w > max_code) max_code = w;
            j++;
        }
        for (int k = i; k < j; k++) {
            size_t code_end = cstart[k];
            while (code_end > starts[k] && out->s[code_end - 1] == ' ') code_end--;
            put(&res, out->s + starts[k], code_end - starts[k]);
            size_t w = char_count(out->s, starts[k], code_end);
            for (size_t s = 0; s < max_code - w + 2; s++) put(&res, " ", 1);
            put(&res, out->s + cstart[k], starts[k + 1] - cstart[k]);
        }
        i = j;
    }
    free(starts);
    free(cstart);
    return res.s != NULL ? res.s : ziman_xstrdup("");
}

/* Sorts each run of consecutive `use` lines (no blank line, no comment line in between). */
static void sort_use_runs(Items *items) {
    int n = items->n;
    if (n == 0) return;
    int *line_of_first = ziman_xmalloc((size_t)(n + 1) * sizeof(int));
    int n_lines = 0;
    for (int i = 0; i < n; i++) if (i == 0 || items->v[i].nl_before > 0) line_of_first[n_lines++] = i;
    line_of_first[n_lines] = n;
    Item *result = ziman_xmalloc((size_t)n * sizeof(Item));
    int out_n = 0;
    int li = 0;
    while (li < n_lines) {
        int s = line_of_first[li];
        int is_use = items->v[s].kind == K_WORD && word_is(&items->v[s], "use");
        if (!is_use) {
            for (int i = s; i < line_of_first[li + 1]; i++) result[out_n++] = items->v[i];
            li++;
            continue;
        }
        int lj = li + 1;
        while (lj < n_lines) {
            int f = line_of_first[lj];
            if (!(items->v[f].kind == K_WORD && word_is(&items->v[f], "use") && items->v[f].nl_before == 1)) break;
            lj++;
        }
        int run = lj - li;
        char **keys = ziman_xmalloc((size_t)run * sizeof(char *));
        int *order = ziman_xmalloc((size_t)run * sizeof(int));
        for (int r = 0; r < run; r++) {
            int a = line_of_first[li + r], b = line_of_first[li + r + 1];
            size_t cap = 1;
            for (int i = a; i < b; i++) if (items->v[i].kind != K_COMMENT) cap += (size_t)items->v[i].len + 1;
            keys[r] = ziman_xmalloc(cap);
            keys[r][0] = '\0';
            for (int i = a; i < b; i++) {
                if (items->v[i].kind == K_COMMENT) continue;
                strncat(keys[r], items->v[i].s, (size_t)items->v[i].len);
                strcat(keys[r], " ");
            }
            order[r] = r;
        }
        for (int a = 1; a < run; a++) { /* stable insertion sort */
            int cur = order[a];
            int b = a - 1;
            while (b >= 0 && strcmp(keys[order[b]], keys[cur]) > 0) { order[b + 1] = order[b]; b--; }
            order[b + 1] = cur;
        }
        int first_nl = items->v[s].nl_before;
        for (int r = 0; r < run; r++) {
            int src = order[r];
            int a = line_of_first[li + src], b = line_of_first[li + src + 1];
            for (int i = a; i < b; i++) {
                Item it = items->v[i];
                if (i == a) it.nl_before = r == 0 ? first_nl : 1;
                result[out_n++] = it;
            }
        }
        for (int r = 0; r < run; r++) free(keys[r]);
        free(keys);
        free(order);
        li = lj;
    }
    /* Guarded so the cast to size_t is provably not a negative int: `n` is items->n and cannot be
     * negative, but the compiler stopped being able to see that once there was another call between
     * this function and its caller, and warned about a bound of 18 quintillion bytes. */
    if (n > 0) memcpy(items->v, result, (size_t)n * sizeof(Item));
    free(result);
    free(line_of_first);
}

/* ------------------------------------------------------- canonical brace placement
 *
 * `--fmt` keeps every line break the author wrote, which is what makes it safe to run on anything
 * lexable -- but it also means two files in opposite styles both pass `--fmt --check`, so the
 * formatter does not settle style the way gofmt does (F12). `--canonical` settles the one part a
 * lexer can decide on its own: an opening brace belongs on the line of what it opens, and `else`
 * belongs on the line of the brace that closed its `if`.
 *
 * Every line-leading `{` is pulled up, not only a construct's. The worry that made a first version
 * of this narrower was a bare block statement -- `print(x)` on one line and `{` on the next, where
 * pulling the brace up would change the program -- but Ziman has no bare block statement: a `{`
 * cannot begin one, and the parser says so ("expected an expression, found '{'"). So a `{` that
 * starts a line always belongs to whatever precedes it, whether that is a function, an `if`, a
 * `switch` arm's pattern or a struct literal, and moving it up cannot change meaning.
 *
 * The one exception is a brace after a trailing comment, which would be commented out if it moved.
 *
 * `else` is the other half: on its own line after the `}` that closed its `if`, it joins that line.
 *
 * Idempotent by construction: it only ever clears a newline, and a brace already on the right line
 * has none to clear. The token-equality self-check at the end of format_source covers the rest. */

static int item_is(const Item *it, const char *text) {
    size_t n = strlen(text);
    return (size_t)it->len == n && strncmp(it->s, text, n) == 0;
}

static void canonicalize_braces(Items *items) {
    for (int i = 1; i < items->n; i++) {
        Item *it = &items->v[i];
        if (it->nl_before == 0) continue;
        if (it->kind == K_PUNCT && item_is(it, "{")) {
            /* Never past a comment: a `{` after a trailing comment cannot move onto that line
             * without commenting itself out. */
            if (items->v[i - 1].kind != K_COMMENT) {
                it->nl_before = 0;
                it->spaces_before = 1;
            }
        } else if (it->kind == K_WORD && item_is(it, "else")) {
            const Item *prev = &items->v[i - 1];
            if (item_is(prev, "}") && prev->kind == K_PUNCT) {
                it->nl_before = 0;
                it->spaces_before = 1;
            }
        }
    }
}

/* Refuses nesting deep enough for the indentation itself to become the output. Every line is
 * indented by four spaces per open bracket, so the text this produces is O(lines x depth) -- which
 * for input that is *only* nesting is quadratic in its own size: 32 KB of nested blocks formatted
 * to 256 MB, at 9.7 GB of peak RSS, and through the language server a 24 KB document became a
 * 144 MB reply (docs/reviews/tasks/ A18). The quadratic output is correct, so it is the depth
 * that has to be bounded, not the indenting; 200 is the same limit the regex compiler puts on its
 * own nesting, and real code does not pass about 15. Checked once here rather than inside the
 * emission passes, which run up to 60 times over the same items. Returns 0 and fills `err`. */
#define FORMAT_MAX_NESTING 200

static int nesting_within_limit(const Items *items, char *err, size_t err_size) {
    int depth = 0, line = 1, worst = 0, worst_line = 1;
    /* Counted per kind, because "202 brackets open" is not a number anyone can act on: a document
     * reaching the limit is usually a deep call chain *or* a deep block nest, and the reader needs
     * to know which to go and unnest. Snapshotted at the deepest point rather than totalled, so the
     * three numbers always add up to the one beside them (docs/reviews/tasks/ F17). */
    int open_paren = 0, open_square = 0, open_brace = 0;
    int worst_paren = 0, worst_square = 0, worst_brace = 0;
    for (int i = 0; i < items->n; i++) {
        const Item *it = &items->v[i];
        line += it->nl_before;
        if (it->kind == K_PUNCT && opens(it)) {
            depth++;
            if (is(it, "(")) open_paren++;
            else if (is(it, "[")) open_square++;
            else open_brace++;
            if (depth > worst) {
                worst = depth;
                worst_line = line;
                worst_paren = open_paren;
                worst_square = open_square;
                worst_brace = open_brace;
            }
        } else if (it->kind == K_PUNCT && closes(it) && depth > 0) {
            depth--;
            if (is(it, ")")) open_paren--;
            else if (is(it, "]")) open_square--;
            else open_brace--;
        }
    }
    if (worst > FORMAT_MAX_NESTING) {
        snprintf(err, err_size,
                 "line %d: nesting is too deep to format (%d open: %d '(', %d '[', %d '{'; the limit "
                 "is %d, and the indentation alone would be %d spaces a line)",
                 worst_line, worst, worst_paren, worst_square, worst_brace, FORMAT_MAX_NESTING,
                 4 * worst);
        return 0;
    }
    return 1;
}

char *format_source(const char *src, size_t len, int width, int canonical, char *err, size_t err_size) {
    Items items = {0};
    if (!scan(src, len, &items, err, err_size)) { free(items.v); return NULL; }
    if (!nesting_within_limit(&items, err, err_size)) { free(items.v); return NULL; }
    sort_use_runs(&items);
    if (canonical) canonicalize_braces(&items);

    ItemPos *pos = ziman_xmalloc((size_t)(items.n + 1) * sizeof(ItemPos));
    Buf out = {0};
    for (int pass = 0; pass < 60; pass++) {
        emit_pass(&items, &out, pos);
        if (out.over) {
            snprintf(err, err_size,
                     "formatting this would produce more than %u MB of output -- the indentation is "
                     "four spaces per open bracket, so a deeply nested document of many lines grows "
                     "much faster than its own size",
                     (unsigned)(FORMAT_MAX_OUTPUT / 1048576u));
            free(items.v);
            free(pos);
            free(out.s);
            return NULL;
        }
        int changed = normalize_vertical(&items, pos);
        if (width > 0 && wrap_once(&items, pos, &out, width)) changed = 1;
        if (!changed) break;
    }
    char *text = align_trailing_comments(&out, &items, pos);
    size_t text_len = strlen(text);

    /* Self-check: the formatted text must contain exactly the same code tokens and comments. */
    Items again = {0};
    char scratch[128];
    int ok = scan(text, text_len, &again, scratch, sizeof scratch) && again.n == items.n;
    for (int i = 0; ok && i < items.n; i++) {
        ok = items.v[i].kind == again.v[i].kind && items.v[i].len == again.v[i].len &&
             memcmp(items.v[i].s, again.v[i].s, (size_t)items.v[i].len) == 0;
    }
    free(again.v);
    free(items.v);
    free(pos);
    free(out.s);
    if (!ok) {
        free(text);
        snprintf(err, err_size, "internal error: formatting would change the program's tokens (not written)");
        return NULL;
    }
    return text;
}
