#ifndef _WIN32
#include <dlfcn.h>
#endif
#include "ast.h"
#include "env.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "hash.h"
#include "values.h"
#include "zox_alloc.h"

#define INITIAL_CAPACITY 16
#define LOAD_FACTOR_THRESHOLD 0.75

static Environment *alloc_environment(void) {
  return (Environment *)zox_alloc_obj(ZOX_ALLOC_ENV, sizeof(Environment), "Environment");
}

Environment *builtins_env = NULL;

Environment *get_builtins_env(void) {
  return builtins_env;
}

static Environment **all_envs = NULL;
static size_t all_envs_count = 0;
static size_t all_envs_cap = 0;

static void detach_val_env(ZoxVal val);
static int find_entry_index(Environment *env, const char *varname, size_t *index_out);

static void release_env_entry(Environment *env, ZoxVal val) {
  if (!zox_is_obj(val) || zox_as_obj(val) != env->weak_self) release(val);
}

static void free_entry_key(HashEntry *entry) {
  if (entry->key && entry->key != entry->inline_key) {
    zox_free_buf(ZOX_BUF_STRING, entry->key);
  }
  entry->key = NULL;
}

static void set_entry_key(HashEntry *entry, const char *varname) {
  size_t len = strlen(varname);
  if (len < sizeof(entry->inline_key)) {
    memcpy(entry->inline_key, varname, len + 1);
    entry->key = entry->inline_key;
  } else {
    entry->key = zox_strdup_buf(ZOX_BUF_STRING, varname);
  }
}

static void clear_env_entries(Environment *env) {
  if (env->size == 0) return;
  size_t remaining = env->size;
  for (size_t i = 0; i < env->capacity; i++) {
    if (env->entries[i].key != NULL) {
      free_entry_key(&env->entries[i]);
      release_env_entry(env, env->entries[i].value);
      env->entries[i].value = ZOX_EMPTY;
      if (--remaining == 0) break;
    }
  }
  env->size = 0;
}

static void cleanup_full_env(Environment *env) {
  if (env->entries) {
    clear_env_entries(env);
    zox_free_buf(ZOX_BUF_ENV_ENTRIES, env->entries);
    env->entries = NULL;
  }

  if (env->owned_program) {
    free_program((Program *)env->owned_program);
    env->owned_program = NULL;
  }
  env->scope_name = NULL;
#ifndef _WIN32
  for (size_t i = 0; i < env->so_handle_count; i++) {
    dlclose(env->so_handles[i]);
  }
  if (env->so_handles) {
    zox_free_buf(ZOX_BUF_MISC, env->so_handles);
    env->so_handles = NULL;
  }
  env->so_handle_count = 0;
#endif
}

static void register_env(Environment *env) {
  if (all_envs_count >= all_envs_cap) {
    all_envs_cap = all_envs_cap ? all_envs_cap * 2 : 64;
    all_envs = (Environment **)zox_realloc_buf(
        ZOX_BUF_MISC, all_envs, all_envs_cap * sizeof(Environment *), "env registry");
  }
  env->registry_index = all_envs_count;
  all_envs[all_envs_count++] = env;
}

static void unregister_env(Environment *env) {
  size_t idx = env->registry_index;
  if (idx < all_envs_count && all_envs[idx] == env) {
    Environment *last = all_envs[all_envs_count - 1];
    all_envs[idx] = last;
    last->registry_index = idx;
    all_envs_count--;
  }
}

static void env_pool_cleanup(void *ptr) {
  Environment *env = (Environment *)ptr;
  if (env->entries) {
    zox_free_buf(ZOX_BUF_ENV_ENTRIES, env->entries);
    env->entries = NULL;
  }
}

Environment *create_environment(Environment *parent, const char *scope_name) {
  static int cleanup_registered = 0;
  if (!cleanup_registered) {
    zox_alloc_set_cleanup_fn(ZOX_ALLOC_ENV, env_pool_cleanup);
    cleanup_registered = 1;
  }

  Environment *env = alloc_environment();
  env->parent      = parent;

  if (!env->entries) {
    env->capacity = INITIAL_CAPACITY;
    env->size     = 0;
    env->entries  = (HashEntry *)zox_calloc_buf(
        ZOX_BUF_ENV_ENTRIES, env->capacity, sizeof(HashEntry), "env entries");
  }
  /* Pooled envs always return with size == 0 and every entry key == NULL. */

  env->scope_name      = scope_name;
  env->ref_count       = 1;
  env->owned_program   = NULL;
  env->so_handles      = NULL;
  env->so_handle_count = 0;
  env->registry_index  = 0;
  env->is_toplevel     = 0;
  env->frozen          = 0;
  env->weak_self       = NULL;

  if (parent) retain_env(parent);
  register_env(env);
  return env;
}

