#ifndef EVALUATOR_H
#define EVALUATOR_H

#include "ast.h"
#include "env.h"
#include "values.h"

ZoxVal eval_program(Program *program, Environment *env);
ZoxVal eval_numeric_binary_expr(double lhs, double rhs, const char *operator);
ZoxVal eval_binary_expr(BinaryExpr *binop, Environment *env);
ZoxVal evaluate(Stmt *astNode, Environment *env);
ZoxVal eval_list_literal(ListLiteral *list_lit, Environment *env);
void   dict_set_val(DictVal *dict, const char *key, ZoxVal value);
void   list_append_val(ListVal *list, ZoxVal item);
ZoxVal zox_call_function(FunctionVal *func, Environment *env, ZoxVal *args, size_t arg_count);

#endif  /* EVALUATOR_H */
