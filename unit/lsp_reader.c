// -std=c11 hides the POSIX functions these tests use unless asked for them
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _XOPEN_SOURCE 700
#endif
#undef NDEBUG

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../src/lsp_reader.h"

#define LONG_WAIT 5000
#define SHORT_WAIT 20

/* An editor at the other end of a pipe */

typedef struct {
  int writeEnd;
  FILE *in;
  LspReader *reader;
  LspInput input;
} Editor;

static Editor openEditor(void) {
  int ends[2];
  assert(pipe(ends) == 0);

  Editor editor = {.writeEnd = ends[1], .in = fdopen(ends[0], "r")};
  assert(editor.in != NULL);
  editor.reader = lspReaderStart(editor.in);
  assert(editor.reader != NULL);
  editor.input = lspReaderInput(editor.reader);
  return editor;
}

static void writeText(Editor *editor, const char *text) {
  assert(write(editor->writeEnd, text, strlen(text)) == (ssize_t)strlen(text));
}

static void writeMessage(Editor *editor, const char *body) {
  char header[64];
  snprintf(header, sizeof header, "Content-Length: %zu\r\n\r\n", strlen(body));
  writeText(editor, header);
  writeText(editor, body);
}

static void closeEditor(Editor *editor) {
  if (editor->writeEnd >= 0)
    close(editor->writeEnd);
}

// The method of the next message, which must arrive in time
static void expectMethod(Editor *editor, const char *method) {
  cJSON *message = NULL;

  assert(editor->input.next(editor->input.data, LONG_WAIT, &message) ==
         LSP_INPUT_MESSAGE);
  assert(
      strcmp(cJSON_GetObjectItemCaseSensitive(message, "method")->valuestring,
             method) == 0);
  cJSON_Delete(message);
}

static LspInputStatus nextStatus(Editor *editor, int timeoutMs) {
  cJSON *message = NULL;
  LspInputStatus status =
      editor->input.next(editor->input.data, timeoutMs, &message);

  cJSON_Delete(message);
  return status;
}

static void finish(Editor *editor) {
  lspReaderStop(editor->reader);
  fclose(editor->in);
}

#define OPEN "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\"}"
#define EXIT "{\"jsonrpc\":\"2.0\",\"method\":\"exit\"}"

static void test_messages_arrive_in_the_order_they_were_sent(void) {
  Editor editor = openEditor();

  writeMessage(&editor, OPEN);
  writeMessage(&editor, EXIT);

  expectMethod(&editor, "textDocument/didOpen");
  expectMethod(&editor, "exit");
  finish(&editor);
  closeEditor(&editor);
}

static void test_waiting_stops_when_nothing_arrives_in_time(void) {
  Editor editor = openEditor();

  assert(nextStatus(&editor, SHORT_WAIT) == LSP_INPUT_TIMEOUT);
  assert(nextStatus(&editor, 0) == LSP_INPUT_TIMEOUT);

  closeEditor(&editor);
  assert(nextStatus(&editor, LONG_WAIT) == LSP_INPUT_END);
  finish(&editor);
}

static void *openLater(void *editor) {
  struct timespec delay = {.tv_nsec = SHORT_WAIT * 1000000L};

  nanosleep(&delay, NULL);
  writeMessage(editor, OPEN);
  return NULL;
}

static void test_a_message_that_arrives_during_a_wait_ends_it(void) {
  Editor editor = openEditor();
  pthread_t sender;

  assert(pthread_create(&sender, NULL, openLater, &editor) == 0);
  expectMethod(&editor, "textDocument/didOpen");
  assert(pthread_join(sender, NULL) == 0);

  closeEditor(&editor);
  assert(nextStatus(&editor, LONG_WAIT) == LSP_INPUT_END);
  finish(&editor);
}

static void test_half_a_message_is_not_a_message_yet(void) {
  Editor editor = openEditor();
  char header[64];

  snprintf(header, sizeof header, "Content-Length: %zu\r\n\r\n", strlen(OPEN));
  writeText(&editor, header);
  assert(nextStatus(&editor, SHORT_WAIT) == LSP_INPUT_TIMEOUT);

  writeText(&editor, OPEN);
  expectMethod(&editor, "textDocument/didOpen");

  closeEditor(&editor);
  assert(nextStatus(&editor, LONG_WAIT) == LSP_INPUT_END);
  finish(&editor);
}

// The editor keeps the pipe open, so the reader has to stop by itself
static void test_the_reader_stops_after_exit(void) {
  Editor editor = openEditor();

  writeMessage(&editor, EXIT);
  expectMethod(&editor, "exit");
  finish(&editor);
  closeEditor(&editor);
}

static void test_a_body_that_is_not_json_is_reported(void) {
  Editor editor = openEditor();

  writeMessage(&editor, "{not json");
  writeMessage(&editor, EXIT);

  assert(nextStatus(&editor, LONG_WAIT) == LSP_INPUT_NOT_JSON);
  expectMethod(&editor, "exit");
  finish(&editor);
  closeEditor(&editor);
}

static void test_a_header_without_a_length_fails(void) {
  Editor editor = openEditor();

  writeText(&editor, "Content-Type: text\r\n\r\n");

  assert(nextStatus(&editor, LONG_WAIT) == LSP_INPUT_FAILED);
  finish(&editor);
  closeEditor(&editor);
}

int main(void) {
  // A thread that never ends fails the test instead of hanging it
  alarm(30);

  test_messages_arrive_in_the_order_they_were_sent();
  test_waiting_stops_when_nothing_arrives_in_time();
  test_a_message_that_arrives_during_a_wait_ends_it();
  test_half_a_message_is_not_a_message_yet();
  test_the_reader_stops_after_exit();
  test_a_body_that_is_not_json_is_reported();
  test_a_header_without_a_length_fails();

  puts("All lsp reader tests passed");
  return 0;
}
