#include "nm_internal.h"

static ZoxVal file_open(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env;
  if (arg_count != 2 || !zox_is_string(args[0]) || !zox_is_string(args[1])) {
    error("open() expects two string arguments: path and mode");
  }

  char *path = zox_as_string(args[0])->value;
  char *mode = zox_as_string(args[1])->value;

  FILE *fp = fopen(path, mode);
  if (!fp) {
    error("Does not possible open the file");
  }

  FileHandle *handle = zox_alloc_buf(ZOX_BUF_MISC, sizeof(FileHandle), "FileHandle");
  handle->base = (ZoxObj){ FILE_T, STATIC_REF };
  handle->fp = fp;
  handle->mode = zox_strdup_buf(ZOX_BUF_STRING, mode);

  return ZOX_OBJ(handle);
}

static ZoxVal file_close(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  NM_CHECK(arg_count > 0 && NM_IS_FILE(args[0]), "fClose() expects a file handle");
  FileHandle *handle = (FileHandle *)zox_as_obj(args[0]);

  if (handle->fp == NULL) {
    error("The file is already closed");
  }

  if (strchr(handle->mode, 'w') != NULL || strchr(handle->mode, 'a') != NULL ||
      strchr(handle->mode, '+') != NULL) {
    fflush(handle->fp);
  }
  if (fclose(handle->fp) != 0) {
    error("Error closing the file");
  }
  zox_free_buf(ZOX_BUF_STRING, handle->mode);
  zox_free_buf(ZOX_BUF_MISC, handle);

  return MK_NIL();
}

static ZoxVal file_read(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  NM_CHECK(arg_count > 0 && NM_IS_FILE(args[0]), "fRead() expects a file handle");
  FileHandle *handle = (FileHandle *)zox_as_obj(args[0]);
  if (strcmp(handle->mode, "r") != 0 && strcmp(handle->mode, "r+") != 0) {
    error("The file does not open for reading");
  }

  fseek(handle->fp, 0, SEEK_END);
  long fsize = ftell(handle->fp);
  fseek(handle->fp, 0, SEEK_SET);

  if (fsize < 0) return ZOX_OBJ(MK_STRING(""));

  char *content = zox_alloc_buf(ZOX_BUF_IO, fsize + 1, "file_read content");
  size_t bytes_read = fread(content, 1, fsize, handle->fp);
  content[bytes_read] = '\0';

  ZoxVal res = ZOX_OBJ(MK_STRING(content));
  zox_free_buf(ZOX_BUF_IO, content);
  return res;
}

static ZoxVal file_readline(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  NM_CHECK(arg_count > 0 && NM_IS_FILE(args[0]), "fReadLine() expects a file handle");
  FileHandle *handle = (FileHandle *)zox_as_obj(args[0]);
  if (strcmp(handle->mode, "r") != 0 && strcmp(handle->mode, "r+") != 0) {
    error("The file does not open for reading");
  }

  char *line = NULL;
  size_t len = 0;
  ssize_t read;

  read = getline(&line, &len, handle->fp);
  if (read == -1) {
    free(line);
    return MK_NUMBER(-1);
  }

  if (read > 0 && line[read - 1] == '\n') {
    line[read - 1] = '\0';
    read--;
  }

  ZoxVal res = ZOX_OBJ(MK_STRING(line));
  zox_free_buf(ZOX_BUF_IO, line);
  return res;
}

static ZoxVal file_write(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  NM_CHECK(arg_count > 0 && NM_IS_FILE(args[0]), "fWrite() expects a file handle");
  NM_CHECK(arg_count > 1 && zox_is_string(args[1]), "fWrite() expects a string argument");
  FileHandle *handle = (FileHandle *)zox_as_obj(args[0]);
  if (strcmp(handle->mode, "w") != 0 && strcmp(handle->mode, "w+") != 0 &&
      strcmp(handle->mode, "a") != 0 && strcmp(handle->mode, "a+") != 0) {
    error("The file does not open for writing");
  }

  char *content = zox_as_string(args[1])->value;
  fputs(content, handle->fp);

  return MK_NIL();
}

