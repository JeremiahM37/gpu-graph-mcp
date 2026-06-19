#include "query.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ----------------------------------------------------------------------- */
/* Tokenizer                                                                */
/* ----------------------------------------------------------------------- */

#define MAX_TOKENS 128
#define TOK_LEN 96

typedef struct {
    char text[TOK_LEN];
    int is_string; /* came from a quoted literal */
} token;

/* Tokenize `s`. Returns token count, or -1 on error (msg in *err). */
static int tokenize(const char *s, token *toks, int max, const char **err)
{
    int n = 0;
    const char *p = s;
    while (*p) {
        if (isspace((unsigned char)*p)) {
            p++;
            continue;
        }
        if (n >= max) {
            *err = "query too long";
            return -1;
        }
        token *t = &toks[n];
        t->is_string = 0;

        if (*p == '"' || *p == '\'') {
            char q = *p++;
            size_t i = 0;
            while (*p && *p != q) {
                if (i < TOK_LEN - 1) {
                    t->text[i++] = *p;
                }
                p++;
            }
            if (*p != q) {
                *err = "unterminated string literal";
                return -1;
            }
            p++;
            t->text[i] = '\0';
            t->is_string = 1;
            n++;
            continue;
        }
        /* Two-char operators. */
        if ((p[0] == '-' && p[1] == '>') || (p[0] == '>' && p[1] == '=') ||
            (p[0] == '<' && p[1] == '=') || (p[0] == '!' && p[1] == '=')) {
            t->text[0] = p[0];
            t->text[1] = p[1];
            t->text[2] = '\0';
            p += 2;
            n++;
            continue;
        }
        /* A '-' immediately before a digit starts a negative number literal
         * (e.g. WHERE d.x > -5); otherwise '-' is punctuation ("-[", "]->"). */
        int neg_number = (*p == '-' && isdigit((unsigned char)p[1]));
        if (!neg_number && strchr("()[]:,.=<>-", *p)) {
            t->text[0] = *p++;
            t->text[1] = '\0';
            n++;
            continue;
        }
        /* Identifier / number. */
        size_t i = 0;
        while (*p && (isalnum((unsigned char)*p) || *p == '_' || *p == '.' ||
                      *p == '-')) {
            /* '.' and '-' inside bare words are ambiguous; stop so field access
             * (a.b) and arrows tokenize separately. Allow them only for numbers. */
            if ((*p == '.' || *p == '-') && !(isdigit((unsigned char)p[1]))) {
                break;
            }
            if (i < TOK_LEN - 1) {
                t->text[i++] = *p;
            }
            p++;
        }
        if (i == 0) {
            *err = "unexpected character in query";
            return -1;
        }
        t->text[i] = '\0';
        n++;
    }
    return n;
}

/* ----------------------------------------------------------------------- */
/* Parser + model                                                           */
/* ----------------------------------------------------------------------- */

typedef enum { OP_EQ, OP_NE, OP_GT, OP_LT, OP_GE, OP_LE, OP_CONTAINS } cmp_op;

typedef struct {
    char var[TOK_LEN];
    char field[TOK_LEN];
    cmp_op op;
    int is_num;
    int is_bool;
    int bval;
    double num;
    char str[TOK_LEN];
} condition;

typedef struct {
    char var[TOK_LEN];
    node_type type;
    int has_type;
} qnode;

typedef struct {
    qnode a;
    int has_edge;
    edge_type edge;
    int edge_any;
    qnode b;
    condition conds[8];
    int ncond;
    char ret[2][TOK_LEN];
    int nret;
} query;

typedef struct {
    token *toks;
    int n;
    int pos;
    const char *err;
} parser;

static const char *peek(parser *ps)
{
    return ps->pos < ps->n ? ps->toks[ps->pos].text : "";
}
static int peek_is_string(parser *ps)
{
    return ps->pos < ps->n && ps->toks[ps->pos].is_string;
}
static const char *advance(parser *ps)
{
    return ps->pos < ps->n ? ps->toks[ps->pos++].text : "";
}
static int accept(parser *ps, const char *kw)
{
    if (ps->pos < ps->n && strcasecmp(ps->toks[ps->pos].text, kw) == 0 &&
        !ps->toks[ps->pos].is_string) {
        ps->pos++;
        return 1;
    }
    return 0;
}
static int expect(parser *ps, const char *kw)
{
    if (!accept(ps, kw)) {
        ps->err = "unexpected token (syntax error)";
        return 0;
    }
    return 1;
}

static int parse_node_type(const char *s, node_type *out)
{
    if (strcasecmp(s, "Device") == 0) { *out = NODE_DEVICE; return 1; }
    if (strcasecmp(s, "Process") == 0) { *out = NODE_PROCESS; return 1; }
    if (strcasecmp(s, "Allocation") == 0) { *out = NODE_ALLOCATION; return 1; }
    if (strcasecmp(s, "Workload") == 0) { *out = NODE_WORKLOAD; return 1; }
    if (strcasecmp(s, "Driver") == 0) { *out = NODE_DRIVER; return 1; }
    if (strcasecmp(s, "Kernel") == 0) { *out = NODE_KERNEL; return 1; }
    return 0;
}

