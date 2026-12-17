/* zoxc: compiles a Zox program to C, then to a native binary with the system
   C compiler, linked against the Zox runtime (libzoxrt.a). */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "ast.h"
#include "codegen.h"
#include "global.h"
#include "lexer.h"
#include "parser.h"
#include "zox_alloc.h"

#define RUNTIME_LIB "libzoxrt.a"
#define RUNTIME_LTO_LIB "libzoxrt_lto.a"

ExecutionContext global_context = {0};

typedef struct {
  const char *input;
  const char *output;   /* NULL: not requested */
  const char *c_output; /* NULL: not requested */
  const char *opt;
  int strip;
  int debug;
  int lto;
} CompilerOptions;

static void usage(const char *prog) {
  fprintf(stderr,
          "Usage: %s <file.zo> [-o output] [--emit-c file.c] [-O0|-O1|-O2|-O3|-Os] [-g] [--strip] [--lto]\n"
          "\n"
          "  -o output       binary to produce (default: a.out)\n"
          "  --emit-c file   write the generated C; no binary unless -o is also given\n"
          "  -g              keep debug information\n"
          "  --strip         strip symbols from the binary\n"
          "  --lto           optimize across the runtime (make runtime-lto first)\n"
          "\n"
          "Environment:\n"
          "  CC               C compiler to use (default: cc)\n"
          "  ZOX_RUNTIME_DIR  directory holding " RUNTIME_LIB " and the runtime headers\n",
          prog);
}

static int parse_cli(int argc, char **argv, CompilerOptions *opts) {
  memset(opts, 0, sizeof(*opts));
  opts->opt = "-O2";

  for (int i = 1; i < argc; i++) {
    const char *arg = argv[i];
    if (strcmp(arg, "-o") == 0 && i + 1 < argc) {
      opts->output = argv[++i];
    } else if (strcmp(arg, "--emit-c") == 0 && i + 1 < argc) {
      opts->c_output = argv[++i];
    } else if (strcmp(arg, "--strip") == 0) {
      opts->strip = 1;
    } else if (strcmp(arg, "-g") == 0) {
      opts->debug = 1;
    } else if (strcmp(arg, "--lto") == 0) {
      opts->lto = 1;
    } else if (!strcmp(arg, "-O0") || !strcmp(arg, "-O1") || !strcmp(arg, "-O2") ||
               !strcmp(arg, "-O3") || !strcmp(arg, "-Os")) {
      opts->opt = arg;
    } else if (arg[0] != '-' && !opts->input) {
      opts->input = arg;
    } else {
      usage(argv[0]);
      return 0;
    }
  }
  if (!opts->input) {
    usage(argv[0]);
    return 0;
  }
  return 1;
}

static int has_runtime(const char *dir, const char *library) {
  char path[PATH_MAX];
  if (snprintf(path, sizeof(path), "%s/%s", dir, library) >= (int)sizeof(path)) return 0;
  return access(path, R_OK) == 0;
}

/* $ZOX_RUNTIME_DIR, the directory of the zoxc binary (a source checkout), or
   ../lib/zox next to it (an installed copy). */
static int resolve_runtime_dir(char *dir, size_t dir_size, const char *library) {
  const char *from_env = getenv("ZOX_RUNTIME_DIR");
  if (from_env && from_env[0] != '\0') {
    if (snprintf(dir, dir_size, "%s", from_env) >= (int)dir_size) return 0;
    return has_runtime(dir, library);
  }

  char    exe[PATH_MAX];
  ssize_t len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
  if (len <= 0) return 0;
  exe[len] = '\0';
  char *slash = strrchr(exe, '/');
  if (!slash) return 0;
  *slash = '\0';

  if (snprintf(dir, dir_size, "%s", exe) < (int)dir_size && has_runtime(dir, library)) return 1;
  if (snprintf(dir, dir_size, "%s/../lib/zox", exe) < (int)dir_size && has_runtime(dir, library)) return 1;
  return 0;
}

/* A checkout keeps headers in src/; installed runtimes keep them by the archive. */
static int runtime_include_flag(const char *dir, char *flag, size_t flag_size) {
  const char *suffixes[] = {"/src", ""};
  char header[PATH_MAX];
  for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); i++) {
    if (snprintf(header, sizeof(header), "%s%s/zox_rt.h", dir, suffixes[i]) >= (int)sizeof(header)) continue;
    if (access(header, R_OK) != 0) continue;
    return snprintf(flag, flag_size, "-I%s%s", dir, suffixes[i]) < (int)flag_size;
  }
  return 0;
}

