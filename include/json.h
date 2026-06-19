/*
 * Minimal zero-dependency JSON value model, parser, and serializer.
 *
 * Ownership: container values own their children. json_free() on a root
 * recursively frees the whole tree. Strings passed to constructors are
 * copied; the caller keeps ownership of its own buffers.
 */
#ifndef GPU_GRAPH_JSON_H
#define GPU_GRAPH_JSON_H

#include <stddef.h>

typedef enum {
    JSON_NULL,
    JSON_BOOL,
    JSON_NUMBER,
    JSON_STRING,
    JSON_ARRAY,
    JSON_OBJECT
} json_type;

typedef struct json_value json_value;

struct json_value {
    json_type type;
    union {
        int boolean;
        double number;
        char *string;
        struct {
            json_value **items;
            size_t count;
            size_t cap;
        } array;
        struct {
            char **keys;
            json_value **values;
            size_t count;
            size_t cap;
        } object;
    } as;
};

/* Construction. All return a heap value, or NULL on allocation failure. */
json_value *json_new_null(void);
json_value *json_new_bool(int b);
json_value *json_new_number(double n);
json_value *json_new_string(const char *s);                 /* copies s    */
json_value *json_new_string_len(const char *s, size_t len); /* copies s    */
json_value *json_new_array(void);
json_value *json_new_object(void);

/*
 * Mutation. The container takes ownership of `item`/`val` on success (it will
 * be freed with the container). On failure the caller still owns it. Keys are
 * copied. Return 0 on success, -1 on failure.
 */
int json_array_append(json_value *arr, json_value *item);
int json_object_set(json_value *obj, const char *key, json_value *val);

/* Convenience setters that build+insert a leaf; return 0 / -1. */
int json_object_set_string(json_value *obj, const char *key, const char *s);
int json_object_set_number(json_value *obj, const char *key, double n);
int json_object_set_bool(json_value *obj, const char *key, int b);

/* Access. Return NULL / default if absent or of the wrong type. */
const json_value *json_object_get(const json_value *obj, const char *key);
const json_value *json_array_get(const json_value *arr, size_t i);
size_t json_array_count(const json_value *arr);
const char *json_as_string(const json_value *v);
int json_as_bool(const json_value *v, int dflt);
double json_as_number(const json_value *v, double dflt);
int json_is(const json_value *v, json_type t);

/* Parse `len` bytes of JSON text. Returns NULL on syntax error or OOM. */
json_value *json_parse(const char *text, size_t len);

/* Serialize to a compact heap string (caller frees). NULL on OOM. */
char *json_serialize(const json_value *v);

/* Deep-copy a value (NULL-safe; returns NULL for NULL input or on OOM). */
json_value *json_clone(const json_value *v);

void json_free(json_value *v);

#endif /* GPU_GRAPH_JSON_H */
