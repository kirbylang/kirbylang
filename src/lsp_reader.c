// pthread_cond_timedwait_relative_np() and clock_gettime() need these
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _POSIX_C_SOURCE 200809L
#endif

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "common.h"
#include "lsp_reader.h"

#define MAX_HEADER_LINE 1024
#define MAX_CONTENT_LENGTH (64 * 1024 * 1024)

// A message that has been read and not yet taken
typedef struct Waiting {
  LspInputStatus status;
  cJSON *message;
  struct Waiting *next;
} Waiting;

struct LspReader {
  FILE *in;
  pthread_t thread;
  // Guards everything below, which both threads use
  pthread_mutex_t lock;
  // Signalled when a message is added and when the thread stops reading
  pthread_cond_t arrived;
  Waiting *first;
  Waiting *last;
  bool finished;
  // Why it finished: LSP_INPUT_END or LSP_INPUT_FAILED
  LspInputStatus finalStatus;
};

static void *checkAllocation(void *pointer) {
  if (pointer == NULL) {
    fprintf(stderr, "krb lsp: not enough memory\n");
    exit(EXIT_CODE_OS_ERR);
  }

  return pointer;
}

static LspInputStatus readError(const char *message) {
  fprintf(stderr, "krb lsp: %s\n", message);
  return LSP_INPUT_FAILED;
}

/* Reads a header line without its line ending */
static LspInputStatus readHeaderLine(FILE *in, char *line,
                                     bool atMessageStart) {
  size_t length = 0;
  int c;

  while ((c = getc(in)) != '\n') {
    if (c == EOF) {
      if (atMessageStart && length == 0)
        return LSP_INPUT_END;

      return readError("the input ended inside a message");
    }

    if (length == MAX_HEADER_LINE - 1)
      return readError("a message header line is too long");

    line[length++] = (char)c;
  }

  if (length > 0 && line[length - 1] == '\r')
    length--;

  line[length] = '\0';
  return LSP_INPUT_MESSAGE;
}

static bool parseContentLength(const char *text, size_t *length) {
  while (*text == ' ' || *text == '\t')
    text++;

  size_t value = 0;
  const char *digit = text;

  for (; *digit >= '0' && *digit <= '9'; digit++) {
    value = value * 10 + (size_t)(*digit - '0');

    if (value > MAX_CONTENT_LENGTH)
      return false;
  }

  if (digit == text || *digit != '\0')
    return false;

  *length = value;
  return true;
}

/* Reads one message. On LSP_INPUT_MESSAGE the caller frees `*body`, which holds
 * `*length` bytes and a terminating zero. */
static LspInputStatus readBody(FILE *in, char **body, size_t *length) {
  static const char name[] = "Content-Length:";
  char line[MAX_HEADER_LINE];
  bool atMessageStart = true;
  bool hasLength = false;

  for (;;) {
    LspInputStatus status = readHeaderLine(in, line, atMessageStart);

    if (status != LSP_INPUT_MESSAGE)
      return status;

    atMessageStart = false;

    if (line[0] == '\0')
      break;

    /* Other headers, such as Content-Type, are not needed */
    if (strncasecmp(line, name, strlen(name)) == 0) {
      if (!parseContentLength(line + strlen(name), length))
        return readError("a message header has an invalid Content-Length");

      hasLength = true;
    }
  }

  if (!hasLength)
    return readError("a message header has no Content-Length");

  *body = checkAllocation(malloc(*length + 1));

  if (fread(*body, 1, *length, in) != *length) {
    free(*body);
    return readError("the input ended inside a message");
  }

  (*body)[*length] = '\0';
  return LSP_INPUT_MESSAGE;
}

/* Reads and parses one message. cJSON parses on this thread only. */
static LspInputStatus readMessage(FILE *in, cJSON **message) {
  char *body = NULL;
  size_t length = 0;
  LspInputStatus status = readBody(in, &body, &length);

  if (status != LSP_INPUT_MESSAGE)
    return status;

  const char *end = NULL;
  *message = cJSON_ParseWithLengthOpts(body, length + 1, &end, true);

  /* A zero byte inside the body would end the parse early */
  if (*message == NULL || end != body + length) {
    cJSON_Delete(*message);
    *message = NULL;
    status = LSP_INPUT_NOT_JSON;
  }

  free(body);
  return status;
}

bool lspIsExit(const cJSON *message) {
  const cJSON *version = cJSON_GetObjectItemCaseSensitive(message, "jsonrpc");
  const cJSON *method = cJSON_GetObjectItemCaseSensitive(message, "method");

  return cJSON_IsObject(message) &&
         cJSON_GetObjectItemCaseSensitive(message, "id") == NULL &&
         cJSON_IsString(version) && strcmp(version->valuestring, "2.0") == 0 &&
         cJSON_IsString(method) && strcmp(method->valuestring, "exit") == 0;
}

