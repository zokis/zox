#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>

#include "../global.h"
#include "../zox_alloc.h"
#include "../lexer.h"
#include "../parser.h"
#include "internal.h"

void cg_line(Codegen *cg, const char *fmt, ...) {
  va_list args;
  for (int i = 0; i < cg->indent; i++) fputs("  ", cg->out);
  va_start(args, fmt);
  vfprintf(cg->out, fmt, args);
  va_end(args);
  fputc('\n', cg->out);
}

/* Source names are string literals in the generated binary. */
void cg_location(Codegen *cg, Stmt *node) {
  if (!node || !node->line) return;
  char *name = cg_string(cg->mods[cg->unit].program->source_name);
  cg_line(cg, "error_cursor = (ErrorCursor){%d, %d, %s};", node->line, node->column, name);
  free(name);
}

void cg_open(Codegen *cg) {
  cg_line(cg, "{");
  cg->indent++;
}

void cg_close(Codegen *cg) {
  cg->indent--;
  cg_line(cg, "}");
}

int cg_id(Codegen *cg) {
  return cg->next_id++;
}

void cg_write_string(FILE *f, const char *value) {
  if (!value) {
    fputs("NULL", f);
    return;
  }
  fputc('"', f);
  for (const unsigned char *p = (const unsigned char *)value; *p; p++) {
    switch (*p) {
      case '"':  fputs("\\\"", f); break;
      case '\\': fputs("\\\\", f); break;
      case '\n': fputs("\\n", f); break;
      case '\t': fputs("\\t", f); break;
      case '\r': fputs("\\r", f); break;
      case '?':  fputs("\\?", f); break; /* no trigraphs */
      default:
        /* Three octal digits: an escape that cannot swallow what follows. */
        if (*p < 0x20 || *p >= 0x7f) fprintf(f, "\\%03o", (unsigned)*p);
        else fputc(*p, f);
    }
  }
  fputc('"', f);
}

char *cg_string(const char *value) {
  char  *buf = NULL;
  size_t len = 0;
  FILE  *f = open_memstream(&buf, &len);
  cg_write_string(f, value);
  fclose(f);
  return buf;
}

void cg_write_number(FILE *f, double value) {
  if (isnan(value)) {
    fputs("(0.0 / 0.0)", f);
  } else if (isinf(value)) {
    fputs(value > 0 ? "(1.0 / 0.0)" : "(-1.0 / 0.0)", f);
  } else {
    char buf[64];
    snprintf(buf, sizeof(buf), "%.17g", value);
    fputs(buf, f);
    if (!strpbrk(buf, ".eE")) fputs(".0", f);
  }
}

int cg_is_lvalue(Expr *expr) {
  switch (expr->stmt.kind) {
    case IdentifierAst: return 1;
    case ListIndexAst: {
      ListIndex *li = (ListIndex *)expr;
      return !li->is_slice && cg_is_lvalue(li->list);
    }
    case DictKeyAst:    return cg_is_lvalue(((DictKey *)expr)->dict);
    case MemberExprAst: return cg_is_lvalue(((MemberExpr *)expr)->object);
    default:            return 0;
  }
}

/* ---- Scopes ---------------------------------------------------------------- */

static Scope *new_scope(Codegen *cg, int is_env, int env_id, int declares) {
  Scope *sc = calloc(1, sizeof(Scope));
  sc->parent   = cg->scope;
  sc->is_env   = is_env;
  sc->env_id   = env_id;
  sc->declares = declares;
  cg->scope    = sc;
  return sc;
}

int cg_cur_env(Codegen *cg) {
  for (Scope *sc = cg->scope; sc; sc = sc->parent) {
    if (sc->is_env) return sc->env_id;
  }
  return -1;
}

/* A scope for the code that follows. A real Environment is created for it only
   when is_env; otherwise its variables are C locals and this emits nothing. */
Scope *cg_push_scope(Codegen *cg, int is_env, const char *scope_name) {
  if (!is_env) return new_scope(cg, 0, -1, 1);

  int parent = cg_cur_env(cg);
  int env = cg_id(cg);
  cg_line(cg, "Environment *e%d = create_environment(e%d, \"%s\");", env, parent, scope_name);
  return new_scope(cg, 1, env, 1);
}

/* The environment a function was defined in; read-only, never declared into. */
Scope *cg_push_closure_scope(Codegen *cg, int env_id) {
  return new_scope(cg, 1, env_id, 0);
}

void cg_pop_scope(Codegen *cg) {
  cg->scope = cg->scope->parent;
}

/* Ends a scope: frees its Environment, or releases the first nvars of its C
   locals (and clears them: the scope may run again in a loop). */