/* Clears all bindings in an unshared loop Environment so it can be reused
   for the next iteration without returning it to the pool. */
void reset_environment(Environment *env) {
  clear_env_entries(env);
  env->weak_self = NULL;
  if (env->owned_program) {
    free_program((Program *)env->owned_program);
    env->owned_program = NULL;
  }
#ifndef _WIN32
  for (size_t i = 0; i < env->so_handle_count; i++) {
    dlclose(env->so_handles[i]);
  }
  if (env->so_handles) {
    zox_free_buf(ZOX_BUF_MISC, env->so_handles);
    env->so_handles = NULL;
  }
  env->so_handle_count = 0;
#endif
}

void retain_env(Environment *env) {
  if (env) env->ref_count++;
}

static void destroy_environment(Environment *env) {
  /* Step 1: Unregister BEFORE any cleanup or pooling. */
  unregister_env(env);

  clear_env_entries(env);

  if (env->owned_program) {
    free_program((Program *)env->owned_program);
    env->owned_program = NULL;
  }
  env->scope_name = NULL;
#ifndef _WIN32
  for (size_t i = 0; i < env->so_handle_count; i++) {
    dlclose(env->so_handles[i]);
  }
  if (env->so_handles) {
    zox_free_buf(ZOX_BUF_MISC, env->so_handles);
    env->so_handles = NULL;
  }
  env->so_handle_count = 0;
#endif

  Environment *parent = env->parent;
  zox_free_obj(ZOX_ALLOC_ENV, env);
  if (parent) release_env(parent);
}

void release_env(Environment *env) {
  if (!env) return;
  env->ref_count--;
  if (env->ref_count <= 0) destroy_environment(env);
}

static void break_env_internal(Environment *env) {
  if (!env) return;
  for (size_t i = 0; i < env->capacity; i++) {
    if (env->entries[i].key == NULL) continue;
    detach_val_env(env->entries[i].value);
  }
}

static void detach_val_env(ZoxVal val) {
  if (!zox_is_obj(val)) return;
  ZoxObj *obj = zox_as_obj(val);
  if (obj->type == FUNCTION_T) {
    ((FunctionVal *)obj)->env = NULL;
  } else if (obj->type == LIST_T) {
    ListVal *lv = (ListVal *)obj;
    for (size_t i = 0; i < lv->size; i++) {
      detach_val_env(lv->items[i]);
    }
  } else if (obj->type == DICT_T) {
    DictVal *dv = (DictVal *)obj;
    for (size_t i = 0; i < dv->capacity; i++) {
      if (dv->entries[i].key != NULL) {
        detach_val_env(dv->entries[i].value);
      }
    }
  } else if (obj->type == STRUCT_T) {
    StructVal *sv = (StructVal *)obj;
    for (size_t i = 0; i < sv->type_def->field_count; i++) {
      detach_val_env(sv->values[i]);
    }
  }
}

static int find_entry_index(Environment *env, const char *varname, size_t *index_out) {
  size_t mask = env->capacity - 1;
  size_t index = hash_fnv1a(varname) & mask;

  while (env->entries[index].key != NULL) {
    if (strcmp(env->entries[index].key, varname) == 0) {
      *index_out = index;
      return 1;
    }
    index = (index + 1) & mask;
  }

  *index_out = index;
  return 0;
}

void break_env_cycles(Environment *env) {
  (void)env;
  if (all_envs_count == 0) return;

  for (size_t i = 0; i < all_envs_count; i++) {
    break_env_internal(all_envs[i]);
  }

  while (all_envs_count > 0) {
    Environment *e = all_envs[all_envs_count - 1];
    cleanup_full_env(e);
    all_envs_count--; 
    zox_free_obj(ZOX_ALLOC_ENV, e);
  }

  if (all_envs) {
    zox_free_buf(ZOX_BUF_MISC, all_envs);
    all_envs = NULL;
    all_envs_cap = 0;
  }
}

void free_environment(Environment *env) {
  release_env(env);
}

static void resize_hash_table(Environment *env) {
  size_t old_capacity = env->capacity;
  size_t new_capacity = old_capacity * 2;
  size_t mask = new_capacity - 1;
  HashEntry *new_entries = (HashEntry *)zox_calloc_buf(
      ZOX_BUF_ENV_ENTRIES, new_capacity, sizeof(HashEntry), "resize_hash_table");

  for (size_t i = 0; i < old_capacity; i++) {
    if (env->entries[i].key != NULL) {
      size_t index = hash_fnv1a(env->entries[i].key) & mask;
      while (new_entries[index].key != NULL)
        index = (index + 1) & mask;
      new_entries[index] = env->entries[i];
      if (env->entries[i].key == env->entries[i].inline_key) {
        new_entries[index].key = new_entries[index].inline_key;
      }
    }
  }

  zox_free_buf(ZOX_BUF_ENV_ENTRIES, env->entries);
  env->entries  = new_entries;
  env->capacity = new_capacity;
}

