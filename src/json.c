/* Minimal JSON parser/serializer. See json.h for the contract. */
#include "json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ----------------------------------------------------------------------- */
/* Construction                                                            */
/* ----------------------------------------------------------------------- */

static json_value *value_new(json_type t)
{
    json_value *v = calloc(1, sizeof(*v));
    if (v) {
        v->type = t;
    }
    return v;
}

json_value *json_new_null(void) { return value_new(JSON_NULL); }

json_value *json_new_bool(int b)
{
    json_value *v = value_new(JSON_BOOL);
    if (v) {
        v->as.boolean = b ? 1 : 0;
    }
    return v;
}

json_value *json_new_number(double n)
{
    json_value *v = value_new(JSON_NUMBER);
    if (v) {
        v->as.number = n;
    }
    return v;
}

json_value *json_new_string_len(const char *s, size_t len)
{
    json_value *v = value_new(JSON_STRING);
    if (!v) {
        return NULL;
    }
    v->as.string = malloc(len + 1);
    if (!v->as.string) {
        free(v);
        return NULL;
    }
    if (len) {
        memcpy(v->as.string, s, len);
    }
    v->as.string[len] = '\0';
    return v;
}

json_value *json_new_string(const char *s)
{
    return json_new_string_len(s, s ? strlen(s) : 0);
}

json_value *json_new_array(void) { return value_new(JSON_ARRAY); }
json_value *json_new_object(void) { return value_new(JSON_OBJECT); }

int json_array_append(json_value *arr, json_value *item)
{
    if (!arr || arr->type != JSON_ARRAY || !item) {
        return -1;
    }
    if (arr->as.array.count == arr->as.array.cap) {
        size_t cap = arr->as.array.cap ? arr->as.array.cap * 2 : 4;
        json_value **items = realloc(arr->as.array.items, cap * sizeof(*items));
        if (!items) {
            return -1;
        }
        arr->as.array.items = items;
        arr->as.array.cap = cap;
    }
    arr->as.array.items[arr->as.array.count++] = item;
    return 0;
}

int json_object_set(json_value *obj, const char *key, json_value *val)
{
    if (!obj || obj->type != JSON_OBJECT || !key || !val) {
        return -1;
    }
    if (obj->as.object.count == obj->as.object.cap) {
        size_t cap = obj->as.object.cap ? obj->as.object.cap * 2 : 4;
        char **keys = realloc(obj->as.object.keys, cap * sizeof(*keys));
        if (!keys) {
            return -1;
        }
        obj->as.object.keys = keys;
        json_value **vals = realloc(obj->as.object.values, cap * sizeof(*vals));
        if (!vals) {
            return -1;
        }
        obj->as.object.values = vals;
        obj->as.object.cap = cap;
    }
    char *kdup = malloc(strlen(key) + 1);
    if (!kdup) {
        return -1;
    }
    strcpy(kdup, key);
    obj->as.object.keys[obj->as.object.count] = kdup;
    obj->as.object.values[obj->as.object.count] = val;
    obj->as.object.count++;
    return 0;
}

int json_object_set_string(json_value *obj, const char *key, const char *s)
{
    json_value *v = json_new_string(s);
    if (!v || json_object_set(obj, key, v) != 0) {
        json_free(v);
        return -1;
    }
    return 0;
}

int json_object_set_number(json_value *obj, const char *key, double n)
{
    json_value *v = json_new_number(n);
    if (!v || json_object_set(obj, key, v) != 0) {
        json_free(v);
        return -1;
    }
    return 0;
}

int json_object_set_bool(json_value *obj, const char *key, int b)
{
    json_value *v = json_new_bool(b);
    if (!v || json_object_set(obj, key, v) != 0) {
        json_free(v);
        return -1;
    }
    return 0;
}

/* ----------------------------------------------------------------------- */
/* Access                                                                  */
/* ----------------------------------------------------------------------- */

const json_value *json_object_get(const json_value *obj, const char *key)
{
    if (!obj || obj->type != JSON_OBJECT || !key) {
        return NULL;
    }
    for (size_t i = 0; i < obj->as.object.count; i++) {
        if (strcmp(obj->as.object.keys[i], key) == 0) {
            return obj->as.object.values[i];
        }
    }
    return NULL;
}