void cg_scope_cleanup(Codegen *cg, Scope *sc, int nvars) {
  if (sc->is_env) {
    cg_line(cg, "free_environment(e%d);", sc->env_id);
    return;
  }
  for (int i = 0; i < nvars; i++) {
    if (sc->vars[i].is_param) cg_line(cg, "zrt_release(v%d);", sc->vars[i].id);
    else cg_line(cg, "zrt_release_opt(v%d); v%d = ZOX_EMPTY;", sc->vars[i].id, sc->vars[i].id);
  }
}

/* Declares name in the current static scope. NULL when it is already there. */
Var *cg_declare_static(Codegen *cg, const char *name, int is_param) {
  Scope *sc = cg->scope;
  for (int i = 0; i < sc->nvars; i++) {
    if (!strcmp(sc->vars[i].name, name)) return NULL;
  }
  if (sc->nvars == sc->cap) {
    sc->cap  = sc->cap ? sc->cap * 2 : 4;
    sc->vars = realloc(sc->vars, sc->cap * sizeof(Var));
  }
  Var *v = &sc->vars[sc->nvars++];
  v->name     = strdup(name);
  v->id       = cg_id(cg);
  v->is_param = is_param;
  if (!is_param) fprintf(cg->hoist, "  ZoxVal v%d = ZOX_EMPTY;\n", v->id);
  return v;
}

/* Where a name lives at this point of the program. */
Res cg_resolve(Codegen *cg, const char *name) {
  Res r = {RES_ENV, -1};
  for (Scope *sc = cg->scope; sc; sc = sc->parent) {
    if (sc->is_env) {
      r.id = sc->env_id;
      return r;
    }
    for (int i = sc->nvars - 1; i >= 0; i--) {
      if (!strcmp(sc->vars[i].name, name)) {
        r.kind = RES_LOCAL;
        r.id   = sc->vars[i].id;
        return r;
      }
    }
  }
  return r;
}

/* ---- Imported .zo modules ---------------------------------------------------
   An import that resolves, at compile time, to a .zo file is compiled into the
   program as one more unit. Resolution follows the interpreter's search order
   and is relative to the directory zoxc runs in. Anything else (built-in
   modules, .so files, names not found now) is left to the run-time import. */

static const char *module_search_paths[] = {".", "lib", "/usr/local/lib/zox", NULL};

static int path_exists(const char *path) {
  struct stat st;
  return stat(path, &st) == 0;
}

static char *find_module_file(const char *name) {
  char path[1024];

  if (name[0] == '.' || name[0] == '/') {
    return path_exists(name) ? strdup(name) : NULL;
  }
  char rel[1024];
  snprintf(rel, sizeof(rel), "%s", name);
  for (char *c = rel; *c; c++) {
    if (*c == '.') *c = '/';
  }
  const char *exts[] = {".zo", ".so", ".dll", NULL};
  for (int i = 0; module_search_paths[i]; i++) {
    for (int j = 0; exts[j]; j++) {
      snprintf(path, sizeof(path), "%s/%s%s", module_search_paths[i], rel, exts[j]);
      if (path_exists(path)) return strdup(path);
    }
  }
  return NULL;
}

static Program *parse_module(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long len = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *source = malloc((size_t)len + 1);
  if (fread(source, 1, (size_t)len, f) != (size_t)len) {
    fclose(f);
    free(source);
    return NULL;
  }
  source[len] = '\0';
  fclose(f);

  ErrorCursor caller = error_cursor;
  error_cursor.file = path;
  size_t   token_count;
  Token   *tokens  = tokenize(source, &token_count);
  Parser  *parser  = create_parser(tokens, token_count);
  Program *program = produce_ast(parser, source);
  free(source);
  free_tokens(tokens, (int)token_count);
  zox_free_buf(ZOX_BUF_MISC, parser);
  error_cursor = caller;
  return program;
}

/* Index of the unit compiled for module_name, or -1 to import it at run time.
   A module imported from several places is compiled once. */
int cg_module_index(Codegen *cg, const char *module_name) {
  char *path = find_module_file(module_name);
  if (!path) return -1;
  size_t len = strlen(path);
  if (len < 3 || strcmp(path + len - 3, ".zo") != 0) {
    free(path);
    return -1;
  }
  char *key = realpath(path, NULL);
  if (!key) { free(path); return -1; }

  for (size_t i = 1; i < cg->nmods; i++) {
    if (!strcmp(cg->mods[i].path, key)) {
      free(key);
      free(path);
      return (int)i;
    }
  }
  Program *program = parse_module(path);
  free(path);
  if (!program) {
    free(key);
    return -1;
  }
  if (cg->nmods == cg->mods_cap) {
    cg->mods_cap = cg->mods_cap ? cg->mods_cap * 2 : 8;
    cg->mods = realloc(cg->mods, cg->mods_cap * sizeof(ModUnit));
  }
  int index = (int)cg->nmods++;
  cg->mods[index].path = key;
  cg->mods[index].program = program;
  fprintf(cg->decls, "static void zmod_%d(Environment *module_env);\n", index);
  return index;
}