void declare_var(Environment *env, const char *varname, ZoxVal value) {
  size_t index;

  if (env->size * 4 >= env->capacity * 3)
    resize_hash_table(env);

  if (find_entry_index(env, varname, &index)) {
    char error_message[100];
    snprintf(error_message, sizeof(error_message),
             "Cannot declare variable %s. It is already defined.\n", varname);
    error(error_message);
  }

  set_entry_key(&env->entries[index], varname);
  env->entries[index].value = value;
  retain(value);
  env->size++;
}

void declare_owned(Environment *env, const char *varname, ZoxVal value) {
  declare_var(env, varname, value);
  release(value);
}

void assign_var(Environment *env, const char *varname, ZoxVal value) {
  Environment *current = env;
  size_t index;

  Environment *prev = NULL;

  while (current != NULL) {
    if (find_entry_index(current, varname, &index)) {
      if (current->frozen) {
        /* Captured by copy: the assignment only lives in this call's frame. */
        if (!prev) error("Cannot assign into a closure capture.");
        declare_var(prev, varname, value);
        return;
      }
      if (zox_same(current->entries[index].value, value)) return;
      release(current->entries[index].value);
      current->entries[index].value = value;
      retain(value);
      return;
    }
    prev = current;
    current = current->parent;
  }

  char error_message[100];
  snprintf(error_message, sizeof(error_message),
           "Cannot assign variable '%s' as it does not exist.", varname);
  error(error_message);
}

ZoxVal lookup_var(Environment *env, const char *varname) {
  Environment *current = env;
  size_t index;

  while (current != NULL) {
    if (find_entry_index(current, varname, &index)) {
      return current->entries[index].value;
    }
    current = current->parent;
  }

  char error_message[100];
  snprintf(error_message, sizeof(error_message),
           "Value not found for variable %s\n", varname);
  error(error_message);
  return ZOX_EMPTY;
}

Environment *resolve(Environment *env, const char *varname) {
  Environment *current = env;
  size_t index;

  while (current != NULL) {
    if (find_entry_index(current, varname, &index)) {
      return current;
    }
    current = current->parent;
  }
  char error_message[100];
  snprintf(error_message, sizeof(error_message),
           "Cannot resolve variable '%s' as it does not exist.", varname);
  error(error_message);
  return NULL;
}

ZoxVal *lookup_slot_mut(Environment *env, const char *varname) {
  Environment *current = env;
  Environment *prev = NULL;
  size_t index;

  while (current != NULL) {
    if (find_entry_index(current, varname, &index)) {
      if (!current->frozen) return &current->entries[index].value;
      if (!prev) error("Cannot mutate a closure capture.");
      declare_var(prev, varname, current->entries[index].value);
      find_entry_index(prev, varname, &index);
      return &prev->entries[index].value;
    }
    prev = current;
    current = current->parent;
  }

  char error_message[100];
  snprintf(error_message, sizeof(error_message),
           "Value not found for variable %s\n", varname);
  error(error_message);
  return NULL;
}

Environment *capture_environment(Environment *def_env) {
  if (def_env->is_toplevel) {
    retain_env(def_env);
    return def_env;
  }

  Environment *top = def_env;
  while (top->parent != NULL && !top->is_toplevel) top = top->parent;

  Environment *capture = create_environment(top, "capture");
  size_t index;
  /* Innermost scope first, so shadowing is preserved. */
  for (Environment *e = def_env; e != top; e = e->parent) {
    for (size_t i = 0; i < e->capacity; i++) {
      if (e->entries[i].key == NULL) continue;
      if (find_entry_index(capture, e->entries[i].key, &index)) continue;
      declare_var(capture, e->entries[i].key, e->entries[i].value);
    }
  }
  capture->frozen = 1;
  return capture;
}

void capture_set_self(Environment *capture, const char *name, ZoxObj *self) {
  size_t index;
  if (!capture || !capture->frozen || capture->weak_self) return;
  ZoxVal self_val = ZOX_OBJ(self);
  if (find_entry_index(capture, name, &index)) {
    release(capture->entries[index].value);
    capture->entries[index].value = self_val;
  } else {
    /* declare_var retains; drop that ref so the capture does not own its function. */
    declare_var(capture, name, self_val);
    self->ref_count--;
  }
  capture->weak_self = self;
}
