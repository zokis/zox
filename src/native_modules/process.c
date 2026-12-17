#include "nm_internal.h"

#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

typedef struct ProcessState {
  pid_t pid;
  int done;
  int status;
  FILE *out;
  FILE *err;
  DictVal *result;
  ProcessVal *value;
  struct ProcessState *previous;
  struct ProcessState *next;
} ProcessState;

static ProcessState *process_states;

static void process_error(const char *operation, int code) {
  char message[256];
  snprintf(message, sizeof(message), "process.%s: %s", operation, strerror(code));
  error(message);
}

/* Only reap our own child. Once reaped, its PID must never be signalled again. */
static int process_reap(ProcessState *state, int block) {
  if (state->done) return 0;
  pid_t pid;
  do {
    pid = waitpid(state->pid, &state->status, block ? 0 : WNOHANG);
  } while (pid < 0 && errno == EINTR);
  if (pid == state->pid) state->done = 1;
  if (pid < 0) {
    int code = errno;
    if (code == ECHILD) state->done = 1;
    return code;
  }
  return 0;
}

static void process_destroy(void *handle) {
  ProcessState *state = handle;
  /* Dropping a running handle cancels it. SIGKILL makes cleanup independent
     of whether the child handles or ignores SIGTERM. */
  int code = process_reap(state, 0);
  if (!code && !state->done) {
    kill(state->pid, SIGKILL);
    process_reap(state, 1);
  }
  if (state->out) fclose(state->out);
  if (state->err) fclose(state->err);
  if (state->result) release(ZOX_OBJ(state->result));
  /* Detach the Zox handle so a later free_zox_obj cannot destroy this twice. */
  if (state->value) {
    state->value->handle = NULL;
    state->value->destroy = NULL;
  }
  if (state->previous) state->previous->next = state->next;
  else process_states = state->next;
  if (state->next) state->next->previous = state->previous;
  zox_free_buf(ZOX_BUF_MISC, state);
}

/* Called by main/zox_rt before zox_alloc_cleanup() (results live in pooled
   memory), and by atexit for paths that bypass it (error(), os.exit()). */
void process_cleanup_all(void) {
  while (process_states) process_destroy(process_states);
}

/* Anonymous files let children write while Zox is busy, without a background
   reader or bounded pipes. Keep internal descriptors above stdio and CLOEXEC. */
static FILE *process_output_file(void) {
  FILE *file = tmpfile();
  if (!file) return NULL;
  int fd = fcntl(fileno(file), F_DUPFD_CLOEXEC, 3);
  int code = errno;
  fclose(file);
  if (fd < 0) { errno = code; return NULL; }
  file = fdopen(fd, "w+b");
  if (!file) {
    code = errno;
    close(fd);
    errno = code;
  }
  return file;
}

static ProcessState *process_arg(ZoxVal *args, size_t argc,
                                 const char *operation) {
  if (argc != 1 || !zox_is_process(args[0])) {
    char message[128];
    snprintf(message, sizeof(message), "process.%s() expects one process handle", operation);
    error(message);
    return NULL;
  }
  return zox_as_process(args[0])->handle;
}

static ZoxVal process_spawn(Environment *env, ZoxVal *args, size_t argc) {
  (void)env;
  if (argc != 1 || !zox_is_list(args[0]) || zox_as_list(args[0])->size == 0) {
    error("process.spawn() expects a non-empty list of strings");
    return MK_NIL();
  }
  ListVal *list = zox_as_list(args[0]);
  for (size_t i = 0; i < list->size; i++) {
    if (!zox_is_string(list->items[i])) {
      error("process.spawn() expects a non-empty list of strings");
      return MK_NIL();
    }
  }
  if (zox_as_string(list->items[0])->len == 0) {
    error("process.spawn() requires a non-empty executable name");
    return MK_NIL();
  }
  static int cleanup_registered;
  if (!cleanup_registered) {
    if (atexit(process_cleanup_all) != 0) {
      error("process.spawn(): cannot register process cleanup");
      return MK_NIL();
    }
    cleanup_registered = 1;
  }

  FILE *out = process_output_file();
  if (!out) { process_error("spawn", errno); return MK_NIL(); }
  FILE *err = process_output_file();
  if (!err) {
    int code = errno;
    fclose(out);
    process_error("spawn", code);
    return MK_NIL();
  }
  char **argv = zox_calloc_buf(ZOX_BUF_TEMP, list->size + 1, sizeof(char *), "process argv");
  for (size_t i = 0; i < list->size; i++) argv[i] = zox_as_string(list->items[i])->value;

  posix_spawn_file_actions_t actions;
  int code = posix_spawn_file_actions_init(&actions);
  int initialized = code == 0;
  if (!code) code = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
  if (!code) code = posix_spawn_file_actions_adddup2(&actions, fileno(out), STDOUT_FILENO);
  if (!code) code = posix_spawn_file_actions_adddup2(&actions, fileno(err), STDERR_FILENO);
  if (!code) code = posix_spawn_file_actions_addclose(&actions, fileno(out));
  if (!code) code = posix_spawn_file_actions_addclose(&actions, fileno(err));

  ProcessState *state = zox_calloc_buf(ZOX_BUF_MISC, 1, sizeof(ProcessState), "process state");
  ProcessVal *value = zox_alloc_buf(ZOX_BUF_MISC, sizeof(ProcessVal), "ProcessVal");
  if (!code) code = posix_spawnp(&state->pid, argv[0], &actions, NULL, argv, environ);
  if (initialized) posix_spawn_file_actions_destroy(&actions);
  zox_free_buf(ZOX_BUF_TEMP, argv);
  if (code) {
    fclose(out);
    fclose(err);
    zox_free_buf(ZOX_BUF_MISC, state);
    zox_free_buf(ZOX_BUF_MISC, value);
    process_error("spawn", code);
    return MK_NIL();
  }

  state->out = out;
  state->err = err;
  state->next = process_states;
  if (process_states) process_states->previous = state;
  process_states = state;
  value->base = (ZoxObj){ PROCESS_T, 1 };
  value->handle = state;
  state->value = value;
  value->destroy = process_destroy;
  return ZOX_OBJ(value);
}