const json_value *json_array_get(const json_value *arr, size_t i)
{
    if (!arr || arr->type != JSON_ARRAY || i >= arr->as.array.count) {
        return NULL;
    }
    return arr->as.array.items[i];
}

size_t json_array_count(const json_value *arr)
{
    if (!arr || arr->type != JSON_ARRAY) {
        return 0;
    }
    return arr->as.array.count;
}

const char *json_as_string(const json_value *v)
{
    return (v && v->type == JSON_STRING) ? v->as.string : NULL;
}

int json_as_bool(const json_value *v, int dflt)
{
    return (v && v->type == JSON_BOOL) ? v->as.boolean : dflt;
}

double json_as_number(const json_value *v, double dflt)
{
    return (v && v->type == JSON_NUMBER) ? v->as.number : dflt;
}

int json_is(const json_value *v, json_type t) { return v && v->type == t; }

/* ----------------------------------------------------------------------- */
/* Free                                                                    */
/* ----------------------------------------------------------------------- */

void json_free(json_value *v)
{
    if (!v) {
        return;
    }
    switch (v->type) {
    case JSON_STRING:
        free(v->as.string);
        break;
    case JSON_ARRAY:
        for (size_t i = 0; i < v->as.array.count; i++) {
            json_free(v->as.array.items[i]);
        }
        free(v->as.array.items);
        break;
    case JSON_OBJECT:
        for (size_t i = 0; i < v->as.object.count; i++) {
            free(v->as.object.keys[i]);
            json_free(v->as.object.values[i]);
        }
        free(v->as.object.keys);
        free(v->as.object.values);
        break;
    default:
        break;
    }
    free(v);
}

json_value *json_clone(const json_value *v)
{
    if (!v) {
        return NULL;
    }
    switch (v->type) {
    case JSON_NULL:
        return json_new_null();
    case JSON_BOOL:
        return json_new_bool(v->as.boolean);
    case JSON_NUMBER:
        return json_new_number(v->as.number);
    case JSON_STRING:
        return json_new_string(v->as.string);
    case JSON_ARRAY: {
        json_value *arr = json_new_array();
        if (!arr) {
            return NULL;
        }
        for (size_t i = 0; i < v->as.array.count; i++) {
            json_value *child = json_clone(v->as.array.items[i]);
            if (!child || json_array_append(arr, child) != 0) {
                json_free(child);
                json_free(arr);
                return NULL;
            }
        }
        return arr;
    }
    case JSON_OBJECT: {
        json_value *obj = json_new_object();
        if (!obj) {
            return NULL;
        }
        for (size_t i = 0; i < v->as.object.count; i++) {
            json_value *child = json_clone(v->as.object.values[i]);
            if (!child || json_object_set(obj, v->as.object.keys[i], child) != 0) {
                json_free(child);
                json_free(obj);
                return NULL;
            }
        }
        return obj;
    }
    }
    return NULL;
}

/* ----------------------------------------------------------------------- */
/* Parser                                                                  */
/* ----------------------------------------------------------------------- */

/* Bound recursion so a malicious/buggy client cannot crash the server with
 * deeply nested input (e.g. "[[[[...]]]]"). Real JSON — and MCP messages in
 * particular — are shallow; 200 is far above any legitimate need. */
#define JSON_MAX_DEPTH 200

typedef struct {
    const char *p;
    const char *end;
    int depth;
} parser;

static void skip_ws(parser *ps)
{
    while (ps->p < ps->end) {
        char c = *ps->p;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            ps->p++;
        } else {
            break;
        }
    }
}

static json_value *parse_value(parser *ps);

