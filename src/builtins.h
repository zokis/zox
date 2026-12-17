#ifndef BUILTINS_H
#define BUILTINS_H

#include "env.h"
#include "values.h"
#include <stddef.h>

void register_builtins(Environment *env);

ZoxVal builtin_keys(Environment *env, ZoxVal *args, size_t arg_count);
ZoxVal builtin_has_key(Environment *env, ZoxVal *args, size_t arg_count);
ZoxVal builtin_get(Environment *env, ZoxVal *args, size_t arg_count);
ZoxVal builtin_len(Environment *env, ZoxVal *args, size_t arg_count);
ZoxVal builtin_println_value(Environment *env, ZoxVal *args, size_t arg_count);
ZoxVal builtin_values(Environment *env, ZoxVal *args, size_t arg_count);
ZoxVal builtin_print_value(Environment *env, ZoxVal *args, size_t arg_count);
ZoxVal builtin_sum(Environment *env, ZoxVal *args, size_t arg_count);
ZoxVal builtin_typeof(Environment *env, ZoxVal *args, size_t arg_count);
ZoxVal builtin_ok(Environment *env, ZoxVal *args, size_t arg_count);
ZoxVal builtin_err(Environment *env, ZoxVal *args, size_t arg_count);

#endif // BUILTINS_H
