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
 * The `file:` URI for an absolute path, which the caller frees. Every byte
 * except letters, digits and `-._~/` is written as `%XX`, so the result gives
 * `path` back through lspFileUriToPath().
 */
char *lspFileUriFromPath(const char *path);

#endif