/* Encode a Unicode code point as UTF-8 into buf (writes 1..4 bytes). */
static size_t utf8_encode(unsigned cp, char *buf)
{
    if (cp <= 0x7F) {
        buf[0] = (char)cp;
        return 1;
    }
    if (cp <= 0x7FF) {
        buf[0] = (char)(0xC0 | (cp >> 6));
        buf[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp <= 0xFFFF) {
        buf[0] = (char)(0xE0 | (cp >> 12));
        buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    buf[0] = (char)(0xF0 | (cp >> 18));
    buf[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    buf[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    buf[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static int parse_hex4(parser *ps, unsigned *out)
{
    if (ps->end - ps->p < 4) {
        return -1;
    }
    unsigned val = 0;
    for (int i = 0; i < 4; i++) {
        char c = ps->p[i];
        val <<= 4;
        if (c >= '0' && c <= '9') {
            val |= (unsigned)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            val |= (unsigned)(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            val |= (unsigned)(c - 'A' + 10);
        } else {
            return -1;
        }
    }
    ps->p += 4;
    *out = val;
    return 0;
}

/* Parse a JSON string (ps->p points just past the opening quote). */
static char *parse_string_raw(parser *ps)
{
    size_t cap = 16, len = 0;
    char *out = malloc(cap);
    if (!out) {
        return NULL;
    }
    while (ps->p < ps->end) {
        char c = *ps->p++;
        if (c == '"') {
            out[len] = '\0';
            return out;
        }
        char chunk[4];
        size_t chunk_len = 0;
        if (c == '\\') {
            if (ps->p >= ps->end) {
                break;
            }
            char esc = *ps->p++;
            switch (esc) {
            case '"': chunk[0] = '"'; chunk_len = 1; break;
            case '\\': chunk[0] = '\\'; chunk_len = 1; break;
            case '/': chunk[0] = '/'; chunk_len = 1; break;
            case 'b': chunk[0] = '\b'; chunk_len = 1; break;
            case 'f': chunk[0] = '\f'; chunk_len = 1; break;
            case 'n': chunk[0] = '\n'; chunk_len = 1; break;
            case 'r': chunk[0] = '\r'; chunk_len = 1; break;
            case 't': chunk[0] = '\t'; chunk_len = 1; break;
            case 'u': {
                unsigned cp;
                if (parse_hex4(ps, &cp) != 0) {
                    free(out);
                    return NULL;
                }
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    /* High surrogate; expect a low surrogate next. */
                    if (ps->end - ps->p >= 2 && ps->p[0] == '\\' && ps->p[1] == 'u') {
                        ps->p += 2;
                        unsigned lo;
                        if (parse_hex4(ps, &lo) != 0) {
                            free(out);
                            return NULL;
                        }
                        if (lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        } else {
                            cp = 0xFFFD; /* unpaired */
                        }
                    } else {
                        cp = 0xFFFD;
                    }
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    cp = 0xFFFD; /* lone low surrogate */
                }
                chunk_len = utf8_encode(cp, chunk);
                break;
            }
            default:
                free(out);
                return NULL;
            }
        } else if ((unsigned char)c < 0x20) {
            free(out); /* control chars must be escaped */
            return NULL;
        } else {
            chunk[0] = c;
            chunk_len = 1;
        }

        if (len + chunk_len + 1 > cap) {
            while (len + chunk_len + 1 > cap) {
                cap *= 2;
            }
            char *grown = realloc(out, cap);
            if (!grown) {
                free(out);
                return NULL;
            }
            out = grown;
        }
        memcpy(out + len, chunk, chunk_len);
        len += chunk_len;
    }
    free(out);
    return NULL; /* unterminated */
}

static json_value *parse_string(parser *ps)
{
    ps->p++; /* skip opening quote */
    char *s = parse_string_raw(ps);
    if (!s) {
        return NULL;
    }
    json_value *v = value_new(JSON_STRING);
    if (!v) {
        free(s);
        return NULL;
    }
    v->as.string = s;
    return v;
}

static json_value *parse_number(parser *ps)
{
    const char *start = ps->p;
    if (ps->p < ps->end && (*ps->p == '-')) {
        ps->p++;
    }
    while (ps->p < ps->end) {
        char c = *ps->p;
        if ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.' ||
            c == 'e' || c == 'E') {
            ps->p++;
        } else {
            break;
        }
    }
    char buf[64];
    size_t n = (size_t)(ps->p - start);
    if (n == 0 || n >= sizeof(buf)) {
        return NULL;
    }
    memcpy(buf, start, n);
    buf[n] = '\0';
    char *endp = NULL;
    double d = strtod(buf, &endp);
    if (endp != buf + n) {
        return NULL;
    }
    return json_new_number(d);
}

static int match_literal(parser *ps, const char *lit)
{
    size_t n = strlen(lit);
    if ((size_t)(ps->end - ps->p) < n || memcmp(ps->p, lit, n) != 0) {
        return -1;
    }
    ps->p += n;
    return 0;
}

static json_value *parse_array(parser *ps)
{
    ps->p++; /* skip '[' */
    json_value *arr = json_new_array();
    if (!arr) {
        return NULL;
    }
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == ']') {
        ps->p++;
        return arr;
    }
    for (;;) {
        skip_ws(ps);
        json_value *item = parse_value(ps);
        if (!item || json_array_append(arr, item) != 0) {
            json_free(item);
            json_free(arr);
            return NULL;
        }
        skip_ws(ps);
        if (ps->p >= ps->end) {
            json_free(arr);
            return NULL;
        }
        if (*ps->p == ',') {
            ps->p++;
            continue;
        }
        if (*ps->p == ']') {
            ps->p++;
            return arr;
        }
        json_free(arr);
        return NULL;
    }
}

static json_value *parse_object(parser *ps)
{
    ps->p++; /* skip '{' */
    json_value *obj = json_new_object();
    if (!obj) {
        return NULL;
    }
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == '}') {
        ps->p++;
        return obj;
    }
    for (;;) {
        skip_ws(ps);
        if (ps->p >= ps->end || *ps->p != '"') {
            json_free(obj);
            return NULL;
        }
        ps->p++;
        char *key = parse_string_raw(ps);
        if (!key) {
            json_free(obj);
            return NULL;
        }
        skip_ws(ps);
        if (ps->p >= ps->end || *ps->p != ':') {
            free(key);
            json_free(obj);
            return NULL;
        }
        ps->p++;
        skip_ws(ps);
        json_value *val = parse_value(ps);
        if (!val || json_object_set(obj, key, val) != 0) {
            free(key);
            json_free(val);
            json_free(obj);
            return NULL;
        }
        free(key);
        skip_ws(ps);
        if (ps->p >= ps->end) {
            json_free(obj);
            return NULL;
        }
        if (*ps->p == ',') {
            ps->p++;
            continue;
        }
        if (*ps->p == '}') {
            ps->p++;
            return obj;
        }
        json_free(obj);
        return NULL;
    }
}

static json_value *parse_value_inner(parser *ps)
{
    skip_ws(ps);
    if (ps->p >= ps->end) {
        return NULL;
    }
    char c = *ps->p;
    switch (c) {
    case '{':
        return parse_object(ps);
    case '[':
        return parse_array(ps);
    case '"':
        return parse_string(ps);
    case 't':
        return match_literal(ps, "true") == 0 ? json_new_bool(1) : NULL;
    case 'f':
        return match_literal(ps, "false") == 0 ? json_new_bool(0) : NULL;
    case 'n':
        return match_literal(ps, "null") == 0 ? json_new_null() : NULL;
    default:
        if (c == '-' || (c >= '0' && c <= '9')) {
            return parse_number(ps);
        }
        return NULL;
    }
}

/* Depth-guarded entry to the recursive descent: rejects pathologically nested
 * input instead of overflowing the C stack. */
static json_value *parse_value(parser *ps)
{
    if (ps->depth >= JSON_MAX_DEPTH) {
        return NULL;
    }
    ps->depth++;
    json_value *v = parse_value_inner(ps);
    ps->depth--;
    return v;
}

json_value *json_parse(const char *text, size_t len)
{
    if (!text) {
        return NULL;
    }
    parser ps = { text, text + len, 0 };
    json_value *v = parse_value(&ps);
    if (!v) {
        return NULL;
    }
    skip_ws(&ps);
    if (ps.p != ps.end) {
        json_free(v); /* trailing garbage */
        return NULL;
    }
    return v;
}

/* ----------------------------------------------------------------------- */
/* Serializer                                                              */
/* ----------------------------------------------------------------------- */

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
    int err;
} sbuf;

static void sb_putn(sbuf *sb, const char *s, size_t n)
{
    if (sb->err) {
        return;
    }
    if (sb->len + n + 1 > sb->cap) {
        size_t cap = sb->cap ? sb->cap : 64;
        while (sb->len + n + 1 > cap) {
            cap *= 2;
        }
        char *grown = realloc(sb->buf, cap);
        if (!grown) {
            sb->err = 1;
            return;
        }
        sb->buf = grown;
        sb->cap = cap;
    }
    memcpy(sb->buf + sb->len, s, n);
    sb->len += n;
}

static void sb_putc(sbuf *sb, char c) { sb_putn(sb, &c, 1); }
static void sb_puts(sbuf *sb, const char *s) { sb_putn(sb, s, strlen(s)); }

static void sb_put_escaped(sbuf *sb, const char *s)
{
    static const char hex[] = "0123456789abcdef";
    sb_putc(sb, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        switch (c) {
        case '"': sb_puts(sb, "\\\""); break;
        case '\\': sb_puts(sb, "\\\\"); break;
        case '\b': sb_puts(sb, "\\b"); break;
        case '\f': sb_puts(sb, "\\f"); break;
        case '\n': sb_puts(sb, "\\n"); break;
        case '\r': sb_puts(sb, "\\r"); break;
        case '\t': sb_puts(sb, "\\t"); break;
        default:
            if (c < 0x20) {
                char u[6] = { '\\', 'u', '0', '0', hex[(c >> 4) & 0xF], hex[c & 0xF] };
                sb_putn(sb, u, 6);
            } else {
                sb_putc(sb, (char)c);
            }
        }
    }
    sb_putc(sb, '"');
}

static void sb_put_number(sbuf *sb, double n)
{
    char buf[32];
    if (isnan(n) || isinf(n)) {
        sb_puts(sb, "null"); /* JSON has no NaN/Inf */
        return;
    }
    /* Print integral values without a decimal point. */
    if (n == floor(n) && fabs(n) < 1e15) {
        snprintf(buf, sizeof(buf), "%lld", (long long)n);
    } else {
        /* Shortest decimal that round-trips back to the same double, so e.g.
         * 28.011 prints as "28.011" rather than "28.010999999999999". */
        for (int prec = 1; prec <= 17; prec++) {
            snprintf(buf, sizeof(buf), "%.*g", prec, n);
            if (strtod(buf, NULL) == n) {
                break;
            }
        }
    }
    sb_puts(sb, buf);
}

static void serialize_into(sbuf *sb, const json_value *v)
{
    if (!v) {
        sb_puts(sb, "null");
        return;
    }
    switch (v->type) {
    case JSON_NULL:
        sb_puts(sb, "null");
        break;
    case JSON_BOOL:
        sb_puts(sb, v->as.boolean ? "true" : "false");
        break;
    case JSON_NUMBER:
        sb_put_number(sb, v->as.number);
        break;
    case JSON_STRING:
        sb_put_escaped(sb, v->as.string);
        break;
    case JSON_ARRAY:
        sb_putc(sb, '[');
        for (size_t i = 0; i < v->as.array.count; i++) {
            if (i) {
                sb_putc(sb, ',');
            }
            serialize_into(sb, v->as.array.items[i]);
        }
        sb_putc(sb, ']');
        break;
    case JSON_OBJECT:
        sb_putc(sb, '{');
        for (size_t i = 0; i < v->as.object.count; i++) {
            if (i) {
                sb_putc(sb, ',');
            }
            sb_put_escaped(sb, v->as.object.keys[i]);
            sb_putc(sb, ':');
            serialize_into(sb, v->as.object.values[i]);
        }
        sb_putc(sb, '}');
        break;
    }
}

char *json_serialize(const json_value *v)
{
    sbuf sb = { 0 };
    serialize_into(&sb, v);
    if (sb.err) {
        free(sb.buf);
        return NULL;
    }
    if (!sb.buf) {
        sb.buf = malloc(1);
        if (!sb.buf) {
            return NULL;
        }
    }
    sb.buf[sb.len] = '\0';
    return sb.buf;
}
