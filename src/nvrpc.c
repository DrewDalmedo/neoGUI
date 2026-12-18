#include "nvrpc.h"

#include "util.h"

#include <stdlib.h>
#include <string.h>

typedef struct Pending {
    uint32_t msgid;
    RpcResponseFn fn;
    void *userdata;
} Pending;

enum { WRITING_NONE, WRITING_CALL, WRITING_RESPONSE };

struct Rpc {
    Transport *transport;
    Uint32 wake_event;
    SDL_Thread *thread;

    SDL_Mutex *lock;
    RpcMessage *head, *tail; /* guarded by lock */
    SDL_AtomicInt wake_pending;
    SDL_AtomicInt ended;
    char end_reason[128];

    /* Main thread only. */
    mpack_writer_t writer;
    char *out;
    size_t out_size;
    int writing;
    uint32_t next_msgid;
    Pending *pending;
    size_t npending, cap_pending;
};

/* ---- Framing --------------------------------------------------------------- */

static uint64_t be(const unsigned char *p, size_t n)
{
    uint64_t v = 0;
    for (size_t i = 0; i < n; ++i) {
        v = (v << 8) | p[i];
    }
    return v;
}

size_t msgpack_value_size(const unsigned char *p, size_t len)
{
    /* Walks the values one header at a time, counting how many are still
       owed by the arrays and maps opened so far. */
    uint64_t owed = 1;
    size_t pos = 0;
    const uint64_t limit = (uint64_t)1 << 40;
    while (owed > 0) {
        if (pos >= len) {
            return 0;
        }
        unsigned char t = p[pos];
        size_t head = 1;    /* bytes of the header */
        uint64_t body = 0;  /* bytes after the header */
        uint64_t items = 0; /* values the header opens */
        if (t <= 0x7f || t >= 0xe0 || t == 0xc0 || t == 0xc2 || t == 0xc3) {
            /* fixint, nil, bool */
        } else if (t >= 0x80 && t <= 0x8f) {
            items = 2u * (t & 0x0f);
        } else if (t >= 0x90 && t <= 0x9f) {
            items = t & 0x0f;
        } else if (t >= 0xa0 && t <= 0xbf) {
            body = t & 0x1f;
        } else {
            switch (t) {
            case 0xc4: case 0xc5: case 0xc6: { /* bin 8/16/32 */
                size_t n = (size_t)1 << (t - 0xc4);
                head = 1 + n;
                if (pos + head > len) {
                    return 0;
                }
                body = be(p + pos + 1, n);
                break;
            }
            case 0xc7: case 0xc8: case 0xc9: { /* ext 8/16/32 */
                size_t n = (size_t)1 << (t - 0xc7);
                head = 1 + n + 1;
                if (pos + head > len) {
                    return 0;
                }
                body = be(p + pos + 1, n);
                break;
            }
            case 0xca: body = 4; break;
            case 0xcb: body = 8; break;
            case 0xcc: case 0xd0: body = 1; break;
            case 0xcd: case 0xd1: body = 2; break;
            case 0xce: case 0xd2: body = 4; break;
            case 0xcf: case 0xd3: body = 8; break;
            case 0xd4: body = 2; break;
            case 0xd5: body = 3; break;
            case 0xd6: body = 5; break;
            case 0xd7: body = 9; break;
            case 0xd8: body = 17; break;
            case 0xd9: case 0xda: case 0xdb: { /* str 8/16/32 */
                size_t n = (size_t)1 << (t - 0xd9);
                head = 1 + n;
                if (pos + head > len) {
                    return 0;
                }
                body = be(p + pos + 1, n);
                break;
            }
            case 0xdc: case 0xdd: { /* array 16/32 */
                size_t n = t == 0xdc ? 2 : 4;
                head = 1 + n;
                if (pos + head > len) {
                    return 0;
                }
                items = be(p + pos + 1, n);
                break;
            }
            case 0xde: case 0xdf: { /* map 16/32 */
                size_t n = t == 0xde ? 2 : 4;
                head = 1 + n;
                if (pos + head > len) {
                    return 0;
                }
                items = 2 * be(p + pos + 1, n);
                break;
            }
            default: /* 0xc1 is never used */
                return SIZE_MAX;
            }
        }
        owed = owed - 1 + items;
        if (owed > limit || body > limit) {
            return SIZE_MAX;
        }
        if ((uint64_t)(len - pos) < head + body) {
            return 0;
        }
        pos += head + (size_t)body;
    }
    return pos;
}

