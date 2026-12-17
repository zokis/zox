#ifndef ZOX_CODEGEN_INTERNAL_H
#define ZOX_CODEGEN_INTERNAL_H

#include "../codegen.h"

/* The generated C is the evaluator unrolled (see zox_rt.h). Conventions:
     tN  ZoxVal         value of an expression, owned by the generated code
     vN  ZoxVal         a variable that lives in a C local
     eN  Environment *  a scope that is a real Environment
     sN  ZoxVal *       a place being written
   gen_expr() emits the code for an expression and returns the number of the
   temporary holding its value, or -1 when the value is not wanted.

   Scopes. A scope is "static" (its variables are C locals) unless something in
   it needs the real Environment: a closure capturing its variables, an import,
   a type declaration, or a declaration that runs conditionally or repeatedly.
   A static scope never contains an Environment-backed one, so a lookup that
   falls through to the Environment always sees every enclosing variable. */

typedef struct {
  char *name;
  int   id;
  int   is_param;
} Var;

typedef struct Scope {
  struct Scope *parent;
  int   is_env;    /* variables live in Environment e<env_id> */
  int   env_id;
  int   declares;  /* false for the closure environment of a function */
  Var  *vars;
  int   nvars, cap;
} Scope;

typedef struct {
  char  *name;
  int    decls;          /* declarations of this name anywhere in the program */
  int    assigned;       /* `name = ...` anywhere in the program */
  int    is_top_fn;      /* defined by a function statement of the program body */
  int    is_top_type;    /* defined by a top-level type statement in unit 0 */
  int    needs_def_flag; /* guarded forward call emitted; track definition at run time */
  int    fn_id;
  int    type_id;        /* zty_<type_id> static slot for top-level type */
  size_t param_count;
  size_t field_count;
  int    def_index;      /* statement of the program body that defines it */
} NameInfo;

typedef struct ModUnit {
  char    *path;
  Program *program;
} ModUnit;

typedef struct {
  FILE *out;    /* body of the function being emitted */
  FILE *hoist;  /* C locals of the function being emitted */
  FILE *decls;  /* prototypes and static data, ahead of every function */
  FILE *funcs;  /* finished function definitions */
  int   indent;
  Stmt *node; /* current expression for runtime diagnostics */
  Scope *scope;
  int   next_id;
  NameInfo *names;
  size_t    nnames, names_cap;
  int   top_index; /* statement of the program body being generated */
  /* C expression for the global or module Environment of the code being
     emitted. Inside a nested function it is found at run time, and only when a
     direct call needs it (top_lazy; top_used says one did). */
  char  top_code[40];
  int   top_lazy, top_used;
  struct ModUnit *mods; /* unit 0 is the program; the rest are imported .zo modules */
  size_t nmods, mods_cap;
  int   unit;
  int   in_fn;     /* nesting depth of functions being generated (0 = top level) */
  int   self_fn;   /* index in names of the global function being generated */
  /* Direct return target for the innermost function or scoped block. */
  int    ret_label; /* label id for zret_<ret_label>, or -1 when none */
  int    ret_var;   /* t<ret_var> receiving the returned value */
  Scope *ret_scope; /* scope cleaned up at zret_<ret_label> (not before goto) */
  int    ret_used;  /* nonzero if any goto zret_<ret_label> was emitted */
  int    ret_ok;    /* nonzero only in statement positions with no live outer temps */
} Codegen;

typedef enum {
  BLOCK_PLAIN, /* if/else, loop body, scoped block */
  BLOCK_FUNC   /* function body: a pending return ends it and becomes its value */
} BlockKind;

typedef enum { RES_LOCAL, RES_ENV } ResKind;
typedef struct {
  ResKind kind;
  int     id; /* variable number, or the number of the Environment to look in */
} Res;

/* analysis.c */
typedef enum {
  CH_SAME,   /* runs once, in the parent's scope */
  CH_SCOPED, /* runs once, in a scope of its own */
  CH_REPEAT, /* runs repeatedly, in a scope of its own (loop condition/increment) */
  CH_COND,   /* runs conditionally, in the parent's scope (match case) */
  CH_FUNC    /* body of a function: a boundary for control flow */
} ChildKind;
typedef void (*ChildFn)(Stmt *child, ChildKind kind, void *data);
void an_each_child(Stmt *n, ChildFn fn, void *data);
int  an_needs_env(Stmt *n, int unsafe);
int  an_needs_env_list(Stmt **list, size_t count);
int  an_writes_outer(FuncDef *node);
int  an_has_signal(Stmt *n);
int  an_is_pure(Stmt *n);
int  an_stmt_cannot_call(Stmt *n);
void an_collect_names(Codegen *cg, Program *program);
NameInfo *an_find_name(Codegen *cg, const char *name);

/* core.c */
void  cg_line(Codegen *cg, const char *fmt, ...);
void  cg_location(Codegen *cg, Stmt *node);
void  cg_open(Codegen *cg);  /* "{" and indent */
void  cg_close(Codegen *cg); /* dedent and "}" */
int   cg_id(Codegen *cg);
void  cg_write_string(FILE *f, const char *value); /* C string literal, or NULL */
char *cg_string(const char *value);               /* same, malloc'd */
void  cg_write_number(FILE *f, double value);
int   cg_is_lvalue(Expr *expr);
Scope *cg_push_scope(Codegen *cg, int is_env, const char *scope_name);
Scope *cg_push_closure_scope(Codegen *cg, int env_id);
void  cg_pop_scope(Codegen *cg);
void  cg_scope_cleanup(Codegen *cg, Scope *s, int nvars);
int   cg_cur_env(Codegen *cg);
Var  *cg_declare_static(Codegen *cg, const char *name, int is_param);
Res   cg_resolve(Codegen *cg, const char *name);
int   cg_module_index(Codegen *cg, const char *module_name);

/* stmt.c */
void gen_block(Codegen *cg, Stmt **body, size_t body_count, int result, BlockKind kind);
int  gen_if(Codegen *cg, IfExpr *node, int want, int ret_ok);
int  gen_while(Codegen *cg, WhileExpr *node, int want, int ret_ok);
int  gen_for(Codegen *cg, ForExpr *node, int want, int ret_ok);
int  gen_scoped_block(Codegen *cg, ScopedBlockExpr *node, int want);
int  gen_match(Codegen *cg, MatchExpr *node, int want);
int  gen_func_def(Codegen *cg, FuncDef *node, int top_level, int want);
int  gen_type_declaration(Codegen *cg, TypeDeclaration *node, int top_level, int want);
int  gen_import(Codegen *cg, ImportStmt *node, int want);

/* expr.c */
int gen_expr(Codegen *cg, Expr *expr, int want);
int gen_slot(Codegen *cg, Expr *expr);

/* An operand of an operation. owned: the generated code holds a reference it
   must release; otherwise the value is borrowed from a variable or is constant,
   and is only valid until something else can write to that variable. */
typedef struct {
  char code[64];
  int  owned;
} Opnd;
Opnd gen_opnd(Codegen *cg, Expr *e, int borrow_ok);
void opnd_drop(Codegen *cg, Opnd *o);

#endif
