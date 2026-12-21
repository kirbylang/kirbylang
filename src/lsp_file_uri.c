#define _POSIX_C_SOURCE 200809L

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "lsp_file_uri.h"

static int hexValue(char digit) {
  if (digit >= '0' && digit <= '9')
    return digit - '0';

  if (digit >= 'a' && digit <= 'f')
    return digit - 'a' + 10;

  if (digit >= 'A' && digit <= 'F')
    return digit - 'A' + 10;

  return -1;
}

static void *checkedMalloc(size_t size) {
  void *memory = malloc(size);

  if (memory == NULL) {
    fputs("Not enough memory to read a file URI.\n", stderr);
    exit(71);
  }

  return memory;
}

/* The path part of a URI, which starts at the first '/' after the host and
 * ends before any query or fragment */
static const char *pathPart(const char *uri, size_t *length) {
  static const char scheme[] = "file://";
  static const char localhost[] = "localhost";

  if (strncasecmp(uri, scheme, strlen(scheme)) != 0)
    return NULL;

  const char *host = uri + strlen(scheme);
  const char *slash = strchr(host, '/');

  if (slash == NULL)
    return NULL;

  size_t hostLength = (size_t)(slash - host);

  if (hostLength != 0 && (hostLength != strlen(localhost) ||
                          strncasecmp(host, localhost, hostLength) != 0))
    return NULL;

  *length = strcspn(slash, "?#");
  return slash;
}

char *lspFileUriToPath(const char *uri) {
  size_t length = 0;
  const char *encoded = pathPart(uri, &length);

  if (encoded == NULL)
    return NULL;

  char *path = checkedMalloc(length + 1);
  size_t used = 0;

  for (size_t i = 0; i < length; i++) {
    if (encoded[i] != '%') {
      path[used++] = encoded[i];
      continue;
    }

    int high = i + 1 < length ? hexValue(encoded[i + 1]) : -1;
    int low = i + 2 < length ? hexValue(encoded[i + 2]) : -1;

    if (high < 0 || low < 0 || (high == 0 && low == 0)) {
      free(path);
      return NULL;
    }

    path[used++] = (char)(high * 16 + low);
    i += 2;
  }

  path[used] = '\0';
  return path;
}

static bool isPlainPathByte(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' ||
         c == '~' || c == '/';
}

char *lspFileUriFromPath(const char *path) {
  static const char scheme[] = "file://";
  static const char digits[] = "0123456789ABCDEF";

  // Every byte takes at most three bytes
  char *uri = checkedMalloc(strlen(scheme) + strlen(path) * 3 + 1);
  size_t used = strlen(scheme);

  memcpy(uri, scheme, used);

  for (const unsigned char *c = (const unsigned char *)path; *c != '\0'; c++) {
    if (isPlainPathByte(*c)) {
      uri[used++] = (char)*c;
    } else {
      uri[used++] = '%';
      uri[used++] = digits[*c >> 4];
      uri[used++] = digits[*c & 15];
    }
  }

  uri[used] = '\0';
  return uri;
}
