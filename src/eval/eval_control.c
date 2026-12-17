/* Control flow: if, while, for. */
#include "eval_internal.h"

static short int eval_boolean_condition(Expr *condition, Environment *env,
                                        const char *error_message) {
  ZoxVal condition_val = evaluate(&(condition->stmt), env);
  if (!zox_is_bool(condition_val)) error(error_message);
  short int result = (short int)zox_as_bool(condition_val);
  release(condition_val);
  return result;
}

static ZoxVal eval_stmt_block(Stmt **body, size_t body_count, Environment *env) {
  ZoxVal last_evaluated = MK_NIL();

  for (size_t i = 0; i < body_count; i++) {
    ZoxVal tmp = evaluate(body[i], env);
    if (i < body_count - 1) {
      release(tmp);
    } else {
      ZoxVal old = last_evaluated;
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

ZoxVal eval_while_expr(WhileExpr *while_expr, Environment *env) {
  Environment *while_env = create_environment(env, "while_env");
  Environment *loop_env = NULL;
  ZoxVal lastEvaluated = MK_NIL();

  while (eval_boolean_condition(while_expr->condition, while_env,
                                "Condition of '#' must be a boolean.\n")) {
    if (!loop_env) {
      loop_env = create_environment(while_env, "while_env_loop");
    }
    /* Drop the previous iteration's value first: holding it would make a
       list the body appends to look shared and force a copy every pass. */
    release(lastEvaluated);
    lastEvaluated = eval_stmt_block(while_expr->body, while_expr->body_count, loop_env);
    if (loop_env->ref_count == 1) {
      reset_environment(loop_env);
    } else {
      free_environment(loop_env);
      loop_env = NULL;
    }
    if (handle_loop_control_flow()) break;
  }
  if (loop_env) free_environment(loop_env);
  free_environment(while_env);
  return lastEvaluated;
}

ZoxVal eval_if_expr(IfExpr *if_expr, Environment *env) {
  Environment *if_env = create_environment(env, "if_env");
  short int cond = eval_boolean_condition(if_expr->condition, if_env,
                                          "Condition of '?' must be a boolean.\n");

  if (cond) {
    ZoxVal lastEvaluated = eval_stmt_block(if_expr->body, if_expr->body_count, if_env);
    free_environment(if_env);
    return lastEvaluated;
  }
  free_environment(if_env);

  if (if_expr->else_if != NULL) {
    return evaluate((Stmt *)if_expr->else_if, env);
  }
  if (if_expr->else_body != NULL) {
    Environment *else_env = create_environment(env, "else_env");
    ZoxVal lastEvaluated = eval_stmt_block(if_expr->else_body,
                                           if_expr->else_body_count, else_env);
    free_environment(else_env);
    return lastEvaluated;
  }
  return MK_NIL();
}

ZoxVal eval_for_expr(ForExpr *for_expr, Environment *env) {
  Environment *for_env = create_environment(env, "for_env");
  Environment *loop_env = NULL;
  ZoxVal lastEvaluated = MK_NIL();

  ZoxVal init_val = evaluate((Stmt *)for_expr->initialization, for_env);
  release(init_val);

  while (1) {
    short int cond = eval_boolean_condition(for_expr->condition, for_env,
                                            "Condition of '@' must be a boolean.\n");
    if (!cond) break;

    if (!loop_env) {
      loop_env = create_environment(for_env, "for_env_loop");
    }
    release(lastEvaluated); /* see eval_while_expr */
    lastEvaluated = eval_stmt_block(for_expr->body, for_expr->body_count, loop_env);

    /* Reset before increment/next condition so loop-body locals don't outlive
       the iteration (e.g., process handles or shared containers). */
    if (loop_env->ref_count == 1) {
      reset_environment(loop_env);
    } else {
      free_environment(loop_env);
      loop_env = NULL;
    }

    if (handle_loop_control_flow()) break;

    ZoxVal inc_val = evaluate((Stmt *)for_expr->increment, for_env);
    release(inc_val);
  }
  if (loop_env) free_environment(loop_env);
  free_environment(for_env);
  return lastEvaluated;
}

#include "../zox_alloc.h"

ZoxVal eval_scoped_block(ScopedBlockExpr *block_expr, Environment *env) {
  Environment *block_env = create_environment(env, "block_env");
  ZoxVal lastEvaluated = eval_stmt_block(block_expr->body, block_expr->body_count,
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

ZoxVal eval_match_expr(MatchExpr *match_expr, Environment *env) {
  ZoxVal target_val = evaluate(&(match_expr->target->stmt), env);
  ZoxVal result = MK_NIL();

  for (size_t i = 0; i < match_expr->case_count; i++) {
    MatchCase *c = match_expr->cases[i];
    int matched = 0;

    if (c->condition == NULL) {
      matched = 1; /* Wildcard '_' */
    } else {
      ZoxVal cond_val = evaluate(&(c->condition->stmt), env);
      /* If target is a value, compare for equality.
         If condition is a boolean, check if it's true. */
      if (zox_is_bool(cond_val)) {
        matched = zox_as_bool(cond_val);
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

ZoxVal eval_member_expr(MemberExpr *member_expr, Environment *env) {
  ZoxVal object = evaluate(&(member_expr->object->stmt), env);
  if (!zox_is_struct(object)) {
    fprintf(stderr, "DEBUG: Member access '%s' on non-struct type: %s\n",
            member_expr->member, type_to_string(zox_type(object)));
    release(object);
    error("Accessing member of non-struct value.");
  }

  StructVal *sv = zox_as_struct(object);
  for (size_t i = 0; i < sv->type_def->field_count; i++) {
    if (strcmp(sv->type_def->fields[i], member_expr->member) == 0) {
      ZoxVal val = sv->values[i];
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
  return MK_NIL();
}
