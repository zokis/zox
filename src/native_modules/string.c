#include "nm_internal.h"

static ZoxVal str_upper(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)argc;
  NM_CHECK(argc > 0 && zox_is_string(args[0]), "upper() expects a string argument");
  char *src = zox_as_string(args[0])->value;
  size_t len = strlen(src);
  char *dst = zox_alloc_buf(ZOX_BUF_STRING, len + 1, "str_upper");
  for (size_t i = 0; i < len; i++) dst[i] = (char)toupper((unsigned char)src[i]);
  dst[len] = '\0';
  ZoxVal r = ZOX_OBJ(MK_STRING(dst));
  zox_free_buf(ZOX_BUF_STRING, dst);
  return r;
}

static ZoxVal str_lower(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)argc;
  NM_CHECK(argc > 0 && zox_is_string(args[0]), "lower() expects a string argument");
  char *src = zox_as_string(args[0])->value;
  size_t len = strlen(src);
  char *dst = zox_alloc_buf(ZOX_BUF_STRING, len + 1, "str_lower");
  for (size_t i = 0; i < len; i++) dst[i] = (char)tolower((unsigned char)src[i]);
  dst[len] = '\0';
  ZoxVal r = ZOX_OBJ(MK_STRING(dst));
  zox_free_buf(ZOX_BUF_STRING, dst);
  return r;
}

static ZoxVal str_trim(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)argc;
  NM_CHECK(argc > 0 && zox_is_string(args[0]), "trim() expects a string argument");
  char *s = zox_as_string(args[0])->value;
  while (isspace((unsigned char)*s)) s++;
  size_t len = strlen(s);
  while (len > 0 && isspace((unsigned char)s[len - 1])) len--;
  char *dst = zox_alloc_buf(ZOX_BUF_STRING, len + 1, "str_trim");
  memcpy(dst, s, len);
  dst[len] = '\0';
  ZoxVal r = ZOX_OBJ(MK_STRING(dst));
  zox_free_buf(ZOX_BUF_STRING, dst);
  return r;
}

static ZoxVal str_starts_with(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)argc;
  NM_CHECK(argc > 0 && zox_is_string(args[0]), "startsWith() expects a string argument");
  NM_CHECK(argc > 1 && zox_is_string(args[1]), "startsWith() expects a string argument");
  char *s   = zox_as_string(args[0])->value;
  char *pre = zox_as_string(args[1])->value;
  return MK_BOOL(strncmp(s, pre, strlen(pre)) == 0 ? 1 : 0);
}

static ZoxVal str_ends_with(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)argc;
  NM_CHECK(argc > 0 && zox_is_string(args[0]), "endsWith() expects a string argument");
  NM_CHECK(argc > 1 && zox_is_string(args[1]), "endsWith() expects a string argument");
  char *s   = zox_as_string(args[0])->value;
  char *suf = zox_as_string(args[1])->value;
  size_t sl = strlen(s), pl = strlen(suf);
  if (pl > sl) return MK_BOOL(0);
  return MK_BOOL(strcmp(s + sl - pl, suf) == 0 ? 1 : 0);
}

static ZoxVal str_replace(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)argc;
  NM_CHECK(argc > 0 && zox_is_string(args[0]), "replace() expects a string argument");
  NM_CHECK(argc > 1 && zox_is_string(args[1]), "replace() expects a string argument");
  NM_CHECK(argc > 2 && zox_is_string(args[2]), "replace() expects a string argument");
  char *src  = zox_as_string(args[0])->value;
  char *from = zox_as_string(args[1])->value;
  char *to   = zox_as_string(args[2])->value;
  size_t from_len = strlen(from);
  size_t to_len   = strlen(to);
  if (from_len == 0) return ZOX_OBJ(MK_STRING(src));

  /* count matches -> exact allocation */
  size_t count = 0;
  char *p = src;
  while ((p = strstr(p, from)) != NULL) { count++; p += from_len; }

  size_t src_len = strlen(src);
  size_t new_len = src_len + count * (to_len - from_len) + 1;
  char *dst = zox_alloc_buf(ZOX_BUF_STRING, new_len, "str_replace");
  char *w = dst;
  p = src;
  char *found;
  while ((found = strstr(p, from)) != NULL) {
    size_t chunk = found - p;
    memcpy(w, p, chunk); w += chunk;
    memcpy(w, to, to_len); w += to_len;
    p = found + from_len;
  }
  strcpy(w, p);
  ZoxVal r = ZOX_OBJ(MK_STRING(dst));
  zox_free_buf(ZOX_BUF_STRING, dst);
  return r;
}

