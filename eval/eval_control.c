/* Control flow: if, while, for. */
#include "eval_internal.h"

static short int eval_boolean_condition(Expr *condition, Environment *env,
                                        const char *error_message) {
  RuntimeVal *condition_val = evaluate(&(condition->stmt), env);
  if (condition_val->type != BOOLEAN_T) error(error_message);
  short int result = ((BooleanVal *)condition_val)->value;
  release(condition_val);
  return result;
}

static RuntimeVal *eval_stmt_block(Stmt **body, size_t body_count, Environment *env) {
  RuntimeVal *last_evaluated = (RuntimeVal *)MK_NIL();

  for (size_t i = 0; i < body_count; i++) {
    RuntimeVal *tmp = evaluate(body[i], env);
    if (i < body_count - 1) {
      release(tmp);
    } else {
      RuntimeVal *old = last_evaluated;
      last_evaluated = tmp;
      release(old);
    }
    if (cf_signal == CF_BREAK || cf_signal == CF_CONTINUE || cf_signal == CF_RETURN) {
      break;
    }
  }

  return last_evaluated;
}

static short int handle_loop_control_flow(void) {
  if (cf_signal == CF_BREAK) {
    cf_signal = CF_NONE;
    return 1;
  }
  if (cf_signal == CF_CONTINUE) {
    cf_signal = CF_NONE;
    return 0;
  }
  return cf_signal == CF_RETURN;
}

RuntimeVal *eval_while_expr(WhileExpr *while_expr, Environment *env) {
  Environment *while_env = create_environment(env, "while_env");
  RuntimeVal *lastEvaluated = (RuntimeVal *)MK_NIL();

  while (eval_boolean_condition(while_expr->condition, while_env,
                                "Condition of '#' must be a boolean.\n")) {
    Environment *while_env_loop = create_environment(while_env, "while_env_loop");
    /* Drop the previous iteration's value first: holding it would make a
       list the body appends to look shared and force a copy every pass. */
    release(lastEvaluated);
    lastEvaluated = eval_stmt_block(while_expr->body, while_expr->body_count, while_env_loop);
    free_environment(while_env_loop);
    if (handle_loop_control_flow()) break;
  }
  free_environment(while_env);
  return lastEvaluated;
}

RuntimeVal *eval_if_expr(IfExpr *if_expr, Environment *env) {
  Environment *if_env = create_environment(env, "if_env");
  short int cond = eval_boolean_condition(if_expr->condition, if_env,
                                          "Condition of '?' must be a boolean.\n");

  if (cond) {
    RuntimeVal *lastEvaluated = eval_stmt_block(if_expr->body, if_expr->body_count, if_env);
    free_environment(if_env);
    return lastEvaluated;
  }
  free_environment(if_env);

  if (if_expr->else_if != NULL) {
    return evaluate((Stmt *)if_expr->else_if, env);
  }
  if (if_expr->else_body != NULL) {
    Environment *else_env = create_environment(env, "else_env");
    RuntimeVal *lastEvaluated = eval_stmt_block(if_expr->else_body,
                                                if_expr->else_body_count, else_env);
    free_environment(else_env);
    return lastEvaluated;
  }
  return (RuntimeVal *)MK_NIL();
}

RuntimeVal *eval_for_expr(ForExpr *for_expr, Environment *env) {
  Environment *for_env = create_environment(env, "for_env");
  RuntimeVal *lastEvaluated = (RuntimeVal *)MK_NIL();

  RuntimeVal *init_val = evaluate((Stmt *)for_expr->initialization, for_env);
  release(init_val);

  while (1) {
    short int cond = eval_boolean_condition(for_expr->condition, for_env,
                                            "Condition of '@' must be a boolean.\n");
    if (!cond) break;

    Environment *for_env_loop = create_environment(for_env, "for_env_loop");
    release(lastEvaluated); /* see eval_while_expr */
    lastEvaluated = eval_stmt_block(for_expr->body, for_expr->body_count, for_env_loop);
    free_environment(for_env_loop);

    if (handle_loop_control_flow()) break;

    RuntimeVal *inc_val = evaluate((Stmt *)for_expr->increment, for_env);
    release(inc_val);
  }
  free_environment(for_env);
  return lastEvaluated;
}

#include "../zox_alloc.h"

RuntimeVal *eval_scoped_block(ScopedBlockExpr *block_expr, Environment *env) {
  Environment *block_env = create_environment(env, "block_env");
  RuntimeVal *lastEvaluated = eval_stmt_block(block_expr->body, block_expr->body_count,
                                              block_env);

  /* The block catches `_>>`: its value becomes the value of the block. */
  if (cf_signal == CF_RETURN) {
    release(lastEvaluated);
    lastEvaluated = cf_take_return_val();
    cf_signal = CF_NONE;
  }

  free_environment(block_env);
  return lastEvaluated;
}

RuntimeVal *eval_match_expr(MatchExpr *match_expr, Environment *env) {
  RuntimeVal *target_val = evaluate(&(match_expr->target->stmt), env);
  RuntimeVal *result = (RuntimeVal *)MK_NIL();

  for (size_t i = 0; i < match_expr->case_count; i++) {
    MatchCase *c = match_expr->cases[i];
    int matched = 0;

    if (c->condition == NULL) {
      matched = 1; /* Wildcard '_' */
    } else {
      RuntimeVal *cond_val = evaluate(&(c->condition->stmt), env);
      /* If target is a value, compare for equality. 
         If condition is a boolean, check if it's true. */
      if (cond_val->type == BOOLEAN_T) {
        matched = ((BooleanVal *)cond_val)->value;
      } else {
        matched = compare_runtimeval(target_val, cond_val);
      }
      release(cond_val);
    }

    if (matched) {
      result = evaluate(&(c->branch->stmt), env);
      break; /* Short-circuit: first match wins */
    }
  }

  release(target_val);
  return result;
}

RuntimeVal *eval_member_expr(MemberExpr *member_expr, Environment *env) {
  RuntimeVal *object = evaluate(&(member_expr->object->stmt), env);
  if (object->type != STRUCT_T) {
    fprintf(stderr, "DEBUG: Member access '%s' on non-struct type: %s\n",
            member_expr->member, type_to_string(object->type));
    release(object);
    error("Accessing member of non-struct value.");
  }
  
  StructVal *sv = (StructVal *)object;
  for (size_t i = 0; i < sv->type_def->field_count; i++) {
    if (strcmp(sv->type_def->fields[i], member_expr->member) == 0) {
      RuntimeVal *val = sv->values[i];
      retain(val);
      release(object);
      return val;
    }
  }
  
  char error_msg[100];
  snprintf(error_msg, sizeof(error_msg), "Struct 'type<%s>' has no field '%s'.", 
           sv->type_def->name, member_expr->member);
  release(object);
  error(error_msg);
  return (RuntimeVal *)MK_NIL();
}
