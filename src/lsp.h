#ifndef kirby_lsp_h
#define kirby_lsp_h

/* Serves the Language Server Protocol on stdin and stdout until the client
 * sends `exit` or stdin closes. Returns the exit code: 0 if `shutdown` came
 * first, 1 otherwise. */
int lspServe(void);

#endif