static ZoxVal str_split(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)argc;
  NM_CHECK(argc > 0 && zox_is_string(args[0]), "split() expects a string argument");
  NM_CHECK(argc > 1 && zox_is_string(args[1]), "split() expects a string argument");
  char *src = zox_as_string(args[0])->value;
  char *delim = zox_as_string(args[1])->value;
  size_t delim_len = strlen(delim);
  ListVal *list = MK_LIST(4);

  if (delim_len == 0) {
    /* empty delimiter -> split into chars */
    for (size_t i = 0; src[i]; i++) {
      char buf[2] = {src[i], '\0'};
      ZoxVal item = ZOX_OBJ(MK_STRING(buf));
      list_append_val(list, item);
      release(item);
    }
    return ZOX_OBJ(list);
  }

  char *p = src;
  char *found;
  while ((found = strstr(p, delim)) != NULL) {
    size_t chunk = found - p;
    char *buf = zox_alloc_buf(ZOX_BUF_STRING, chunk + 1, "str_split chunk");
    memcpy(buf, p, chunk);
    buf[chunk] = '\0';
    ZoxVal item = ZOX_OBJ(MK_STRING(buf));
    zox_free_buf(ZOX_BUF_STRING, buf);
    list_append_val(list, item);
    release(item);
    p = found + delim_len;
  }
  ZoxVal last = ZOX_OBJ(MK_STRING(p));
  list_append_val(list, last);
  release(last);
  return ZOX_OBJ(list);
}

static ZoxVal str_join(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)argc;
  NM_CHECK(argc > 1 && zox_is_list(args[0]), "join() expects a list as first argument");
  NM_CHECK(argc > 1 && zox_is_string(args[1]), "join() expects a string argument");
  ListVal *list   = zox_as_list(args[0]);
  char    *delim  = zox_as_string(args[1])->value;
  size_t   dlen   = strlen(delim);

  size_t total = 1;
  for (size_t i = 0; i < list->size; i++) {
    if (!zox_is_string(list->items[i])) error("join() list must contain only strings");
    total += strlen(zox_as_string(list->items[i])->value);
    if (i + 1 < list->size) total += dlen;
  }
  char *dst = zox_alloc_buf(ZOX_BUF_STRING, total, "str_join");
  char *w = dst;
  for (size_t i = 0; i < list->size; i++) {
    char *s = zox_as_string(list->items[i])->value;
    size_t slen = strlen(s);
    memcpy(w, s, slen);
    w += slen;
    if (i + 1 < list->size) {
      memcpy(w, delim, dlen);
      w += dlen;
    }
  }
  *w = '\0';
  ZoxVal r = ZOX_OBJ(MK_STRING(dst));
  zox_free_buf(ZOX_BUF_STRING, dst);
  return r;
}

static ZoxVal str_to_number(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)argc;
  NM_CHECK(argc > 0 && zox_is_string(args[0]), "toNumber() expects a string argument");
  char *end;
  char *s = zox_as_string(args[0])->value;
  double val = strtod(s, &end);
  if (end == s) return MK_NIL();
  return MK_NUMBER(val);
}

static ZoxVal str_to_string(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)argc;
  ZoxVal val = args[0];
  char buf[64];
  switch (zox_type(val)) {
  case STRING_T:
    retain(val);
    return val;
  case NUMBER_T: {
    double n = zox_as_num(val);
    if (n >= 0 && n <= 255 && n == (int)n) {
      snprintf(buf, sizeof(buf), "%d", (int)n);
    } else {
      snprintf(buf, sizeof(buf), "%g", n);
    }
    return ZOX_OBJ(MK_STRING(buf));
  }
  case BOOLEAN_T:
    return ZOX_OBJ(MK_STRING(zox_as_bool(val) ? "true" : "false"));
  case NIL_T:
    return ZOX_OBJ(MK_STRING("nil"));
  default:
    error("toString() cannot convert this type");
    return MK_NIL();
  }
}

void init_string_module(Environment *env) {
  char *s1[] = {"s"};
  char *s2[] = {"s", "b"};
  char *s3[] = {"s", "from", "to"};

  declare_owned(env, "upper",      MK_NATIVE_FN(s1, 1, str_upper));
  declare_owned(env, "lower",      MK_NATIVE_FN(s1, 1, str_lower));
  declare_owned(env, "trim",       MK_NATIVE_FN(s1, 1, str_trim));
  declare_owned(env, "startsWith", MK_NATIVE_FN(s2, 2, str_starts_with));
  declare_owned(env, "endsWith",   MK_NATIVE_FN(s2, 2, str_ends_with));
  declare_owned(env, "replace",    MK_NATIVE_FN(s3, 3, str_replace));
  declare_owned(env, "split",      MK_NATIVE_FN(s2, 2, str_split));
  declare_owned(env, "join",       MK_NATIVE_FN(s2, 2, str_join));
  declare_owned(env, "toNumber",   MK_NATIVE_FN(s1, 1, str_to_number));
  declare_owned(env, "toString",   MK_NATIVE_FN(s1, 1, str_to_string));
}