static ZoxVal file_seek(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  NM_CHECK(arg_count > 0 && NM_IS_FILE(args[0]), "fSeek() expects a file handle");
  NM_CHECK(arg_count > 1 && zox_is_num(args[1]), "fSeek() expects a number offset");
  FileHandle *handle = (FileHandle *)zox_as_obj(args[0]);
  long offset = (long)zox_as_num(args[1]);

  fseek(handle->fp, offset, SEEK_SET);

  return MK_NIL();
}

static ZoxVal file_exists(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  NM_CHECK(arg_count > 0 && zox_is_string(args[0]), "fExists() expects a string argument");
  char *path = zox_as_string(args[0])->value;
  FILE *file = fopen(path, "r");
  if (file != NULL) {
    fclose(file);
    return MK_BOOL(1);
  }
  return MK_BOOL(0);
}

static ZoxVal file_delete(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  NM_CHECK(arg_count > 0 && zox_is_string(args[0]), "fDelete() expects a string argument");
  char *path = zox_as_string(args[0])->value;
  if (remove(path) == 0) {
    return MK_BOOL(1);
  }
  return MK_BOOL(0);
}

static ZoxVal file_move(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  NM_CHECK(arg_count > 0 && zox_is_string(args[0]), "fMove() expects a string argument");
  NM_CHECK(arg_count > 1 && zox_is_string(args[1]), "fMove() expects a string argument");
  char *path1 = zox_as_string(args[0])->value;
  char *path2 = zox_as_string(args[1])->value;

  if (rename(path1, path2) == 0) {
    return MK_BOOL(1);
  }
  return MK_BOOL(0);
}

static ZoxVal file_copy(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  NM_CHECK(arg_count > 0 && zox_is_string(args[0]), "fCopy() expects a string argument");
  NM_CHECK(arg_count > 1 && zox_is_string(args[1]), "fCopy() expects a string argument");
  char *path1 = zox_as_string(args[0])->value;
  char *path2 = zox_as_string(args[1])->value;

  FILE *source, *destination;
  char buffer[64 * 1024];
  size_t bytesRead;

  source = fopen(path1, "rb");
  if (source == NULL) {
    error("Does not possible open source the file");
    return MK_BOOL(0);
  }

  destination = fopen(path2, "wb");
  if (destination == NULL) {
    error("Does not possible open destination the file");
    fclose(source);
    return MK_BOOL(0);
  }

  while ((bytesRead = fread(buffer, 1, sizeof(buffer), source)) > 0) {
    fwrite(buffer, 1, bytesRead, destination);
  }

  fclose(source);
  fclose(destination);

  return MK_BOOL(1);
}

void init_file_module(Environment *env) {
  char *double_param[] = {"f", "n"};
  char *single_param[] = {"f"};

  declare_owned(env, "open",      MK_NATIVE_FN(double_param, 2, file_open));
  declare_owned(env, "fRead",     MK_NATIVE_FN(single_param, 1, file_read));
  declare_owned(env, "fExists",   MK_NATIVE_FN(single_param, 1, file_exists));
  declare_owned(env, "fDelete",   MK_NATIVE_FN(single_param, 1, file_delete));
  declare_owned(env, "fReadLine", MK_NATIVE_FN(single_param, 1, file_readline));
  declare_owned(env, "fWrite",    MK_NATIVE_FN(double_param, 2, file_write));
  declare_owned(env, "fSeek",     MK_NATIVE_FN(double_param, 2, file_seek));
  declare_owned(env, "fCopy",     MK_NATIVE_FN(double_param, 2, file_copy));
  declare_owned(env, "fMove",     MK_NATIVE_FN(double_param, 2, file_move));
  declare_owned(env, "fClose",    MK_NATIVE_FN(single_param, 1, file_close));
}