static int run_process(char *const argv[]) {
  pid_t pid = fork();
  int   status;

  if (pid < 0) {
    perror("fork");
    return 0;
  }
  if (pid == 0) {
    execvp(argv[0], argv);
    perror(argv[0]);
    _exit(127);
  }
  if (waitpid(pid, &status, 0) < 0) {
    perror("waitpid");
    return 0;
  }
  return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static int make_temp_c_path(char *path, size_t path_size) {
  const char *tmp_dir = getenv("TMPDIR");
  if (!tmp_dir || tmp_dir[0] == '\0') tmp_dir = "/tmp";
  if (snprintf(path, path_size, "%s/zoxcXXXXXX.c", tmp_dir) >= (int)path_size) return 0;
  int fd = mkstemps(path, 2);
  if (fd < 0) return 0;
  close(fd);
  return 1;
}

static int emit_c(const char *input, const char *c_path) {
  char *source = read_file(input);
  if (!source) {
    fprintf(stderr, "Error: cannot read '%s'\n", input);
    return 0;
  }

  size_t   token_count;
  Token   *tokens  = tokenize(source, &token_count);
  Parser  *parser  = create_parser(tokens, token_count);
  Program *program = produce_ast(parser, source);
  zox_free_buf(ZOX_BUF_IO, source);

  int   ok = 0;
  FILE *out = fopen(c_path, "w");
  if (!out) {
    fprintf(stderr, "Error: cannot create '%s'\n", c_path);
  } else {
    ok = codegen_program(program, input, out);
    if (fclose(out) != 0) ok = 0;
    if (!ok) fprintf(stderr, "Error: cannot write '%s'\n", c_path);
  }

  free_program(program);
  free_tokens(tokens, (int)token_count);
  zox_free_buf(ZOX_BUF_MISC, parser);
  zox_alloc_cleanup();
  return ok;
}

static int build_binary(const CompilerOptions *opts, const char *c_path, const char *output) {
  char runtime_dir[PATH_MAX];
  char include_flag[PATH_MAX + 2];
  char runtime_lib[PATH_MAX + sizeof(RUNTIME_LTO_LIB) + 1];
  const char *library = opts->lto ? RUNTIME_LTO_LIB : RUNTIME_LIB;

  if (!resolve_runtime_dir(runtime_dir, sizeof(runtime_dir), library)) {
    fprintf(stderr,
            "Error: cannot find the Zox runtime (%s).\n"
            "Build it with '%s', or point ZOX_RUNTIME_DIR at the directory holding it.\n",
            library, opts->lto ? "make runtime-lto" : "make");
    return 0;
  }
  if (!runtime_include_flag(runtime_dir, include_flag, sizeof(include_flag))) {
    fprintf(stderr, "Error: cannot find Zox runtime headers in '%s' or its src/ directory.\n", runtime_dir);
    return 0;
  }
  snprintf(runtime_lib, sizeof(runtime_lib), "%s/%s", runtime_dir, library);

  const char *cc = getenv("CC");
  if (!cc || cc[0] == '\0') cc = "cc";

  char *argv[24];
  int   n = 0;
  argv[n++] = (char *)cc;
  argv[n++] = (char *)opts->opt;
  if (opts->lto) argv[n++] = "-flto";
  if (opts->debug) argv[n++] = "-g";
  if (opts->strip) argv[n++] = "-s";
  argv[n++] = include_flag;
  argv[n++] = "-o";
  argv[n++] = (char *)output;
  argv[n++] = (char *)c_path;
  /* Whole archive, exported: native modules (lib/ *.so) loaded at run time
     resolve the runtime's symbols from the binary. */
  argv[n++] = "-Wl,--whole-archive";
  argv[n++] = runtime_lib;
  argv[n++] = "-Wl,--no-whole-archive";
  argv[n++] = "-lm";
  argv[n++] = "-ldl";
  argv[n++] = "-rdynamic";
  argv[n] = NULL;

  if (!run_process(argv)) {
    fprintf(stderr, "Error: C compilation failed (%s)\n", cc);
    return 0;
  }
  return 1;
}

int main(int argc, char **argv) {
  CompilerOptions opts;
  char            tmp_c[PATH_MAX];

  if (!parse_cli(argc, argv, &opts)) return 1;

  error_cursor.file      = opts.input;
  global_context.is_repl = 0;

  int         want_binary = opts.output != NULL || opts.c_output == NULL;
  const char *output      = opts.output ? opts.output : "a.out";
  const char *c_path      = opts.c_output;

  if (!c_path) {
    if (!make_temp_c_path(tmp_c, sizeof(tmp_c))) {
      fprintf(stderr, "Error: cannot create a temporary file\n");
      return 1;
    }
    c_path = tmp_c;
  }

  int ok = emit_c(opts.input, c_path);
  if (ok && want_binary) ok = build_binary(&opts, c_path, output);
  if (!opts.c_output) unlink(tmp_c);
  if (!ok) return 1;

  if (opts.c_output) printf("C source: %s\n", opts.c_output);
  if (want_binary) printf("Binary: %s\n", output);
  return 0;
}