static int parse_edge_type(const char *s, edge_type *out)
{
    if (strcasecmp(s, "RUNS_ON") == 0) { *out = EDGE_RUNS_ON; return 1; }
    if (strcasecmp(s, "ALLOCATES") == 0) { *out = EDGE_ALLOCATES; return 1; }
    if (strcasecmp(s, "LOCATED_ON") == 0) { *out = EDGE_LOCATED_ON; return 1; }
    if (strcasecmp(s, "MANAGED_BY") == 0) { *out = EDGE_MANAGED_BY; return 1; }
    if (strcasecmp(s, "LINKED_VIA") == 0) { *out = EDGE_LINKED_VIA; return 1; }
    return 0;
}

static int parse_qnode(parser *ps, qnode *qn)
{
    if (!expect(ps, "(")) {
        return 0;
    }
    const char *var = advance(ps);
    if (!*var) {
        ps->err = "expected variable name";
        return 0;
    }
    snprintf(qn->var, sizeof(qn->var), "%s", var);
    qn->has_type = 0;
    if (accept(ps, ":")) {
        const char *type = advance(ps);
        if (!parse_node_type(type, &qn->type)) {
            ps->err = "unknown node type";
            return 0;
        }
        qn->has_type = 1;
    }
    return expect(ps, ")");
}

static int parse_condition(parser *ps, condition *c)
{
    const char *var = advance(ps);
    snprintf(c->var, sizeof(c->var), "%s", var);
    if (!expect(ps, ".")) {
        return 0;
    }
    const char *field = advance(ps);
    if (!*field) {
        ps->err = "expected field name";
        return 0;
    }
    snprintf(c->field, sizeof(c->field), "%s", field);

    if (accept(ps, "=")) { c->op = OP_EQ; }
    else if (accept(ps, "!=")) { c->op = OP_NE; }
    else if (accept(ps, ">=")) { c->op = OP_GE; }
    else if (accept(ps, "<=")) { c->op = OP_LE; }
    else if (accept(ps, ">")) { c->op = OP_GT; }
    else if (accept(ps, "<")) { c->op = OP_LT; }
    else if (accept(ps, "CONTAINS")) { c->op = OP_CONTAINS; }
    else { ps->err = "expected comparison operator"; return 0; }

    int was_string = peek_is_string(ps);
    const char *val = advance(ps);
    if (!*val && !was_string) {
        ps->err = "expected value";
        return 0;
    }
    snprintf(c->str, sizeof(c->str), "%s", val);
    c->is_num = 0;
    c->is_bool = 0;
    /* Unquoted true/false are boolean literals; otherwise try numeric. */
    if (!was_string) {
        if (strcmp(val, "true") == 0 || strcmp(val, "false") == 0) {
            c->is_bool = 1;
            c->bval = (strcmp(val, "true") == 0);
        } else {
            char *endp = NULL;
            c->num = strtod(val, &endp);
            c->is_num = (*val && *endp == '\0');
        }
    }
    return 1;
}

static int parse_query(parser *ps, query *q)
{
    memset(q, 0, sizeof(*q));
    if (!expect(ps, "MATCH")) {
        return 0;
    }
    if (!parse_qnode(ps, &q->a)) {
        return 0;
    }
    if (strcmp(peek(ps), "-") == 0) {
        advance(ps); /* - */
        if (!expect(ps, "[")) {
            return 0;
        }
        if (accept(ps, ":")) {
            const char *e = advance(ps);
            if (!parse_edge_type(e, &q->edge)) {
                ps->err = "unknown edge type";
                return 0;
            }
        } else {
            q->edge_any = 1;
        }
        if (!expect(ps, "]") || !expect(ps, "->")) {
            return 0;
        }
        if (!parse_qnode(ps, &q->b)) {
            return 0;
        }
        q->has_edge = 1;
    }

    if (accept(ps, "WHERE")) {
        for (;;) {
            if (q->ncond >= 8) {
                ps->err = "too many WHERE conditions";
                return 0;
            }
            if (!parse_condition(ps, &q->conds[q->ncond])) {
                return 0;
            }
            q->ncond++;
            if (!accept(ps, "AND")) {
                break;
            }
        }
    }

    if (!expect(ps, "RETURN")) {
        return 0;
    }
    for (;;) {
        const char *var = advance(ps);
        if (!*var) {
            ps->err = "expected return variable";
            return 0;
        }
        if (q->nret >= 2) {
            ps->err = "RETURN supports at most two variables";
            return 0;
        }
        snprintf(q->ret[q->nret++], sizeof(q->ret[0]), "%s", var);
        if (!accept(ps, ",")) {
            break;
        }
    }
    if (ps->pos != ps->n) {
        ps->err = "trailing tokens after RETURN";
        return 0;
    }
    return 1;
}