/* ---- Reader thread ------------------------------------------------------- */

static void wake(Rpc *rpc, Sint32 code)
{
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = rpc->wake_event;
    ev.user.code = code;
    SDL_PushEvent(&ev);
}

static void enqueue(Rpc *rpc, const char *data, size_t size)
{
    RpcMessage *m = xmalloc(sizeof(*m) + size);
    m->next = NULL;
    m->size = size;
    memcpy(m->data, data, size);
    SDL_LockMutex(rpc->lock);
    if (rpc->tail) {
        rpc->tail->next = m;
    } else {
        rpc->head = m;
    }
    rpc->tail = m;
    SDL_UnlockMutex(rpc->lock);
    /* One wake event at a time: the main thread takes everything queued
       when it handles it. */
    if (SDL_CompareAndSwapAtomicInt(&rpc->wake_pending, 0, 1)) {
        wake(rpc, RPC_WAKE_MESSAGES);
    }
}

static int SDLCALL reader_main(void *arg)
{
    Rpc *rpc = arg;
    Buf in = {0};
    enum { CHUNK = 256 * 1024 };
    char *chunk = xmalloc(CHUNK);
    for (;;) {
        long n = transport_read(rpc->transport, chunk, CHUNK);
        if (n < 0) {
            SDL_snprintf(rpc->end_reason, sizeof(rpc->end_reason), "reading from Neovim failed");
            break;
        }
        if (n == 0) {
            break;
        }
        buf_append(&in, chunk, (size_t)n);
        size_t start = 0;
        bool bad = false;
        for (;;) {
            size_t size = msgpack_value_size((const unsigned char *)in.data + start, in.len - start);
            if (size == 0) {
                break;
            }
            if (size == SIZE_MAX) {
                bad = true;
                break;
            }
            enqueue(rpc, in.data + start, size);
            start += size;
        }
        if (bad) {
            SDL_snprintf(rpc->end_reason, sizeof(rpc->end_reason),
                         "Neovim sent something that is not msgpack-RPC");
            break;
        }
        if (start > 0) {
            memmove(in.data, in.data + start, in.len - start);
            in.len -= start;
        }
    }
    free(chunk);
    buf_free(&in);
    SDL_SetAtomicInt(&rpc->ended, 1);
    wake(rpc, RPC_WAKE_ENDED);
    return 0;
}

Rpc *rpc_start(Transport *transport, Uint32 wake_event_type)
{
    Rpc *rpc = xcalloc(1, sizeof(*rpc));
    rpc->transport = transport;
    rpc->wake_event = wake_event_type;
    rpc->lock = SDL_CreateMutex();
    rpc->next_msgid = 1;
    rpc->thread = SDL_CreateThread(reader_main, "nvim-reader", rpc);
    if (!rpc->thread) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "could not start the reader thread: %s",
                     SDL_GetError());
        SDL_SetAtomicInt(&rpc->ended, 1);
    }
    return rpc;
}

RpcMessage *rpc_take(Rpc *rpc)
{
    SDL_SetAtomicInt(&rpc->wake_pending, 0);
    SDL_LockMutex(rpc->lock);
    RpcMessage *m = rpc->head;
    rpc->head = rpc->tail = NULL;
    SDL_UnlockMutex(rpc->lock);
    return m;
}

bool rpc_ended(Rpc *rpc)
{
    return SDL_GetAtomicInt(&rpc->ended) != 0;
}

const char *rpc_end_reason(Rpc *rpc)
{
    return rpc_ended(rpc) && rpc->end_reason[0] ? rpc->end_reason : NULL;
}

/* ---- Writing ----------------------------------------------------------- */

static mpack_writer_t *begin(Rpc *rpc)
{
    SDL_assert(rpc->writing == WRITING_NONE);
    rpc->out = NULL;
    rpc->out_size = 0;
    mpack_writer_init_growable(&rpc->writer, &rpc->out, &rpc->out_size);
    return &rpc->writer;
}

