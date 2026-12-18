/* Reading values out of a decoded message without trusting its shape.
   Each helper checks the type first, so a value Neovim sends in a newer or
   older form is passed over instead of putting the tree into an error
   state. */
#ifndef NEOGUI_MSG_H
#define NEOGUI_MSG_H

#include "neogui_mpack.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static inline bool msg_is_array(mpack_node_t n)
{
    return mpack_node_type(n) == mpack_type_array;
}

static inline bool msg_is_map(mpack_node_t n)
{
    return mpack_node_type(n) == mpack_type_map;
}

static inline bool msg_is_nil(mpack_node_t n)
{
    return mpack_node_type(n) == mpack_type_nil;
}

/* The number of items of an array, or 0 for anything else. */
static inline size_t msg_len(mpack_node_t n)
{
    return msg_is_array(n) ? mpack_node_array_length(n) : 0;
}

/* Item i of an array that has at least i + 1 items. */
static inline mpack_node_t msg_at(mpack_node_t n, size_t i)
{
    return mpack_node_array_at(n, i);
}

/* A double as an int64, saturating, with NaN as 0. */
static inline int64_t msg_double_to_int(double d)
{
    if (d != d) {
        return 0;
    }
    if (d >= 9.2e18) {
        return INT64_MAX;
    }
    if (d <= -9.2e18) {
        return INT64_MIN;
    }
    return (int64_t)d;
}

static inline bool msg_int(mpack_node_t n, int64_t *out)
{
    switch (mpack_node_type(n)) {
    case mpack_type_int:
        *out = mpack_node_i64(n);
        return true;
    case mpack_type_uint: {
        uint64_t u = mpack_node_u64(n);
        *out = u > (uint64_t)INT64_MAX ? INT64_MAX : (int64_t)u;
        return true;
    }
    case mpack_type_double:
        *out = msg_double_to_int(mpack_node_double(n));
        return true;
    case mpack_type_float:
        *out = msg_double_to_int((double)mpack_node_float(n));
        return true;
    default:
        return false;
    }
}

static inline bool msg_number(mpack_node_t n, double *out)
{
    switch (mpack_node_type(n)) {
    case mpack_type_int:
        *out = (double)mpack_node_i64(n);
        return true;
    case mpack_type_uint:
        *out = (double)mpack_node_u64(n);
        return true;
    case mpack_type_double:
        *out = mpack_node_double(n);
        return true;
    case mpack_type_float:
        *out = (double)mpack_node_float(n);
        return true;
    default:
        return false;
    }
}

static inline bool msg_bool(mpack_node_t n, bool *out)
{
    switch (mpack_node_type(n)) {
    case mpack_type_bool:
        *out = mpack_node_bool(n);
        return true;
    case mpack_type_int:
        *out = mpack_node_i64(n) != 0;
        return true;
    case mpack_type_uint:
        *out = mpack_node_u64(n) != 0;
        return true;
    default:
        return false;
    }
}

/* A string's bytes, not NUL-terminated. */
static inline bool msg_str(mpack_node_t n, const char **s, size_t *len)
{
    if (mpack_node_type(n) != mpack_type_str) {
        return false;
    }
    *len = mpack_node_strlen(n);
    *s = *len ? mpack_node_data(n) : "";
    return true;
}

static inline bool msg_str_eq(mpack_node_t n, const char *want)
{
    const char *s;
    size_t len;
    return msg_str(n, &s, &len) && len == strlen(want) && memcmp(s, want, len) == 0;
}

/* The value of key in a map, or a nil node's absence: returns false when
   the map has no such string key. */
static inline bool msg_map_get(mpack_node_t map, const char *key, mpack_node_t *out)
{
    if (!msg_is_map(map)) {
        return false;
    }
    size_t n = mpack_node_map_count(map);
    for (size_t i = 0; i < n; ++i) {
        if (msg_str_eq(mpack_node_map_key_at(map, i), key)) {
            *out = mpack_node_map_value_at(map, i);
            return true;
        }
    }
    return false;
}

#endif