static ZoxVal process_read_output(FILE *file) {
  struct stat info;
  if (fstat(fileno(file), &info) < 0) {
    process_error("output", errno);
    return MK_NIL();
  }
  if (info.st_size < 0 || (uintmax_t)info.st_size >= SIZE_MAX) {
    error("process.output: output is too large");
    return MK_NIL();
  }
  size_t size = (size_t)info.st_size;
  char *buffer = zox_alloc_buf(ZOX_BUF_IO, size + 1, "process output");
  size_t used = 0;
  /* pread avoids changing the file offset shared with inherited descriptors. */
  while (used < size) {
    size_t count = size - used > 65536 ? 65536 : size - used;
    ssize_t n = pread(fileno(file), buffer + used, count, (off_t)used);
    if (n < 0 && errno == EINTR) continue;
    if (n < 0) {
      int code = errno;
      zox_free_buf(ZOX_BUF_IO, buffer);
      process_error("output", code);
      return MK_NIL();
    }
    if (!n) break;
    used += (size_t)n;
  }
  buffer[used] = '\0';
  /* Zox strings are NUL-terminated: binary output is cut at the first NUL. */
  ZoxVal value = ZOX_OBJ(MK_STRING(buffer));
  zox_free_buf(ZOX_BUF_IO, buffer);
  return value;
}

static void process_result_field(DictVal *dict, const char *name, ZoxVal value) {
  dict_set_val(dict, name, value);
  release(value);
}

static ZoxVal process_result(ProcessState *state) {
  /* A recoverable REPL error while reading output may leave a partial dict. */
  if (state->result && state->out) {
    release(ZOX_OBJ(state->result));
    state->result = NULL;
  }
  if (!state->result) {
    /* Cache the result, so repeated wait/poll calls preserve value semantics
       and release output descriptors as soon as the result is collected. */
    DictVal *result = MK_DICT(8);
    state->result = result;
    process_result_field(result, "stdout", process_read_output(state->out));
    process_result_field(result, "stderr", process_read_output(state->err));
    process_result_field(result, "pid", MK_NUMBER((double)state->pid));
    process_result_field(result, "exit_code", WIFEXITED(state->status)
        ? MK_NUMBER(WEXITSTATUS(state->status)) : MK_NIL());
    process_result_field(result, "signal", WIFSIGNALED(state->status)
        ? MK_NUMBER(WTERMSIG(state->status)) : MK_NIL());
    fclose(state->out);
    fclose(state->err);
    state->out = state->err = NULL;
  }
  ZoxVal res = ZOX_OBJ(state->result);
  retain(res);
  return res;
}

static ZoxVal process_poll(Environment *env, ZoxVal *args, size_t argc) {
  (void)env;
  ProcessState *state = process_arg(args, argc, "poll");
  int code = process_reap(state, 0);
  if (code) { process_error("poll", code); return MK_NIL(); }
  return state->done ? process_result(state) : MK_NIL();
}

static ZoxVal process_wait(Environment *env, ZoxVal *args, size_t argc) {
  (void)env;
  ProcessState *state = process_arg(args, argc, "wait");
  int code = process_reap(state, 1);
  if (code) { process_error("wait", code); return MK_NIL(); }
  return process_result(state);
}

static ZoxVal process_terminate(Environment *env, ZoxVal *args, size_t argc) {
  (void)env;
  ProcessState *state = process_arg(args, argc, "terminate");
  int code = process_reap(state, 0);
  if (code) { process_error("terminate", code); return MK_NIL(); }
  if (state->done) return MK_BOOL(0);
  if (kill(state->pid, SIGTERM) < 0) {
    if (errno == ESRCH) return MK_BOOL(0);
    process_error("terminate", errno);
    return MK_NIL();
  }
  return MK_BOOL(1);
}
#else
static ZoxVal process_unsupported(Environment *env, ZoxVal *args, size_t argc) {
  (void)env; (void)args; (void)argc;
  error("The process module is not supported on Windows yet");
  return MK_NIL();
}
#define process_spawn process_unsupported
#define process_poll process_unsupported
#define process_wait process_unsupported
#define process_terminate process_unsupported
void process_cleanup_all(void) {}
#endif

void init_process_module(Environment *env) {
  char *single_param[] = {"value"};
  declare_owned(env, "spawn",     MK_NATIVE_FN(single_param, 1, process_spawn));
  declare_owned(env, "poll",      MK_NATIVE_FN(single_param, 1, process_poll));
  declare_owned(env, "wait",      MK_NATIVE_FN(single_param, 1, process_wait));
  declare_owned(env, "terminate", MK_NATIVE_FN(single_param, 1, process_terminate));
}
