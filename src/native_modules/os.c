#include "nm_internal.h"

#include <time.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

static ZoxVal os_sleep(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)argc;
  if (!zox_is_num(args[0])) error("sleep() expects one number (ms)");
  long ms = (long)zox_as_num(args[0]);
#ifdef _WIN32
  Sleep(ms);
#else
  usleep(ms * 1000);
#endif
  return MK_NIL();
}

static ZoxVal os_exit(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)argc;
  if (!zox_is_num(args[0])) error("exit() expects one number");
  exit((int)zox_as_num(args[0]));
  return MK_NIL();
}

static ZoxVal os_env(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)argc;
  if (!zox_is_string(args[0])) error("env() expects one string");
  char *val = getenv(zox_as_string(args[0])->value);
  if (!val) return MK_NIL();
  return ZOX_OBJ(MK_STRING(val));
}

static ZoxVal os_args(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)args; (void)argc;
  ListVal *list = MK_LIST(zox_argc > 0 ? zox_argc : 1);
  for (int i = 0; i < zox_argc; i++) {
    ZoxVal item = ZOX_OBJ(MK_STRING(zox_argv[i]));
    list_append_val(list, item);
    release(item);
  }
  return ZOX_OBJ(list);
}

static ZoxVal os_exec(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)argc;
  if (!zox_is_string(args[0])) error("exec() expects one string");
  char *cmd = zox_as_string(args[0])->value;
  FILE *fp = popen(cmd, "r");
  if (!fp) return MK_NIL();

  char *buf = NULL;
  size_t total = 0;
  size_t cap = 0;
  char tmp[4096];
  while (fgets(tmp, sizeof(tmp), fp)) {
    size_t chunk = strlen(tmp);
    if (total + chunk + 1 > cap) {
      cap = cap ? cap * 2 : 8192;
      if (total + chunk + 1 > cap) cap = total + chunk + 1;
      buf = zox_realloc_buf(ZOX_BUF_IO, buf, cap, "os_exec buf");
    }
    memcpy(buf + total, tmp, chunk);
    total += chunk;
  }
  pclose(fp);
  if (!buf) return ZOX_OBJ(MK_STRING(""));
  buf[total] = '\0';
  if (total > 0 && buf[total - 1] == '\n') buf[total - 1] = '\0';
  ZoxVal r = ZOX_OBJ(MK_STRING(buf));
  zox_free_buf(ZOX_BUF_IO, buf);
  return r;
}

void init_os_module(Environment *env) {
  char *no_params[] = {};
  char *single_param[] = {"a"};

  declare_owned(env, "sleep", MK_NATIVE_FN(single_param, 1, os_sleep));
  declare_owned(env, "exit",  MK_NATIVE_FN(single_param, 1, os_exit));
  declare_owned(env, "env",   MK_NATIVE_FN(single_param, 1, os_env));
  declare_owned(env, "args",  MK_NATIVE_FN(no_params,    0, os_args));
  declare_owned(env, "exec",  MK_NATIVE_FN(single_param, 1, os_exec));
}
