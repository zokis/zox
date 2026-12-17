#ifndef EVAL_INTERNAL_H
#define EVAL_INTERNAL_H

/* Internal eval header. */

#include "../eval.h"
#include "../values.h"
#include "../env.h"
#include "../global.h"
#include "../hash.h"
#include "../native_modules.h"
#include "../parser.h"
#include "../zox_alloc.h"

#include <fcntl.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef _WIN32
#define PATH_SEPARATOR "\\"
#else
#define PATH_SEPARATOR "/"
#endif

/* ControlFlow defined in eval_core.c. */
typedef enum { CF_NONE = 0, CF_BREAK, CF_CONTINUE, CF_RETURN } ControlFlowKind;

extern ControlFlowKind cf_signal;
extern ZoxVal          cf_return_val;

void   cf_set_return(ZoxVal val);
ZoxVal cf_take_return_val(void);

/* eval_ops.c */
ZoxVal   eval_numeric_binary_expr(double lhs, double rhs, const char *operator);
ListVal *eval_list_binary_expr(ListVal *lhs, ListVal *rhs, const char *operator);
ZoxVal   eval_list_any_binary_expr(const char *operator, ListVal *lhs, ZoxVal rhs);
DictVal *eval_dict_binary_expr(DictVal *lhs, DictVal *rhs, const char *operator);
ZoxVal   eval_concat_into_owned(ZoxVal lhs, ZoxVal rhs);
ZoxVal   eval_string_repeat(StringVal *str, double num);
ZoxVal   eval_binary_expr_evaluated(ZoxVal lhs, ZoxVal rhs, const char *operator);
ZoxVal   eval_unary_expr(UnaryExpr *unary_expr, Environment *env);
char    *runtime_value_to_string(ZoxVal val);
Expr    *runtime_value_to_expr(ZoxVal val);

/* eval_control.c */
short int is_while_finished(WhileExpr *while_expr, Environment *env);
ZoxVal eval_while_expr(WhileExpr *while_expr, Environment *env);
ZoxVal eval_match_expr(MatchExpr *match_expr, Environment *env);
ZoxVal eval_member_expr(MemberExpr *member_expr, Environment *env);
ZoxVal eval_scoped_block(ScopedBlockExpr *block_expr, Environment *env);
ZoxVal eval_if_expr(IfExpr *if_expr, Environment *env);
ZoxVal eval_for_expr(ForExpr *for_expr, Environment *env);

/* eval_collections.c */
void        list_append_val(ListVal *list, ZoxVal item);
char       *dict_key_to_string(ZoxVal val);
const char *dict_key_borrow(ZoxVal val, char **owned_out);
ZoxVal      eval_list_literal(ListLiteral *list_lit, Environment *env);
void        resize_dict(DictVal *dict);
void        dict_set_val(DictVal *dict, const char *key, ZoxVal value);
ZoxVal      eval_dict_literal(DictLiteral *dict_lit, Environment *env);
ZoxVal      get_list_slice(ListVal *list, int start, int end);
ZoxVal      get_string_slice(StringVal *str, int start, int end);
ZoxVal      eval_list_index(ListIndex *list_index, Environment *env);
ZoxVal      eval_dict_key(DictKey *dict_key, Environment *env);
ZoxVal      value_shallow_copy(ZoxVal val);
void        slot_make_unique(ZoxVal *slot);

/* eval_funcs.c */
ZoxVal  eval_var_expr(VarDeclaration *var, Environment *env);
ZoxVal  eval_string_literal(StringLiteral *str_literal);
ZoxVal  eval_assign_var_expr(AssignVar *var, Environment *env);
ZoxVal  eval_assign_list_var_expr(AssignListVar *var, Environment *env);
ZoxVal  eval_assign_dict_var_expr(AssignDictVar *var, Environment *env);
ZoxVal  eval_assign_list_expr(AssignListExpr *node, Environment *env);
ZoxVal  eval_assign_dict_expr(AssignDictExpr *node, Environment *env);
ZoxVal  eval_assign_member_expr(AssignMemberExpr *node, Environment *env);
ZoxVal  eval_identifier_expr(Identifier *ident, Environment *env);
ZoxVal  eval_func_def(FuncDef *func_def, Environment *env);
ZoxVal  eval_type_declaration(TypeDeclaration *type_decl, Environment *env);
ZoxVal  eval_call_expr(CallExpr *call_expr, Environment *env);
int     is_lvalue_expr(Expr *expr);
ZoxVal *resolve_slot(Expr *expr, Environment *env);
ZoxVal  resolve_mut(Expr *expr, Environment *env);
ZoxVal *indexed_slot(ZoxVal container, int idx);
ZoxVal *member_slot(ZoxVal object, const char *member);
void    store_in_slot(ZoxVal *slot, ZoxVal value);
ZoxVal  zox_call_function_owned(FunctionVal *func, Environment *env,
                                ZoxVal *args, size_t arg_count);

/* eval_import.c */
char  *find_module_path(const char *module_name);
ZoxVal eval_import_stmt(ImportStmt *import_stmt, Environment *env);
ZoxVal eval_import_compiled(ImportStmt *import_stmt, Environment *env,
                            void (*body)(Environment *module_env));

#endif /* EVAL_INTERNAL_H */
