#ifndef kirby_lsp_stdlib_cache_h
#define kirby_lsp_stdlib_cache_h

/**
 * Writes the standard library to a file in the cache folder, and returns the
 * path of the file, which the caller frees. The editor opens this file for a
 * declaration in the standard library, which is built into `krb` and has no
 * file of its own.
 *
 * The folder is the first of these that is set and not empty:
 *   - `KRB_LSP_CACHE_DIR`
 *   - `$XDG_CACHE_HOME/kirby`
 *   - `$HOME/Library/Caches/kirby` on macOS, `$HOME/.cache/kirby` elsewhere
 * Missing folders are made. The file is `stdlib-<version>.krb`, so two versions
 * of `krb` never share a file. A file that already holds the same text is left
 * alone, and a file that holds other text is replaced.
 *
 * Returns NULL if no folder can be chosen or the file cannot be written.
 */
char *lspStdlibCacheFile(void);

#endif
