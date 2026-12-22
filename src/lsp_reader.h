#ifndef kirby_lsp_reader_h
#define kirby_lsp_reader_h

#include <stdbool.h>
#include <stdio.h>

#include "../lib/cjson/cJSON.h"

typedef enum {
  LSP_INPUT_MESSAGE,
  // A message arrived whose body is not JSON
  LSP_INPUT_NOT_JSON,
  // Nothing arrived in the time given
  LSP_INPUT_TIMEOUT,
  // The input closed between two messages
  LSP_INPUT_END,
  LSP_INPUT_FAILED
} LspInputStatus;

// Where the server's messages come from
typedef struct {
  // Gives the next message, waiting at most `timeoutMs` milliseconds for it, or
  // with no limit when that is negative. With LSP_INPUT_MESSAGE the caller
  // frees `*message`.
  LspInputStatus (*next)(void *data, int timeoutMs, cJSON **message);
  void *data;
} LspInput;

// Reads messages from a stream on a thread of its own, so that the server can
// stop waiting for the next one
typedef struct LspReader LspReader;

// NULL if the thread can't be started. Only the reader may read `in` until
// lspReaderStop() returns.
LspReader *lspReaderStart(FILE *in);

LspInput lspReaderInput(LspReader *reader);

// Waits for the thread and frees the reader. The thread ends after an `exit`
// message, when the input ends and when it can't be read, so only call this
// after next() has given one of those.
void lspReaderStop(LspReader *reader);

// Milliseconds from a fixed point. Changing the computer's time doesn't move
// it.
long long lspClockMs(void);

// True if `message` is the notification that ends the session
bool lspIsExit(const cJSON *message);

#endif