mpack_writer_t *rpc_request(Rpc *rpc, const char *method, uint32_t nparams, RpcResponseFn fn,
                            void *userdata)
{
    mpack_writer_t *w = begin(rpc);
    uint32_t msgid = rpc->next_msgid++;
    mpack_start_array(w, 4);
    mpack_write_uint(w, 0);
    mpack_write_uint(w, msgid);
    mpack_write_cstr(w, method);
    mpack_start_array(w, nparams);
    rpc->writing = WRITING_CALL;
    if (fn) {
        if (rpc->npending == rpc->cap_pending) {
            rpc->cap_pending = rpc->cap_pending ? rpc->cap_pending * 2 : 16;
            rpc->pending = xrealloc(rpc->pending, rpc->cap_pending * sizeof(Pending));
        }
        rpc->pending[rpc->npending++] = (Pending){msgid, fn, userdata};
    }
    return w;
}

mpack_writer_t *rpc_notify(Rpc *rpc, const char *method, uint32_t nparams)
{
    mpack_writer_t *w = begin(rpc);
    mpack_start_array(w, 3);
    mpack_write_uint(w, 2);
    mpack_write_cstr(w, method);
    mpack_start_array(w, nparams);
    rpc->writing = WRITING_CALL;
    return w;
}

mpack_writer_t *rpc_response(Rpc *rpc, uint32_t msgid, const char *error)
{
    mpack_writer_t *w = begin(rpc);
    mpack_start_array(w, 4);
    mpack_write_uint(w, 1);
    mpack_write_uint(w, msgid);
    if (error) {
        mpack_write_cstr(w, error);
        mpack_write_nil(w);
    } else {
        mpack_write_nil(w);
    }
    rpc->writing = WRITING_RESPONSE;
    return w;
}

bool rpc_send(Rpc *rpc)
{
    mpack_writer_t *w = &rpc->writer;
    if (rpc->writing == WRITING_CALL) {
        mpack_finish_array(w);
    }
    mpack_finish_array(w);
    rpc->writing = WRITING_NONE;
    mpack_error_t err = mpack_writer_destroy(w);
    bool ok = false;
    if (err != mpack_ok) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "could not encode a message: %s",
                     mpack_error_to_string(err));
    } else if (!rpc_ended(rpc)) {
        ok = transport_write(rpc->transport, rpc->out, rpc->out_size);
    }
    MPACK_FREE(rpc->out);
    rpc->out = NULL;
    rpc->out_size = 0;
    return ok;
}

void rpc_dispatch_response(Rpc *rpc, void *ctx, mpack_node_t message)
{
    if (mpack_node_array_length(message) < 4) {
        return;
    }
    mpack_node_t id = mpack_node_array_at(message, 1);
    if (mpack_node_type(id) != mpack_type_uint) {
        return;
    }
    uint64_t msgid = mpack_node_u64(id);
    for (size_t i = 0; i < rpc->npending; ++i) {
        if (rpc->pending[i].msgid == msgid) {
            Pending p = rpc->pending[i];
            rpc->pending[i] = rpc->pending[--rpc->npending];
            p.fn(ctx, mpack_node_array_at(message, 2), mpack_node_array_at(message, 3), p.userdata);
            return;
        }
    }
}

int rpc_stop(Rpc *rpc)
{
    if (!rpc) {
        return 0;
    }
    transport_shutdown(rpc->transport);
    /* An embedded Neovim exits as soon as its input ends; give it a moment
       so that it can be waited for. */
    for (int i = 0; i < 100 && !rpc_ended(rpc); ++i) {
        SDL_Delay(10);
    }
    int status = 0;
    if (rpc->thread) {
        if (rpc_ended(rpc)) {
            SDL_WaitThread(rpc->thread, NULL);
            status = transport_wait(rpc->transport);
        } else {
            /* Neovim has not gone yet. It will once its input ends; this
               program need not wait for it. */
            SDL_DetachThread(rpc->thread);
            rpc->thread = NULL;
            return 0;
        }
    }
    transport_free(rpc->transport);
    RpcMessage *m = rpc_take(rpc);
    while (m) {
        RpcMessage *next = m->next;
        free(m);
        m = next;
    }
    SDL_DestroyMutex(rpc->lock);
    free(rpc->pending);
    free(rpc);
    return status;
}