/* ----------------------------------------------------------------------- */
/* Evaluation                                                               */
/* ----------------------------------------------------------------------- */

static int cond_matches(const condition *c, graph_node *n)
{
    const json_value *v = json_object_get(n->props, c->field);
    if (!v) {
        return 0;
    }
    if (c->is_bool) {
        if (!json_is(v, JSON_BOOL)) {
            return 0;
        }
        int b = v->as.boolean;
        if (c->op == OP_EQ) return b == c->bval;
        if (c->op == OP_NE) return b != c->bval;
        return 0;
    }
    if (c->is_num) {
        if (!json_is(v, JSON_NUMBER)) {
            return 0;
        }
        double x = v->as.number;
        switch (c->op) {
        case OP_EQ: return x == c->num;
        case OP_NE: return x != c->num;
        case OP_GT: return x > c->num;
        case OP_LT: return x < c->num;
        case OP_GE: return x >= c->num;
        case OP_LE: return x <= c->num;
        case OP_CONTAINS: return 0;
        }
        return 0;
    }
    const char *s = json_as_string(v);
    if (!s) {
        return 0;
    }
    switch (c->op) {
    case OP_EQ: return strcmp(s, c->str) == 0;
    case OP_NE: return strcmp(s, c->str) != 0;
    case OP_CONTAINS: return strstr(s, c->str) != NULL;
    default: return 0; /* ordering ops on strings unsupported */
    }
}

/* Apply all conditions that target `var` to node `n`. */
static int conds_ok(const query *q, const char *var, graph_node *n)
{
    for (int i = 0; i < q->ncond; i++) {
        if (strcmp(q->conds[i].var, var) == 0 && !cond_matches(&q->conds[i], n)) {
            return 0;
        }
    }
    return 1;
}

static int node_ok(const query *q, const qnode *qn, graph_node *n)
{
    if (qn->has_type && n->type != qn->type) {
        return 0;
    }
    return conds_ok(q, qn->var, n);
}

static json_value *emit_row(const query *q, graph_node *na, graph_node *nb)
{
    if (q->nret == 1) {
        graph_node *want = strcmp(q->ret[0], q->a.var) == 0 ? na : nb;
        return graph_node_to_json(want);
    }
    json_value *row = json_new_object();
    if (!row) {
        return NULL;
    }
    for (int i = 0; i < q->nret; i++) {
        graph_node *src = strcmp(q->ret[i], q->a.var) == 0 ? na : nb;
        json_value *jn = graph_node_to_json(src);
        if (!jn || json_object_set(row, q->ret[i], jn) != 0) {
            json_free(jn);
            json_free(row);
            return NULL;
        }
    }
    return row;
}

static int return_vars_valid(const query *q)
{
    for (int i = 0; i < q->nret; i++) {
        int ok = strcmp(q->ret[i], q->a.var) == 0 ||
                 (q->has_edge && strcmp(q->ret[i], q->b.var) == 0);
        if (!ok) {
            return 0;
        }
    }
    return 1;
}

json_value *query_run(graph *g, const char *pattern, const char **err)
{
    const char *local_err = NULL;
    if (!err) {
        err = &local_err;
    }
    *err = NULL;
    if (!g || !pattern) {
        *err = "missing graph or pattern";
        return NULL;
    }

    token toks[MAX_TOKENS];
    int n = tokenize(pattern, toks, MAX_TOKENS, err);
    if (n < 0) {
        return NULL;
    }
    parser ps = {toks, n, 0, NULL};
    query q;
    if (!parse_query(&ps, &q)) {
        *err = ps.err ? ps.err : "parse error";
        return NULL;
    }
    if (!return_vars_valid(&q)) {
        *err = "RETURN references an unknown variable";
        return NULL;
    }

    json_value *out = json_new_array();
    if (!out) {
        *err = "out of memory";
        return NULL;
    }

    if (!q.has_edge) {
        for (size_t i = 0; i < graph_node_count(g); i++) {
            graph_node *node = graph_node_at(g, i);
            if (node_ok(&q, &q.a, node)) {
                json_value *row = emit_row(&q, node, NULL);
                if (row) {
                    json_array_append(out, row);
                }
            }
        }
    } else {
        for (size_t i = 0; i < graph_edge_count(g); i++) {
            graph_edge *e = graph_edge_at(g, i);
            if (!q.edge_any && e->type != q.edge) {
                continue;
            }
            graph_node *na = graph_get_node(g, e->from);
            graph_node *nb = graph_get_node(g, e->to);
            if (!na || !nb) {
                continue;
            }
            if (node_ok(&q, &q.a, na) && node_ok(&q, &q.b, nb)) {
                json_value *row = emit_row(&q, na, nb);
                if (row) {
                    json_array_append(out, row);
                }
            }
        }
    }
    return out;
}