/* ---- Units ------------------------------------------------------------------
   The program is unit 0 (zox_main); every compiled module is a function
   zmod_<N> that runs its statements in the module's own Environment. */

static void gen_unit(Codegen *cg, Program *program, int unit) {
  char  *body_buf = NULL, *hoist_buf = NULL;
  size_t body_len = 0, hoist_len = 0;

  cg->out   = open_memstream(&body_buf, &body_len);
  cg->hoist = open_memstream(&hoist_buf, &hoist_len);
  cg->unit  = unit;
  cg->node  = NULL;
  cg->nnames = 0;
  cg->scope  = NULL;
  cg->in_fn  = 0;
  cg->self_fn = -1;
  cg->ret_label = -1;
  cg->ret_var   = -1;
  cg->ret_scope = NULL;
  cg->ret_used  = 0;
  cg->ret_ok    = 0;
  an_collect_names(cg, program);

  /* Emit forward prototypes for every direct-callable top-level function and
     static slots for top-level type definitions in unit 0. */
  for (size_t i = 0; i < cg->nnames; i++) {
    NameInfo *ni = &cg->names[i];
    if (ni->is_top_fn) {
      ni->fn_id = cg_id(cg);
      fprintf(cg->decls, "static ZoxVal zd_%d(Environment *e", ni->fn_id);
      for (size_t p = 0; p < ni->param_count; p++) fputs(", ZoxVal", cg->decls);
      fputs(");\n", cg->decls);
    } else if (ni->is_top_type) {
      ni->type_id = cg_id(cg);
      fprintf(cg->decls, "static TypeVal *zty_%d = NULL;\n", ni->type_id);
    }
  }

  /* The program body is the global (or module) scope: always a real Environment. */
  int env = cg_id(cg);
  new_scope(cg, 1, env, 1);
  cg->indent = 1;
  snprintf(cg->top_code, sizeof(cg->top_code), "e%d", env);
  cg->top_lazy = 0;

  for (size_t i = 0; i < program->body_count; i++) {
    Stmt *stmt = program->body[i];
    cg->top_index = (int)i;
    cg_open(cg);
    if (stmt->kind == FuncDefAst) {
      cg_location(cg, stmt);
      gen_func_def(cg, (FuncDef *)stmt, 1, 0);
    } else if (stmt->kind == TypeDeclarationAst) {
      cg_location(cg, stmt);
      gen_type_declaration(cg, (TypeDeclaration *)stmt, 1, 0);
    } else {
      gen_expr(cg, (Expr *)stmt, 0);
    }
    cg_close(cg);
  }
  fclose(cg->out);
  fclose(cg->hoist);

  if (unit == 0) fprintf(cg->funcs, "void zox_main(Environment *e%d) {\n", env);
  else           fprintf(cg->funcs, "static void zmod_%d(Environment *e%d) {\n", unit, env);
  fputs("  ErrorCursor zcaller = error_cursor;\n", cg->funcs);
  fwrite(hoist_buf, 1, hoist_len, cg->funcs);
  fwrite(body_buf, 1, body_len, cg->funcs);
  fputs("  error_cursor = zcaller;\n}\n\n", cg->funcs);
  free(body_buf);
  free(hoist_buf);
}

int codegen_program(Program *program, const char *source_name, FILE *output) {
  Codegen cg = {0};
  char  *decls_buf = NULL, *funcs_buf = NULL;
  size_t decls_len = 0, funcs_len = 0;

  cg.decls = open_memstream(&decls_buf, &decls_len);
  cg.funcs = open_memstream(&funcs_buf, &funcs_len);
  if (!cg.decls || !cg.funcs) return 0;

  /* Unit 0 has no module path. */
  cg.mods = calloc(8, sizeof(ModUnit));
  cg.mods_cap = 8;
  cg.nmods = 1;
  cg.mods[0].path = strdup("");
  cg.mods[0].program = program;

  gen_unit(&cg, program, 0);
  for (size_t i = 1; i < cg.nmods; i++) gen_unit(&cg, cg.mods[i].program, (int)i);

  fclose(cg.decls);
  fclose(cg.funcs);

  fputs("/* Generated by zoxc from ", output);
  for (const char *p = source_name; *p; p++) fputc(*p == '*' ? '_' : *p, output);
  fputs(". Do not edit. */\n", output);
  fputs("#include \"zox_rt.h\"\n\n", output);
  fwrite(decls_buf, 1, decls_len, output);
  fputc('\n', output);
  fwrite(funcs_buf, 1, funcs_len, output);

  free(decls_buf);
  free(funcs_buf);
  return !ferror(output);
}
