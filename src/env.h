#ifndef ENVIRONMENT_H
#define ENVIRONMENT_H

#include <stddef.h>
#include <stdbool.h>
#include "values.h"

typedef struct {
  char *key;
  ZoxVal value;
  char inline_key[16];
} HashEntry;

struct Environment {
  Environment *parent;
  HashEntry *entries;
  size_t capacity;
  size_t size;
  const char *scope_name; /* borrowed: must be a string literal */
  int ref_count;
  void *owned_program; /* imported module AST owned by env */
  void **so_handles;   /* dlopen handles owned by env */
  size_t so_handle_count;
  size_t registry_index;
  int is_toplevel;    /* global or module scope: lives for the whole run */
  int frozen;         /* closure capture: read-only snapshot of outer locals */
  ZoxObj *weak_self;  /* capture entry pointing back at its own function (not retained) */
};

Environment *create_environment(Environment *parent, const char *scope_name);
void reset_environment(Environment *env);
void retain_env(Environment *env);
void release_env(Environment *env);
void break_env_cycles(Environment *env);

/* Returns the env a function defined in def_env must keep (ref +1):
   def_env itself when it is a toplevel scope, otherwise a frozen snapshot
   of every local visible from def_env, parented to the toplevel scope. */
Environment *capture_environment(Environment *def_env);
/* Makes `name` resolve to `self` inside a frozen capture without retaining it. */
void capture_set_self(Environment *capture, const char *name, ZoxObj *self);

void free_environment(Environment *env);

void declare_var(Environment *env, const char *varname, ZoxVal value);
void declare_owned(Environment *env, const char *varname, ZoxVal value);
void assign_var(Environment *env, const char *varname, ZoxVal value);
ZoxVal lookup_var(Environment *env, const char *varname);
/* Slot of a variable that is about to be mutated in place. A captured
   variable is first copied into the calling frame, so the capture stays intact. */
ZoxVal *lookup_slot_mut(Environment *env, const char *varname);
Environment *resolve(Environment *env, const char *varname);

extern Environment *builtins_env;
Environment *get_builtins_env(void);

#endif
