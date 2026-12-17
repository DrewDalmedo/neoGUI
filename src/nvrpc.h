/* Msgpack-RPC with Neovim.

   A reader thread reads the stream, cuts it into whole messages and queues
   them, then wakes the main thread with an SDL event. Everything else
   happens on the main thread: decoding a message, applying it, and writing
   requests, notifications and responses. */
#ifndef NEOGUI_RPC_H
#define NEOGUI_RPC_H

#include "transport.h"

#include "neogui_mpack.h"

#include <SDL3/SDL.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct Rpc Rpc;

typedef struct RpcMessage {
    struct RpcMessage *next;
    size_t size;
    char data[];
} RpcMessage;

/* Called on the main thread when the response to a request arrives. error
   is nil when the request succeeded. */
typedef void (*RpcResponseFn)(void *ctx, mpack_node_t error, mpack_node_t result, void *userdata);

/* Values of event.user.code for the wake event. */
enum { RPC_WAKE_MESSAGES = 0, RPC_WAKE_ENDED = 1 };

/* Takes ownership of the transport and starts the reader thread, which
   pushes an event of wake_event_type when there is something to take. */
Rpc *rpc_start(Transport *transport, Uint32 wake_event_type);

/* Every message queued so far, oldest first, or NULL. Free each with
   free(). */
RpcMessage *rpc_take(Rpc *rpc);

/* Whether the reader has reached the end of the stream, and why if it was
   not a clean end. */
bool rpc_ended(Rpc *rpc);
const char *rpc_end_reason(Rpc *rpc);

/* Writing one message: begin, write exactly nparams values with the
   writer, then rpc_send. */
mpack_writer_t *rpc_request(Rpc *rpc, const char *method, uint32_t nparams, RpcResponseFn fn,
                            void *userdata);
mpack_writer_t *rpc_notify(Rpc *rpc, const char *method, uint32_t nparams);
/* A response to a request from Neovim: write the result value, then
   rpc_send. With an error message, write nothing before rpc_send. */
mpack_writer_t *rpc_response(Rpc *rpc, uint32_t msgid, const char *error);
bool rpc_send(Rpc *rpc);

/* For a message of type 1: runs the matching callback. */
void rpc_dispatch_response(Rpc *rpc, void *ctx, mpack_node_t message);

/* Ends this side of the connection and stops the reader. Returns the
   child's exit status as transport_wait does. */
int rpc_stop(Rpc *rpc);

/* The size of the first whole msgpack value in p, 0 if the value is not
   complete yet, or SIZE_MAX if the bytes are not msgpack. */
size_t msgpack_value_size(const unsigned char *p, size_t len);

#endif
