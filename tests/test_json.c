/* Lightweight zero-dependency test harness for the JSON module. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        g_checks++;                                                       \
        if (!(cond)) {                                                    \
            g_failures++;                                                 \
            fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                 \
    } while (0)

#define CHECK_STR_EQ(a, b)                                                \
    do {                                                                  \
        g_checks++;                                                       \
        const char *_a = (a), *_b = (b);                                  \
        if (!_a || !_b || strcmp(_a, _b) != 0) {                          \
            g_failures++;                                                 \
            fprintf(stderr, "  FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__,  \
                    __LINE__, _a ? _a : "(null)", _b ? _b : "(null)");    \
        }                                                                 \
    } while (0)

static void test_scalars(void)
{
    json_value *v;

    v = json_parse("true", 4);
    CHECK(json_is(v, JSON_BOOL) && json_as_bool(v, 0) == 1);
    json_free(v);

    v = json_parse("false", 5);
    CHECK(json_is(v, JSON_BOOL) && json_as_bool(v, 1) == 0);
    json_free(v);

    v = json_parse("null", 4);
    CHECK(json_is(v, JSON_NULL));
    json_free(v);

    v = json_parse("42", 2);
    CHECK(json_is(v, JSON_NUMBER) && json_as_number(v, 0) == 42.0);
    json_free(v);

    v = json_parse("-3.5e2", 6);
    CHECK(json_is(v, JSON_NUMBER) && json_as_number(v, 0) == -350.0);
    json_free(v);
}

static void test_string_escapes(void)
{
    json_value *v = json_parse("\"a\\n\\t\\\"\\u0041\\u00e9\"", 21);
    CHECK(v != NULL);
    /* a, newline, tab, quote, 'A', then é as UTF-8 (0xC3 0xA9). */
    CHECK_STR_EQ(json_as_string(v), "a\n\t\"A\xc3\xa9");
    json_free(v);

    /* Surrogate pair for U+1F600 (😀) -> F0 9F 98 80 */
    v = json_parse("\"\\uD83D\\uDE00\"", 14);
    CHECK(v != NULL);
    CHECK_STR_EQ(json_as_string(v), "\xf0\x9f\x98\x80");
    json_free(v);
}

static void test_object_and_array(void)
{
    const char *text =
        "{\"name\":\"gpu\",\"count\":2,\"ids\":[10,20,30],\"ok\":true}";
    json_value *v = json_parse(text, strlen(text));
    CHECK(json_is(v, JSON_OBJECT));
    CHECK_STR_EQ(json_as_string(json_object_get(v, "name")), "gpu");
    CHECK(json_as_number(json_object_get(v, "count"), 0) == 2.0);
    CHECK(json_as_bool(json_object_get(v, "ok"), 0) == 1);

    const json_value *ids = json_object_get(v, "ids");
    CHECK(json_array_count(ids) == 3);
    CHECK(json_as_number(json_array_get(ids, 0), 0) == 10.0);
    CHECK(json_as_number(json_array_get(ids, 2), 0) == 30.0);
    json_free(v);
}

static void test_roundtrip(void)
{
    const char *text = "{\"a\":[1,2,3],\"b\":{\"c\":true},\"d\":null}";
    json_value *v = json_parse(text, strlen(text));
    CHECK(v != NULL);
    char *out = json_serialize(v);
    CHECK_STR_EQ(out, text);
    free(out);
    json_free(v);
}

static void test_serialize_escapes(void)
{
    json_value *obj = json_new_object();
    json_object_set_string(obj, "msg", "line1\nline2\t\"q\"\\b");
    char *out = json_serialize(obj);
    CHECK_STR_EQ(out, "{\"msg\":\"line1\\nline2\\t\\\"q\\\"\\\\b\"}");
    free(out);
    json_free(obj);
}

static void test_clone(void)
{
    const char *text = "{\"a\":[1,{\"x\":\"y\"}],\"b\":false}";
    json_value *v = json_parse(text, strlen(text));
    json_value *c = json_clone(v);
    json_free(v); /* clone must be independent */
    char *out = json_serialize(c);
    CHECK_STR_EQ(out, text);
    free(out);
    json_free(c);
}

static void test_invalid(void)
{
    CHECK(json_parse("{", 1) == NULL);
    CHECK(json_parse("[1,2,", 5) == NULL);
    CHECK(json_parse("tru", 3) == NULL);
    CHECK(json_parse("{\"a\":}", 6) == NULL);
    CHECK(json_parse("123abc", 6) == NULL);
    CHECK(json_parse("\"unterminated", 13) == NULL);
    CHECK(json_parse("", 0) == NULL);
    CHECK(json_parse("{} junk", 7) == NULL);
}

static void test_builder(void)
{
    json_value *root = json_new_object();
    json_object_set_string(root, "vendor", "amd");
    json_object_set_number(root, "vram", 2147483648.0);
    json_value *arr = json_new_array();
    json_array_append(arr, json_new_number(0));
    json_array_append(arr, json_new_number(1));
    json_object_set(root, "nodes", arr);
    char *out = json_serialize(root);
    CHECK_STR_EQ(out,
                 "{\"vendor\":\"amd\",\"vram\":2147483648,\"nodes\":[0,1]}");
    free(out);
    json_free(root);
}

int main(void)
{
    test_scalars();
    test_string_escapes();
    test_object_and_array();
    test_roundtrip();
    test_serialize_escapes();
    test_clone();
    test_invalid();
    test_builder();

    printf("json tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
