/* The byte stream to Neovim: the pipes of a child started with --embed, or
   a connection to a running Neovim's server address. Reads block, so the
   reader thread sleeps until Neovim sends something. */
#ifndef NEOGUI_TRANSPORT_H
#define NEOGUI_TRANSPORT_H

#include <stdbool.h>
#include <stddef.h>

typedef struct Transport Transport;

/* Starts argv[0], found on the PATH, with its standard input and output
   connected to the returned transport. Its standard error is inherited.
   On failure returns NULL and writes a message to err. */
Transport *transport_spawn(const char *const *argv, char *err, size_t errlen);

/* Connects to a Neovim server: a Unix socket path, a Windows named pipe
   (\\.\pipe\name) or host:port over TCP. */
Transport *transport_connect(const char *address, char *err, size_t errlen);

/* Waits for data. Returns the bytes read, 0 at the end of the stream, or
   -1 on an error. Called from the reader thread only. */
long transport_read(Transport *t, void *buf, size_t len);

/* Writes everything or fails. Called from the main thread only. */
bool transport_write(Transport *t, const void *buf, size_t len);

/* Ends what this side sends. A Neovim started with --embed exits when its
   input ends; a server drops this client. Either way the reader thread then
   sees the end of the stream. */
void transport_shutdown(Transport *t);

/* For a child: waits for it to exit and returns its exit status, or -1 if
   that is not known. For a connection: returns 0. */
int transport_wait(Transport *t);

void transport_free(Transport *t);

#endif
