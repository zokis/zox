#include "nm_internal.h"


#define MATH_FUNC_1ARG(name, func)                                             \
  static ZoxVal math_##name(Environment *env, ZoxVal *args,                    \
                            size_t arg_count) {                                \
    (void)env;                                                                 \
    if (arg_count != 1 || !zox_is_num(args[0])) {                              \
      error(#name "() expects one number argument");                           \
      return MK_NIL();                                                         \
    }                                                                          \
    double value = zox_as_num(args[0]);                                        \
    return MK_NUMBER(func(value));                                             \
  }

#define MATH_FUNC_2ARG(name, func)                                             \
  static ZoxVal math_##name(Environment *env, ZoxVal *args,                    \
                            size_t arg_count) {                                \
    (void)env;                                                                 \
    if (arg_count != 2 || !zox_is_num(args[0]) || !zox_is_num(args[1])) {      \
      error(#name "() expects two number arguments");                          \
      return MK_NIL();                                                         \
    }                                                                          \
    double value1 = zox_as_num(args[0]);                                       \
    double value2 = zox_as_num(args[1]);                                       \
    return MK_NUMBER(func(value1, value2));                                    \
  }

MATH_FUNC_1ARG(abs, fabs)
MATH_FUNC_1ARG(sqrt, sqrt)
MATH_FUNC_1ARG(sin, sin)
MATH_FUNC_1ARG(cos, cos)
MATH_FUNC_1ARG(tan, tan)
MATH_FUNC_1ARG(log, log)
MATH_FUNC_1ARG(floor, floor)
MATH_FUNC_1ARG(ceil, ceil)
MATH_FUNC_1ARG(round, round)
MATH_FUNC_2ARG(min, fmin)
MATH_FUNC_2ARG(max, fmax)
MATH_FUNC_2ARG(pow, pow)

typedef struct {
  const char *name;
  ZoxVal (*func)(Environment *, ZoxVal *, size_t);
  size_t arg_count;
} MathFunction;

static int compare_doubles(const void *a, const void *b) {
  double d1 = *(const double *)a;
  double d2 = *(const double *)b;
  return (d1 > d2) - (d1 < d2);
}

static ZoxVal math_list_min_max(int is_min, const char *op, Environment *env,
                                ZoxVal *args, size_t arg_count) {
  (void)env;
  if (arg_count != 1 || !zox_is_list(args[0])) {
    char error_message[100];
    snprintf(error_message, sizeof(error_message),
             "%s() expects one list argument.\n", op);
    error(error_message);
    return MK_NIL();
  }

  ListVal *list = zox_as_list(args[0]);
  if (list == NULL || list->size == 0) {
    return MK_NIL();
  }

  size_t list_size = list->size;
  ZoxVal *items = list->items;
  double extreme = 0.0;
  int found = 0;

  for (size_t i = 0; i < list_size; i++) {
    ZoxVal item = items[i];
    if (!zox_is_num(item)) continue;

    double value = zox_as_num(item);
    if (!found || (is_min ? value < extreme : value > extreme)) {
      extreme = value;
      found = 1;
    }
  }

  return found ? MK_NUMBER(extreme) : MK_NIL();
}

static ZoxVal math_list_min(Environment *env, ZoxVal *args, size_t arg_count) {
  return math_list_min_max(1, "min", env, args, arg_count);
}

static ZoxVal math_list_max(Environment *env, ZoxVal *args, size_t arg_count) {
  return math_list_min_max(0, "max", env, args, arg_count);
}

static ZoxVal math_median(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env;
  if (arg_count != 1 || !zox_is_list(args[0])) {
    error("median() expects one list argument");
  }

  ListVal *list = zox_as_list(args[0]);
  if (list == NULL || list->size == 0) {
    return MK_NUMBER(0);
  }

  size_t list_size = list->size;
  double *num_items = (double *)zox_alloc_buf(
      ZOX_BUF_TEMP, list_size * sizeof(double), "math_median");
  size_t count = 0;

  for (size_t i = 0; i < list_size; i++) {
    if (zox_is_num(list->items[i])) {
      num_items[count++] = zox_as_num(list->items[i]);
    }
  }

  if (count == 0) {
    zox_free_buf(ZOX_BUF_TEMP, num_items);
    return MK_NUMBER(0);
  }

  qsort(num_items, count, sizeof(double), compare_doubles);

  double median;
  if (count % 2 == 1) {
    median = num_items[count / 2];
  } else {
    median = (num_items[(count / 2) - 1] + num_items[count / 2]) / 2.0;
  }

  zox_free_buf(ZOX_BUF_TEMP, num_items);

  return MK_NUMBER(median);
}

static ZoxVal math_variance(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env;
  if (arg_count != 1 || !zox_is_list(args[0])) {
    error("variance() expects one list argument");
  }

  ListVal *list = zox_as_list(args[0]);
  if (list == NULL || list->size == 0) {
    return MK_NUMBER(0);
  }

  size_t list_size = list->size;
  ZoxVal *items = list->items;
  double mean = 0.0;
  double squared_diff_sum = 0.0;
  size_t count = 0;

  for (size_t i = 0; i < list_size; i++) {
    ZoxVal item = items[i];
    if (zox_is_num(item)) {
      double value = zox_as_num(item);
      count++;
      double delta = value - mean;
      mean += delta / count;
      squared_diff_sum += delta * (value - mean);
    }
  }

  if (count == 0) return MK_NUMBER(0);

  return MK_NUMBER(squared_diff_sum / count);
}

static ZoxVal math_standard_deviation(Environment *env, ZoxVal *args,
                                      size_t arg_count) {
  ZoxVal variance_result = math_variance(env, args, arg_count);
  if (!zox_is_num(variance_result)) {
    release(variance_result);
    return MK_NUMBER(0);
  }

  double variance = zox_as_num(variance_result);
  release(variance_result);
  return MK_NUMBER(sqrt(variance));
}

static ZoxVal math_correlation(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env;
  if (arg_count != 2 || !zox_is_list(args[0]) || !zox_is_list(args[1])) {
    error("correlation() expects two list arguments");
  }

  ListVal *x = zox_as_list(args[0]);
  ListVal *y = zox_as_list(args[1]);
  size_t n = (x->size < y->size) ? x->size : y->size;

  if (n == 0) return MK_NUMBER(0);

  double mean_x = 0.0, mean_y = 0.0;
  double sum_sq_x = 0.0, sum_sq_y = 0.0, sum_xy = 0.0;
  size_t count = 0;
  ZoxVal *x_items = x->items;
  ZoxVal *y_items = y->items;

  for (size_t i = 0; i < n; i++) {
    if (zox_is_num(x_items[i]) && zox_is_num(y_items[i])) {
      double value_x = zox_as_num(x_items[i]);
      double value_y = zox_as_num(y_items[i]);

      count++;
      double delta_x = value_x - mean_x;
      double delta_y = value_y - mean_y;
      mean_x += delta_x / count;
      mean_y += delta_y / count;
      sum_sq_x += delta_x * (value_x - mean_x);
      sum_sq_y += delta_y * (value_y - mean_y);
      sum_xy += delta_x * (value_y - mean_y);
    }
  }

  if (count == 0 || sum_sq_x == 0.0 || sum_sq_y == 0.0) return MK_NUMBER(0);

  return MK_NUMBER(sum_xy / sqrt(sum_sq_x * sum_sq_y));
}

static ZoxVal math_gcd(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env;
  if (arg_count != 2 || !zox_is_num(args[0]) || !zox_is_num(args[1])) {
    error("gcd() expects two number arguments");
    return MK_NIL();
  }

  long long a = (long long)llabs((long long)zox_as_num(args[0]));
  long long b = (long long)llabs((long long)zox_as_num(args[1]));

  while (b != 0) {
    long long t = b;
    b = a % b;
    a = t;
  }

  return MK_NUMBER((double)a);
}

static ZoxVal math_average(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env;
  if (arg_count != 1 || !zox_is_list(args[0])) {
    error("average() expects one list argument");
  }
  ListVal *list = zox_as_list(args[0]);
  if (list == NULL || list->size == 0) {
    return MK_NUMBER(0);
  }

  size_t list_size = list->size;
  ZoxVal *items = list->items;
  double soma = 0.0;
  size_t count = 0;

  for (size_t i = 0; i < list_size; i++) {
    ZoxVal item = items[i];
    if (zox_is_num(item)) {
      soma += zox_as_num(item);
      count++;
    }
  }
  return (count > 0) ? MK_NUMBER(soma / count) : MK_NUMBER(0);
}

static MathFunction math_functions[] = {
    {"abs", math_abs, 1},     {"sqrt", math_sqrt, 1}, {"sin", math_sin, 1},
    {"cos", math_cos, 1},     {"tan", math_tan, 1},   {"log", math_log, 1},
    {"floor", math_floor, 1}, {"ceil", math_ceil, 1}, {"round", math_round, 1},
    {"min", math_min, 2},     {"max", math_max, 2},   {"pow", math_pow, 2},
    {NULL, NULL, 0}};

void init_math_module(Environment *env) {
  char *single_param[] = {"x"};
  char *double_param[] = {"x", "y"};

  for (MathFunction *func = math_functions; func->name != NULL; func++) {
    char **params = (func->arg_count == 1) ? single_param : double_param;
    declare_owned(env, func->name, MK_NATIVE_FN(params, func->arg_count, func->func));
  }
  declare_owned(env, "average", MK_NATIVE_FN(single_param, 1, math_average));
  declare_owned(env, "median", MK_NATIVE_FN(single_param, 1, math_median));
  declare_owned(env, "variance", MK_NATIVE_FN(single_param, 1, math_variance));
  declare_owned(env, "standardDeviation", MK_NATIVE_FN(single_param, 1, math_standard_deviation));
  declare_owned(env, "correlation", MK_NATIVE_FN(double_param, 2, math_correlation));
  declare_owned(env, "gcd", MK_NATIVE_FN(double_param, 2, math_gcd));
  declare_owned(env, "lmin", MK_NATIVE_FN(single_param, 1, math_list_min));
  declare_owned(env, "lmax", MK_NATIVE_FN(single_param, 1, math_list_max));
}
