#ifndef kirby_lsp_file_uri_h
#define kirby_lsp_file_uri_h

/**
 * The path a `file:` URI names, which the caller frees, or NULL if the URI is
 * not a file on this machine. The host must be empty or `localhost`. Escapes
 * such as `%20` are decoded, and a query or fragment is dropped. A URI with a
 * bad escape, or one that decodes to a zero byte, gives NULL.
 */
char *lspFileUriToPath(const char *uri);

/**
 * The `file:` URI for an absolute path, which the caller frees. Everything but
 * letters, digits, `-`, `.`, `_`, `~` and `/` is escaped, byte by byte.
 */
char *lspPathToFileUri(const char *path);

#endif