static void add(LspReader *reader, LspInputStatus status, cJSON *message) {
  Waiting *waiting = checkAllocation(malloc(sizeof(Waiting)));
  *waiting = (Waiting){.status = status, .message = message};

  pthread_mutex_lock(&reader->lock);

  if (reader->last == NULL)
    reader->first = waiting;
  else
    reader->last->next = waiting;

  reader->last = waiting;
  pthread_cond_signal(&reader->arrived);
  pthread_mutex_unlock(&reader->lock);
}

/* The thread. It stops after `exit`, because a read that is waiting for input
 * can't be interrupted. */
static void *readMessages(void *data) {
  LspReader *reader = data;
  LspInputStatus status;
  bool exiting = false;

  do {
    cJSON *message = NULL;
    status = readMessage(reader->in, &message);

    if (status == LSP_INPUT_MESSAGE || status == LSP_INPUT_NOT_JSON) {
      // The message belongs to the other thread once it is added
      exiting = lspIsExit(message);
      add(reader, status, message);
    }
  } while (!exiting &&
           (status == LSP_INPUT_MESSAGE || status == LSP_INPUT_NOT_JSON));

  pthread_mutex_lock(&reader->lock);
  reader->finished = true;
  reader->finalStatus = exiting ? LSP_INPUT_END : status;
  pthread_cond_signal(&reader->arrived);
  pthread_mutex_unlock(&reader->lock);
  return NULL;
}

long long lspClockMs(void) {
  struct timespec now;

  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static struct timespec timeFromMs(long long ms) {
  return (struct timespec){.tv_sec = (time_t)(ms / 1000),
                           .tv_nsec = (long)(ms % 1000) * 1000000L};
}

/* Sleeps until a signal or `deadline`, a time from lspClockMs(). The lock is
 * held, and is given up while sleeping. */
static void sleepUntil(LspReader *reader, long long deadline) {
#ifdef __APPLE__
  long long left = deadline - lspClockMs();
  struct timespec wait = timeFromMs(left > 0 ? left : 0);

  pthread_cond_timedwait_relative_np(&reader->arrived, &reader->lock, &wait);
#else
  struct timespec until = timeFromMs(deadline);

  pthread_cond_timedwait(&reader->arrived, &reader->lock, &until);
#endif
}

static LspInputStatus next(void *data, int timeoutMs, cJSON **message) {
  LspReader *reader = data;
  long long deadline = timeoutMs < 0 ? 0 : lspClockMs() + timeoutMs;

  pthread_mutex_lock(&reader->lock);

  while (reader->first == NULL && !reader->finished) {
    if (timeoutMs < 0)
      pthread_cond_wait(&reader->arrived, &reader->lock);
    else if (lspClockMs() < deadline)
      sleepUntil(reader, deadline);
    else
      break;
  }

  Waiting *waiting = reader->first;
  LspInputStatus status =
      reader->finished ? reader->finalStatus : LSP_INPUT_TIMEOUT;

  if (waiting != NULL) {
    reader->first = waiting->next;

    if (reader->first == NULL)
      reader->last = NULL;
  }

  pthread_mutex_unlock(&reader->lock);

  if (waiting != NULL) {
    status = waiting->status;
    *message = waiting->message;
    free(waiting);
  }

  return status;
}

/* A condition variable whose time limits follow lspClockMs() */
static bool initArrived(pthread_cond_t *arrived) {
#ifdef __APPLE__
  return pthread_cond_init(arrived, NULL) == 0;
#else
  pthread_condattr_t attributes;

  if (pthread_condattr_init(&attributes) != 0)
    return false;

  bool ok = pthread_condattr_setclock(&attributes, CLOCK_MONOTONIC) == 0 &&
            pthread_cond_init(arrived, &attributes) == 0;

  pthread_condattr_destroy(&attributes);
  return ok;
#endif
}

LspReader *lspReaderStart(FILE *in) {
  LspReader *reader = checkAllocation(calloc(1, sizeof(LspReader)));
  reader->in = in;

  if (pthread_mutex_init(&reader->lock, NULL) != 0) {
    free(reader);
    return NULL;
  }

  if (!initArrived(&reader->arrived)) {
    pthread_mutex_destroy(&reader->lock);
    free(reader);
    return NULL;
  }

  if (pthread_create(&reader->thread, NULL, readMessages, reader) != 0) {
    pthread_cond_destroy(&reader->arrived);
    pthread_mutex_destroy(&reader->lock);
    free(reader);
    return NULL;
  }

  return reader;
}

LspInput lspReaderInput(LspReader *reader) {
  return (LspInput){.next = next, .data = reader};
}

void lspReaderStop(LspReader *reader) {
  pthread_join(reader->thread, NULL);

  while (reader->first != NULL) {
    Waiting *waiting = reader->first;
    reader->first = waiting->next;
    cJSON_Delete(waiting->message);
    free(waiting);
  }

  pthread_cond_destroy(&reader->arrived);
  pthread_mutex_destroy(&reader->lock);
  free(reader);
}
