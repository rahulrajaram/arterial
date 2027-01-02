// C11/pthread runtime shim for Arterial shared-memory OS threads,
// TLAB allocation, stop-the-world GC safepoint coordination,
// locks, condition variables, and per-thread dynamic binding TLS.

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

#define ARTERIAL_STATE_RUNNING   0u
#define ARTERIAL_STATE_SAFEPOINT 1u
#define ARTERIAL_STATE_BLOCKED   2u
#define ARTERIAL_STATE_EXITED    3u

#define ARTERIAL_NO_TLS_BINDING  11ULL   // TAG_FORWARDED: never a valid Lisp value
#define ARTERIAL_MAX_TLS_SLOTS   4096ULL
#define ARTERIAL_WORKER_STACK    (4ULL * 1024ULL * 1024ULL)
#define ARTERIAL_STACK_MARGIN    65536ULL
#ifndef ARTERIAL_TLAB_SIZE
#define ARTERIAL_TLAB_SIZE       131072ULL
#endif
#define ARTERIAL_HELD_CAP        1024ULL
#define ARTERIAL_SEG_CAP         64ULL
#define ARTERIAL_NAME_CAP        128ULL

#define ARTERIAL_MAX_LOCKS       4096ULL
#define ARTERIAL_MAX_CVS         4096ULL
#define ARTERIAL_MAX_THREADS     4096ULL
#define ARTERIAL_MAX_VALUES      64ULL
#define ARTERIAL_ERR_MSG_CAP     256ULL
#define ARTERIAL_POOL_CAP        16u
#define ARTERIAL_POOL_IDLE_NS    (2000000000ULL)
#define ARTERIAL_SPIN_ITERS      500u
#define ARTERIAL_MUTEX_SPIN_ITERS 100u

#if defined(__x86_64__) || defined(_M_X64)
#define ARTERIAL_CPU_PAUSE() __builtin_ia32_pause()
#else
#define ARTERIAL_CPU_PAUSE() ((void)0)
#endif

// Symbol layout constants (must match src/object.blood & src/standard.blood & src/heap.blood).
#define ARTERIAL_TAG_SYMBOL      3ULL
#define ARTERIAL_TAG_OBJECT      7ULL
#define ARTERIAL_TAG_HEADER      15ULL
#define ARTERIAL_KIND_SYMBOL     1ULL
#define ARTERIAL_KIND_BYTES      2ULL
#define ARTERIAL_SYMBOL_NAME     8ULL
#define ARTERIAL_SYMBOL_FUNCTION 16ULL
#define ARTERIAL_SYMBOL_MACRO    24ULL
#define ARTERIAL_SYMBOL_FLAGS    32ULL
#define ARTERIAL_SYMBOL_VALUE    40ULL
#define ARTERIAL_SYMBOL_VALUES   5ULL
#define ARTERIAL_SYMBOL_BYTES    268435456ULL
#define ARTERIAL_SYM_CHUNK_BYTES (64ULL * 1024ULL * 1024ULL)
#define ARTERIAL_KEYWORD_FLAG    8ULL
#define ARTERIAL_INTERNAL_FLAG   16ULL
#define ARTERIAL_PACKAGE_SHIFT   28ULL
#define ARTERIAL_EXPORTED_BIT    1ULL
#define ARTERIAL_COMMON_LISP_PKG 1ULL
#define ARTERIAL_KEYWORD_PKG     3ULL
#define ARTERIAL_INTERNAL_PKG    4ULL
#define ARTERIAL_ARTERIAL_PKG    5ULL

// Blood entry point called on each spawned pthread.
extern uint64_t arterial_thread_entry(uint64_t thread_ptr);

typedef struct ArterialSegment {
    uint64_t rsp;
    uint64_t rbp;
    uint64_t top;
} ArterialSegment;

typedef struct ArterialLock {
    pthread_mutex_t mutex;
    _Atomic uint64_t owner_tid;
    uint64_t recursion_count;
    uint32_t is_recursive;
    uint64_t id;
    uint64_t name_len;
    char name[ARTERIAL_NAME_CAP];
} ArterialLock;

typedef struct ArterialCv {
    pthread_cond_t cond;
    uint64_t id;
    uint64_t name_len;
    char name[ARTERIAL_NAME_CAP];
} ArterialCv;

typedef struct ArterialFinalizer {
    uint64_t object;
    uint64_t function;
} ArterialFinalizer;

typedef struct ArterialPkgAlias {
    char *name;
    uint64_t len;
    uint64_t obj;
} ArterialPkgAlias;

typedef struct ArterialPendingSym {
    uint64_t pkg_idx;
    uint64_t sym;
    uint64_t entry_bits;
} ArterialPendingSym;

typedef struct ArterialSymEntry {
    char *name;
    uint64_t len;
    uint64_t hash;
    uint64_t sym;
    uint32_t exported;
    uint32_t used;
} ArterialSymEntry;

// Overflow non-moving symbol arena chunk (chunk 0 lives in execmem data before code).
typedef struct {
    uint64_t base;
    uint64_t used;
    uint64_t cap;
    uint64_t base_num;
} ArterialSymChunk;

typedef struct ArterialPkgMeta {
    char *name;
    uint64_t name_len;
    uint64_t *uses;
    uint64_t uses_len;
    uint32_t is_deleted;
    ArterialSymEntry *syms;
    uint64_t syms_len;
    uint64_t syms_cap;
} ArterialPkgMeta;

typedef struct ArterialCondType {
    uint64_t name;
    uint64_t parent;
    uint32_t is_condition;
    uint32_t is_gone;
    uint64_t defaults;
    uint64_t report;
    uint64_t *slots;
    uint64_t slots_len;
    uint64_t *ancestors;
    uint64_t ancestors_len;
    uint64_t *plan;
    uint64_t plan_len;
    uint64_t *own_inits;
    uint64_t own_inits_len;
} ArterialCondType;

typedef struct ArterialShared ArterialShared;
typedef struct ArterialPoolWorker ArterialPoolWorker;

typedef struct ArterialThread {
    ArterialShared *shared;
    uint64_t ctx;
    uint64_t ctx_size;
    uint64_t stack_base;
    uint64_t stack_end;
    uint64_t *tls;
    uint64_t tls_cap;
    pthread_t tid;
    uint64_t thread_id;

    _Atomic uint32_t state;
    _Atomic uint32_t alive;
    _Atomic uint32_t finished;
    uint32_t joined;
    uint32_t freed;
    uint32_t resources_freed;
    uint32_t join_waiters;
    uint32_t waiting;
    uint32_t is_main;
    uint32_t is_pooled;

    // GC-traced per-thread roots.
    uint64_t entry_fn;
    uint64_t result;
    uint64_t result_count;
    uint64_t results[ARTERIAL_MAX_VALUES];
    uint64_t exit_condition;
    uint64_t thread_obj;
    uint64_t error_code;
    uint64_t error_msg_len;
    char error_msg[ARTERIAL_ERR_MSG_CAP];

    // Worker-side held roots & saved stack segments for nested entries.
    uint64_t *held_base;
    uint64_t held_len;
    uint64_t held_cap;
    ArterialSegment segments[ARTERIAL_SEG_CAP];
    uint64_t seg_len;

    // For main thread to expose its Blood-owned held Vec pointer during STW GC.
    uint64_t main_held_ptr;
    uint64_t main_held_len;

    uint64_t name_len;
    char name[ARTERIAL_NAME_CAP];

    struct ArterialThread *next;
    struct ArterialThread *prev;
} ArterialThread;

// Offsets inside ctx block, populated from Blood via arterial_shared_set_ctx_layout.
typedef struct CtxLayout {
    uint64_t ctx_alloc;
    uint64_t ctx_heap_limit;
    uint64_t ctx_tlab_end;
    uint64_t ctx_stack_limit;
    uint64_t ctx_stack_top;
    uint64_t ctx_nil;
    uint64_t ctx_t;
    uint64_t ctx_undefined;
    uint64_t ctx_collections;
    uint64_t ctx_tls;
    uint64_t ctx_tls_next;
    uint64_t ctx_safepoint;
    uint64_t ctx_safepoint_stub;
    uint64_t ctx_bind_slow;
    uint64_t ctx_shared;
    uint64_t ctx_thread;
    uint64_t ctx_raise;
    uint64_t ctx_room;
    uint64_t ctx_room_sized;
    uint64_t ctx_ask;
    uint64_t ctx_calculate;
    uint64_t ctx_call_check;
    uint64_t ctx_unwind;
    uint64_t ctx_throw;
    uint64_t ctx_undo;
    uint64_t ctx_exits;
    uint64_t ctx_more_exits;
    uint64_t ctx_bytes_total;
    uint64_t parents_offset;
    uint64_t max_structures;
    uint64_t near_exits;
    uint64_t far_exits;
} CtxLayout;

struct ArterialPoolWorker {
    pthread_t tid;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    uint64_t ctx;
    uint64_t ctx_size;
    uint64_t stack_base;
    uint64_t stack_end;
    uint64_t *tls;
    uint64_t *held_base;
    ArterialThread *active_thread;
    uint32_t shutdown;
    uint32_t has_job;
    ArterialShared *shared;
    struct ArterialPoolWorker *next_idle;
};

struct ArterialShared {
    // Heap geometry (guarded by gc_mutex during GC; bump is atomic for TLAB refills).
    uint64_t heap;
    uint64_t heap_end;
    uint64_t space_bytes;
    uint64_t spare;
    uint64_t reserved_end;
    // Isolate bump on its own cache line so concurrent TLAB refills do not false-share
    // read-mostly heap geometry (heap, heap_end, collect_at, stress).
    _Alignas(64) _Atomic uint64_t bump;
    _Alignas(64) uint64_t collect_at;
    uint64_t kept_end;
    uint64_t stress;

    // Collection counters.
    _Atomic uint64_t collections;
    uint64_t bytes_copied;
    uint64_t allocated;
    _Atomic uint64_t gc_epoch;

    // Shared non-moving spaces & bump offsets (guarded by meta_mutex).
    uint64_t symbol_space;
    uint64_t symbol_bytes_used;
    uint64_t symbol_count;
    uint64_t symbol_free_head;
    uint64_t los_head;
    uint64_t los_bytes;
    uint64_t los_count;
    uint64_t los_collect_at;
    ArterialSymChunk *sym_chunks;
    uint64_t sym_chunks_len;
    uint64_t sym_chunks_cap;
    uint64_t sym_next_base_num;
    uint64_t constants;
    _Atomic uint64_t gensyms;

    // Shared well-known runtime values & symbols.
    uint64_t nil;
    uint64_t t;
    uint64_t undefined;
    uint64_t removed;
    uint64_t package_sym;
    uint64_t quote;
    uint64_t eval;
    uint64_t declare;
    uint64_t handlers;
    uint64_t restarts;
    uint64_t diagnostic_tag;
    uint64_t float_format;
    uint64_t reporting;
    uint64_t around;
    uint64_t formatting;
    uint64_t types;
    uint64_t standard_text;
    uint64_t reading;
    uint64_t stopped_at;
    uint64_t macro_error;
    uint64_t macro_failing;
    uint64_t symbol_macros;
    uint64_t hook;
    uint64_t funcall;
    uint64_t hooked;

    // Compiled stub addresses (copied into each worker ctx).
    uint64_t enter_at;
    uint64_t enter_closure_at;
    uint64_t enter_callback_at;
    uint64_t resume_at;
    uint64_t unwind_at;
    uint64_t go_on_at;
    uint64_t stop_at;
    uint64_t begin_at;
    uint64_t expand_at;
    uint64_t finalize_at;
    uint64_t raise_at;
    uint64_t room_at;
    uint64_t room_sized_at;
    uint64_t ask_at;
    uint64_t calculate_at;
    uint64_t call_check_at;
    uint64_t safepoint_at;
    uint64_t bind_slow_at;
    uint64_t main_ctx;

    // Dynamic binding TLS index allocator (1..ARTERIAL_MAX_TLS_SLOTS-1).
    // Aligned to 8 bytes so x86-64 `lock xadd` in bind_slow_stub works directly.
    _Atomic uint64_t tls_next_index;

    // Multi-threading flag (0 until first make-thread).
    _Atomic uint32_t multi_threaded;

    // STW GC coordinator state.
    pthread_mutex_t gc_mutex;
    pthread_cond_t gc_parked_cond;
    pthread_cond_t gc_resume_cond;
    pthread_cond_t thread_done_cond;
    _Atomic uint32_t safepoint_requested;
    _Atomic uint32_t gc_active;
    _Atomic uint32_t gc_coord_sleeping;
    uint32_t gc_resume_waiters;
    uint32_t join_sleeping_count;
    uint32_t gc_in_progress;

    // Reusable idle OS-thread pool (leaf mutex; never acquire gc_mutex while holding pool_mutex).
    pthread_mutex_t pool_mutex;
    ArterialPoolWorker *idle_pool_head;
    uint32_t idle_pool_count;
    uint32_t pool_shutting_down;
    struct ArterialShared *shared_next;

    // Metadata & IO mutexes.
    pthread_mutex_t meta_mutex;
    pthread_mutex_t io_mutex;

    // Thread registry (guarded by gc_mutex).
    // Thread IDs pack (generation << 12) | slot where 1 <= slot < ARTERIAL_MAX_THREADS.
    // Once a thread exits and is joined (with zero remaining join waiters), its descriptor
    // is unlinked/freed and its slot is returned to free_slots with an incremented generation
    // so stale joined handles never alias newly spawned threads.
    ArterialThread *threads_head;
    ArterialThread *threads_tail;
    ArterialThread *threads_by_id[ARTERIAL_MAX_THREADS];
    uint64_t slot_gen[ARTERIAL_MAX_THREADS];
    uint32_t free_slots[ARTERIAL_MAX_THREADS];
    uint32_t free_head;
    uint32_t free_tail;
    uint32_t free_count;
    uint32_t next_fresh_slot;
    uint64_t num_live_threads;
    _Atomic uint64_t reclaimed_threads;

    // Lock & CV tables (guarded by meta_mutex).
    ArterialLock *locks[ARTERIAL_MAX_LOCKS];
    uint64_t next_lock_id;
    ArterialCv *cvs[ARTERIAL_MAX_CVS];
    uint64_t next_cv_id;

    // Cached net keywords (non-moving symbols, safe to read on worker threads without rt.packages).
    uint64_t net_error_kw;
    uint64_t timeout_kw;

    // Shared finalizer & pending-finalizer tables (guarded by meta_mutex; exclusive under STW GC).
    ArterialFinalizer *finalizers;
    uint64_t fin_len;
    uint64_t fin_cap;
    uint64_t *pending_finalizers;
    uint64_t pending_fin_len;
    uint64_t pending_fin_cap;

    // Non-moving package object pointers indexed by package number (guarded by meta_mutex).
    uint64_t *pkg_objects;
    uint64_t pkg_cap;
    ArterialPkgMeta *pkg_meta;
    uint64_t kw_internal;
    uint64_t kw_external;
    uint64_t kw_inherited;
    ArterialPkgAlias *pkg_aliases;
    uint64_t pkg_alias_len;
    uint64_t pkg_alias_cap;

    // Pending worker-created symbols to be drained into main's rt.packages[p].names (guarded by meta_mutex).
    ArterialPendingSym *pending_syms;
    _Atomic uint64_t pending_syms_len;
    uint64_t pending_syms_cap;

    // Shared read-only condition/structure metadata mirror (guarded by meta_mutex).
    ArterialCondType *cond_types;
    uint64_t cond_types_len;
    uint64_t cond_types_cap;
    uint64_t cond_base;
    uint64_t cond_prog_error_text;
    uint64_t cond_unbound_sym;
    uint64_t cond_unknown_sym;

    // Cached ctx field layout.
    CtxLayout layout;
};

static inline uint64_t ctx_read(uint64_t ctx, uint64_t off) {
    uint64_t v;
    memcpy(&v, (const void *)(uintptr_t)(ctx + off), sizeof(v));
    return v;
}

static inline void ctx_write(uint64_t ctx, uint64_t off, uint64_t v) {
    memcpy((void *)(uintptr_t)(ctx + off), &v, sizeof(v));
}

static void *map_anon(uint64_t len) {
    void *p = mmap(NULL, (size_t)len, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    return (p == MAP_FAILED) ? NULL : p;
}

static uint64_t *alloc_tls_array(void) {
    uint64_t bytes = ARTERIAL_MAX_TLS_SLOTS * sizeof(uint64_t);
    uint64_t *tls = (uint64_t *)map_anon(bytes);
    if (!tls) return NULL;
    // Initialize every slot to NO_TLS_BINDING (11).
    for (uint64_t i = 0; i < ARTERIAL_MAX_TLS_SLOTS; i++) {
        tls[i] = ARTERIAL_NO_TLS_BINDING;
    }
    return tls;
}

static void copy_name(char *dst, uint64_t *len_out, uint64_t src_ptr, uint64_t src_len) {
    if (src_len >= ARTERIAL_NAME_CAP) src_len = ARTERIAL_NAME_CAP - 1;
    if (src_ptr && src_len > 0) {
        memcpy(dst, (const void *)(uintptr_t)src_ptr, (size_t)src_len);
    }
    dst[src_len] = '\0';
    *len_out = src_len;
}

static void arterial_timespec_add_ns(struct timespec *ts, uint64_t timeout_ns);

static inline void gc_mutex_lock_spin(pthread_mutex_t *m) {
    for (uint32_t i = 0; i < ARTERIAL_MUTEX_SPIN_ITERS; i++) {
        if (pthread_mutex_trylock(m) == 0) return;
        ARTERIAL_CPU_PAUSE();
    }
    pthread_mutex_lock(m);
}

static uint64_t count_unparked_others_locked(ArterialShared *s, ArterialThread *self) {
    uint64_t count = 0;
    for (ArterialThread *t = s->threads_head; t != NULL; t = t->next) {
        if (t == self) continue;
        uint32_t st = atomic_load_explicit(&t->state, memory_order_seq_cst);
        if (st == ARTERIAL_STATE_RUNNING) count++;
    }
    return count;
}

static void mark_all_safepoints_locked(ArterialShared *s, uint32_t val) {
    for (ArterialThread *t = s->threads_head; t != NULL; t = t->next) {
        uint32_t st = atomic_load_explicit(&t->state, memory_order_relaxed);
        if (st == ARTERIAL_STATE_EXITED) continue;
        _Atomic uint64_t *sp = (_Atomic uint64_t *)(uintptr_t)(t->ctx + s->layout.ctx_safepoint);
        atomic_store_explicit(sp, (uint64_t)val, memory_order_release);
        if (val != 0) {
            // Force next allocation fast-path in Lisp code to trap into room_stub.
            _Atomic uint64_t *hl = (_Atomic uint64_t *)(uintptr_t)(t->ctx + s->layout.ctx_heap_limit);
            atomic_store_explicit(hl, 0ULL, memory_order_seq_cst);
        }
    }
}

static void reset_all_tlabs_locked(ArterialShared *s, uint64_t epoch) {
    for (ArterialThread *t = s->threads_head; t != NULL; t = t->next) {
        uint32_t st = atomic_load_explicit(&t->state, memory_order_relaxed);
        if (st == ARTERIAL_STATE_EXITED) continue;
        ctx_write(t->ctx, s->layout.ctx_alloc, 0);
        _Atomic uint64_t *hl = (_Atomic uint64_t *)(uintptr_t)(t->ctx + s->layout.ctx_heap_limit);
        atomic_store_explicit(hl, 0ULL, memory_order_release);
        ctx_write(t->ctx, s->layout.ctx_tlab_end, 0);
        ctx_write(t->ctx, s->layout.ctx_collections, epoch * 2ULL);
        _Atomic uint64_t *sp = (_Atomic uint64_t *)(uintptr_t)(t->ctx + s->layout.ctx_safepoint);
        atomic_store_explicit(sp, 0ULL, memory_order_release);
    }
}

static void destroy_pool_worker(ArterialPoolWorker *w) {
    if (!w) return;
    if (w->stack_base) munmap((void *)(uintptr_t)w->stack_base, (size_t)ARTERIAL_WORKER_STACK);
    if (w->ctx && w->ctx_size) munmap((void *)(uintptr_t)w->ctx, (size_t)w->ctx_size);
    if (w->tls) munmap(w->tls, (size_t)(ARTERIAL_MAX_TLS_SLOTS * sizeof(uint64_t)));
    if (w->held_base) munmap(w->held_base, (size_t)(ARTERIAL_HELD_CAP * sizeof(uint64_t)));
    pthread_cond_destroy(&w->cond);
    pthread_mutex_destroy(&w->mutex);
    free(w);
}

static int unlink_idle_worker_locked(ArterialShared *s, ArterialPoolWorker *target) {
    ArterialPoolWorker **pp = &s->idle_pool_head;
    while (*pp) {
        if (*pp == target) {
            *pp = target->next_idle;
            target->next_idle = NULL;
            if (s->idle_pool_count > 0) s->idle_pool_count--;
            return 1;
        }
        pp = &(*pp)->next_idle;
    }
    return 0;
}

static void drain_idle_pool(ArterialShared *s, int mark_shutting_down) {
    while (1) {
        pthread_mutex_lock(&s->pool_mutex);
        if (mark_shutting_down) s->pool_shutting_down = 1;
        ArterialPoolWorker *w = s->idle_pool_head;
        if (w) {
            s->idle_pool_head = w->next_idle;
            w->next_idle = NULL;
            if (s->idle_pool_count > 0) s->idle_pool_count--;
        }
        pthread_mutex_unlock(&s->pool_mutex);
        if (!w) break;

        pthread_mutex_lock(&w->mutex);
        w->shutdown = 1;
        pthread_cond_signal(&w->cond);
        pthread_mutex_unlock(&w->mutex);
        pthread_join(w->tid, NULL);
        destroy_pool_worker(w);
    }
}

static pthread_mutex_t g_shared_list_mutex = PTHREAD_MUTEX_INITIALIZER;
static ArterialShared *g_shared_list_head = NULL;
static pthread_once_t g_atexit_once = PTHREAD_ONCE_INIT;

static void arterial_pool_shutdown_all(void) {
    pthread_mutex_lock(&g_shared_list_mutex);
    ArterialShared *s = g_shared_list_head;
    g_shared_list_head = NULL;
    pthread_mutex_unlock(&g_shared_list_mutex);
    while (s) {
        ArterialShared *next = s->shared_next;
        s->shared_next = NULL;
        drain_idle_pool(s, 1);
        s = next;
    }
}

static void register_pool_atexit(void) {
    atexit(arterial_pool_shutdown_all);
}

static void *pool_worker_trampoline(void *arg) {
    ArterialPoolWorker *w = (ArterialPoolWorker *)arg;
    ArterialShared *s = w->shared;
    ArterialThread *t = w->active_thread;
    w->tid = pthread_self();

    while (1) {
        (void)arterial_thread_entry((uint64_t)(uintptr_t)t);

        // Return to idle pool ONLY after arterial_thread_entry has completely returned
        // so the C stack frame is clean and no stale pointers remain active.
        pthread_mutex_lock(&s->pool_mutex);
        if (s->pool_shutting_down || s->idle_pool_count >= ARTERIAL_POOL_CAP) {
            pthread_mutex_unlock(&s->pool_mutex);
            pthread_detach(pthread_self());
            destroy_pool_worker(w);
            return NULL;
        }
        pthread_mutex_lock(&w->mutex);
        w->active_thread = NULL;
        w->has_job = 0;
        w->next_idle = s->idle_pool_head;
        s->idle_pool_head = w;
        s->idle_pool_count++;
        pthread_mutex_unlock(&s->pool_mutex);

        while (!w->has_job && !w->shutdown) {
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            arterial_timespec_add_ns(&ts, ARTERIAL_POOL_IDLE_NS);
            int rc = pthread_cond_timedwait(&w->cond, &w->mutex, &ts);
            if (rc == ETIMEDOUT && !w->has_job && !w->shutdown) {
                pthread_mutex_unlock(&w->mutex);
                pthread_mutex_lock(&s->pool_mutex);
                pthread_mutex_lock(&w->mutex);
                if (!w->has_job && !w->shutdown && unlink_idle_worker_locked(s, w)) {
                    pthread_mutex_unlock(&w->mutex);
                    pthread_mutex_unlock(&s->pool_mutex);
                    pthread_detach(pthread_self());
                    destroy_pool_worker(w);
                    return NULL;
                }
                pthread_mutex_unlock(&s->pool_mutex);
            }
        }
        if (w->shutdown) {
            pthread_mutex_unlock(&w->mutex);
            // Caller (drain_idle_pool) owns pthread_join and destroy_pool_worker(w).
            return NULL;
        }
        t = w->active_thread;
        pthread_mutex_unlock(&w->mutex);
    }
}

// =========================================================================
// Shared state creation & setup
// =========================================================================

uint64_t arterial_shared_new(uint64_t heap, uint64_t heap_end, uint64_t space_bytes,
                             uint64_t spare, uint64_t reserved_end, uint64_t collect_at,
                             uint64_t kept_end, uint64_t stress, uint64_t symbol_space) {
    ArterialShared *s = (ArterialShared *)map_anon(sizeof(ArterialShared));
    if (!s) return 0;

    s->heap = heap;
    s->heap_end = heap_end;
    s->space_bytes = space_bytes;
    s->spare = spare;
    s->reserved_end = reserved_end;
    atomic_init(&s->bump, heap);
    s->collect_at = collect_at;
    s->kept_end = kept_end;
    s->stress = stress;

    atomic_init(&s->collections, 0);
    s->bytes_copied = 0;
    s->allocated = 0;
    atomic_init(&s->gc_epoch, 0);

    s->symbol_space = symbol_space;
    s->symbol_bytes_used = 0;
    s->symbol_count = 0;
    s->symbol_free_head = 0;
    s->los_head = 0;
    s->los_bytes = 0;
    s->los_count = 0;
    s->los_collect_at = 67108864ULL;
    s->sym_chunks = NULL;
    s->sym_chunks_len = 0;
    s->sym_chunks_cap = 0;
    s->sym_next_base_num = ARTERIAL_SYMBOL_BYTES / 16ULL;
    s->constants = 0;
    atomic_init(&s->gensyms, 1);

    // Slot 0 means "no TLS index assigned yet". Start at 1.
    atomic_init(&s->tls_next_index, 1);
    atomic_init(&s->multi_threaded, 0);

    pthread_mutex_init(&s->gc_mutex, NULL);
    pthread_cond_init(&s->gc_parked_cond, NULL);
    pthread_cond_init(&s->gc_resume_cond, NULL);
    pthread_cond_init(&s->thread_done_cond, NULL);
    atomic_init(&s->safepoint_requested, 0);
    atomic_init(&s->gc_active, 0);
    atomic_init(&s->gc_coord_sleeping, 0);
    s->gc_resume_waiters = 0;
    s->join_sleeping_count = 0;
    s->gc_in_progress = 0;

    pthread_mutex_init(&s->pool_mutex, NULL);
    s->idle_pool_head = NULL;
    s->idle_pool_count = 0;
    s->pool_shutting_down = 0;
    s->shared_next = NULL;

    pthread_once(&g_atexit_once, register_pool_atexit);
    pthread_mutex_lock(&g_shared_list_mutex);
    s->shared_next = g_shared_list_head;
    g_shared_list_head = s;
    pthread_mutex_unlock(&g_shared_list_mutex);

    pthread_mutex_init(&s->meta_mutex, NULL);
    pthread_mutex_init(&s->io_mutex, NULL);

    s->threads_head = NULL;
    s->threads_tail = NULL;
    s->next_fresh_slot = 1u;
    s->free_head = 0u;
    s->free_tail = 0u;
    s->free_count = 0u;
    s->num_live_threads = 0;
    atomic_init(&s->reclaimed_threads, 0);
    s->next_lock_id = 1;
    s->next_cv_id = 1;

    return (uint64_t)(uintptr_t)s;
}

void arterial_shared_destroy(uint64_t sp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    if (!s) return;
    pthread_mutex_lock(&g_shared_list_mutex);
    ArterialShared **pp = &g_shared_list_head;
    while (*pp) {
        if (*pp == s) {
            *pp = s->shared_next;
            s->shared_next = NULL;
            break;
        }
        pp = &(*pp)->shared_next;
    }
    pthread_mutex_unlock(&g_shared_list_mutex);
    drain_idle_pool(s, 1);
}

void arterial_shared_set_layout_a(uint64_t sp, uint64_t ctx_alloc, uint64_t ctx_heap_limit,
                                  uint64_t ctx_stack_limit, uint64_t ctx_stack_top,
                                  uint64_t ctx_nil, uint64_t ctx_t, uint64_t ctx_undefined,
                                  uint64_t ctx_collections, uint64_t ctx_tls,
                                  uint64_t ctx_tls_next, uint64_t ctx_safepoint, uint64_t ctx_tlab_end) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    s->layout.ctx_alloc = ctx_alloc;
    s->layout.ctx_heap_limit = ctx_heap_limit;
    s->layout.ctx_tlab_end = ctx_tlab_end;
    s->layout.ctx_stack_limit = ctx_stack_limit;
    s->layout.ctx_stack_top = ctx_stack_top;
    s->layout.ctx_nil = ctx_nil;
    s->layout.ctx_t = ctx_t;
    s->layout.ctx_undefined = ctx_undefined;
    s->layout.ctx_collections = ctx_collections;
    s->layout.ctx_tls = ctx_tls;
    s->layout.ctx_tls_next = ctx_tls_next;
    s->layout.ctx_safepoint = ctx_safepoint;
}

void arterial_shared_set_layout_b(uint64_t sp, uint64_t ctx_safepoint_stub, uint64_t ctx_bind_slow,
                                  uint64_t ctx_shared, uint64_t ctx_thread,
                                  uint64_t ctx_raise, uint64_t ctx_room, uint64_t ctx_room_sized,
                                  uint64_t ctx_ask, uint64_t ctx_calculate, uint64_t ctx_call_check) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    s->layout.ctx_safepoint_stub = ctx_safepoint_stub;
    s->layout.ctx_bind_slow = ctx_bind_slow;
    s->layout.ctx_shared = ctx_shared;
    s->layout.ctx_thread = ctx_thread;
    s->layout.ctx_raise = ctx_raise;
    s->layout.ctx_room = ctx_room;
    s->layout.ctx_room_sized = ctx_room_sized;
    s->layout.ctx_ask = ctx_ask;
    s->layout.ctx_calculate = ctx_calculate;
    s->layout.ctx_call_check = ctx_call_check;
}

void arterial_shared_set_layout_c(uint64_t sp, uint64_t ctx_unwind, uint64_t ctx_throw,
                                  uint64_t ctx_undo, uint64_t ctx_exits, uint64_t ctx_more_exits,
                                  uint64_t ctx_bytes_total, uint64_t parents_offset,
                                  uint64_t max_structures, uint64_t near_exits, uint64_t far_exits) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    s->layout.ctx_unwind = ctx_unwind;
    s->layout.ctx_throw = ctx_throw;
    s->layout.ctx_undo = ctx_undo;
    s->layout.ctx_exits = ctx_exits;
    s->layout.ctx_more_exits = ctx_more_exits;
    s->layout.ctx_bytes_total = ctx_bytes_total;
    s->layout.parents_offset = parents_offset;
    s->layout.max_structures = max_structures;
    s->layout.near_exits = near_exits;
    s->layout.far_exits = far_exits;
}

void arterial_shared_set_stubs(uint64_t sp, uint64_t enter_at, uint64_t resume_at,
                               uint64_t unwind_at, uint64_t go_on_at, uint64_t stop_at,
                               uint64_t begin_at, uint64_t expand_at, uint64_t finalize_at,
                               uint64_t safepoint_at, uint64_t bind_slow_at) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    s->enter_at = enter_at;
    s->resume_at = resume_at;
    s->unwind_at = unwind_at;
    s->go_on_at = go_on_at;
    s->stop_at = stop_at;
    s->begin_at = begin_at;
    s->expand_at = expand_at;
    s->finalize_at = finalize_at;
    s->safepoint_at = safepoint_at;
    s->bind_slow_at = bind_slow_at;
}

void arterial_shared_set_symbols(uint64_t sp, uint64_t nil_v, uint64_t t_v,
                                 uint64_t undefined_v, uint64_t removed_v,
                                 uint64_t package_sym, uint64_t handlers,
                                 uint64_t restarts, uint64_t formatting,
                                 uint64_t standard_text, uint64_t main_ctx) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    s->nil = nil_v;
    s->t = t_v;
    s->undefined = undefined_v;
    s->removed = removed_v;
    s->package_sym = package_sym;
    s->handlers = handlers;
    s->restarts = restarts;
    s->formatting = formatting;
    s->standard_text = standard_text;
    s->main_ctx = main_ctx;
}

uint64_t arterial_shared_tls_next_addr(uint64_t sp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    return (uint64_t)(uintptr_t)&s->tls_next_index;
}

uint64_t arterial_shared_field_addr(uint64_t sp, uint64_t which) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    switch (which) {
        case 14: return (uint64_t)(uintptr_t)&s->symbol_bytes_used;
        case 15: return (uint64_t)(uintptr_t)&s->symbol_count;
        case 16: return (uint64_t)(uintptr_t)&s->constants;
        case 39: return (uint64_t)(uintptr_t)&s->symbol_free_head;
        case 40: return (uint64_t)(uintptr_t)&s->sym_chunks;
        case 41: return (uint64_t)(uintptr_t)&s->sym_chunks_len;
        case 43: return (uint64_t)(uintptr_t)&s->los_head;
        case 44: return (uint64_t)(uintptr_t)&s->los_bytes;
        case 45: return (uint64_t)(uintptr_t)&s->los_count;
        case 46: return (uint64_t)(uintptr_t)&s->los_collect_at;
        default: return 0;
    }
}

uint64_t arterial_shared_is_mt(uint64_t sp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    return (uint64_t)atomic_load_explicit(&s->multi_threaded, memory_order_acquire);
}

uint64_t arterial_shared_get_field(uint64_t sp, uint64_t which) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    switch (which) {
        case 0: return s->heap;
        case 1: return s->heap_end;
        case 2: return s->space_bytes;
        case 3: return s->spare;
        case 4: return s->reserved_end;
        case 5: return atomic_load_explicit(&s->bump, memory_order_acquire);
        case 6: return s->collect_at;
        case 7: return s->kept_end;
        case 8: return s->stress;
        case 9: return atomic_load_explicit(&s->collections, memory_order_acquire);
        case 10: return s->bytes_copied;
        case 11: return s->allocated;
        case 12: return atomic_load_explicit(&s->gc_epoch, memory_order_acquire);
        case 13: return s->symbol_space;
        case 14: return s->symbol_bytes_used;
        case 15: return s->symbol_count;
        case 16: return s->constants;
        case 17: return s->nil;
        case 18: return s->t;
        case 19: return s->undefined;
        case 20: return s->removed;
        case 21: return s->package_sym;
        case 22: return s->enter_at;
        case 23: return s->resume_at;
        case 24: return s->unwind_at;
        case 25: return s->go_on_at;
        case 26: return s->stop_at;
        case 27: return s->begin_at;
        case 28: return s->safepoint_at;
        case 29: return s->bind_slow_at;
        case 30: return s->main_ctx;
        case 31: return s->handlers;
        case 32: return s->restarts;
        case 33: return s->formatting;
        case 34: return s->standard_text;
        case 35: return s->enter_closure_at;
        case 36: return atomic_load_explicit(&s->reclaimed_threads, memory_order_acquire);
        case 37: return s->net_error_kw;
        case 38: return s->timeout_kw;
        case 39: return s->symbol_free_head;
        case 42: return s->enter_callback_at;
        case 43: return s->los_head;
        case 44: return s->los_bytes;
        case 45: return s->los_count;
        case 46: return s->los_collect_at;
        default: return 0;
    }
}

void arterial_shared_set_field(uint64_t sp, uint64_t which, uint64_t val) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    switch (which) {
        case 0: s->heap = val; break;
        case 1: s->heap_end = val; break;
        case 2: s->space_bytes = val; break;
        case 3: s->spare = val; break;
        case 4: s->reserved_end = val; break;
        case 5: atomic_store_explicit(&s->bump, val, memory_order_release); break;
        case 6: s->collect_at = val; break;
        case 7: s->kept_end = val; break;
        case 8: s->stress = val; break;
        case 9: atomic_store_explicit(&s->collections, val, memory_order_release); break;
        case 10: s->bytes_copied = val; break;
        case 11: s->allocated = val; break;
        case 12: atomic_store_explicit(&s->gc_epoch, val, memory_order_release); break;
        case 14: s->symbol_bytes_used = val; break;
        case 15: s->symbol_count = val; break;
        case 16: s->constants = val; break;
        case 35: s->enter_closure_at = val; break;
        case 37: s->net_error_kw = val; break;
        case 38: s->timeout_kw = val; break;
        case 39: s->symbol_free_head = val; break;
        case 42: s->enter_callback_at = val; break;
        case 43: s->los_head = val; break;
        case 44: s->los_bytes = val; break;
        case 45: s->los_count = val; break;
        case 46: s->los_collect_at = val; break;
        default: break;
    }
}

// =========================================================================
// Mutexes for metadata & I/O
// =========================================================================

void arterial_meta_lock(uint64_t sp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
}

void arterial_meta_unlock(uint64_t sp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_unlock(&s->meta_mutex);
}

void arterial_io_lock(uint64_t sp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->io_mutex);
}

void arterial_io_unlock(uint64_t sp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_unlock(&s->io_mutex);
}

// =========================================================================
// Per-thread TLS dynamic bindings
// =========================================================================

uint64_t arterial_tls_ensure_index(uint64_t sp, uint64_t sym_flags_addr, uint64_t tls_shift) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    _Atomic uint64_t *fp = (_Atomic uint64_t *)(uintptr_t)sym_flags_addr;
    uint64_t old = atomic_load_explicit(fp, memory_order_acquire);
    uint64_t idx = (old >> tls_shift) & 0xffffULL;
    if (idx != 0) return idx;

    // Atomically allocate a new index.
    uint64_t mine = atomic_fetch_add_explicit(&s->tls_next_index, 1ULL, memory_order_acq_rel);
    if (mine >= ARTERIAL_MAX_TLS_SLOTS) {
        return 0; // caller refuses cleanly
    }
    while (1) {
        idx = (old >> tls_shift) & 0xffffULL;
        if (idx != 0) return idx;
        uint64_t desired = old | (mine << tls_shift);
        if (atomic_compare_exchange_weak_explicit(fp, &old, desired,
                                                  memory_order_acq_rel, memory_order_acquire)) {
            return mine;
        }
    }
}

uint64_t arterial_tls_get(uint64_t tp, uint64_t idx) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    if (!t || idx == 0 || idx >= t->tls_cap) return ARTERIAL_NO_TLS_BINDING;
    return t->tls[idx];
}

void arterial_tls_set(uint64_t tp, uint64_t idx, uint64_t val) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    if (!t || idx == 0 || idx >= t->tls_cap) return;
    t->tls[idx] = val;
}

uint64_t arterial_tls_base(uint64_t tp) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    return (uint64_t)(uintptr_t)t->tls;
}

// =========================================================================
// Thread registration, spawning, joining, inspection
// =========================================================================

static inline uint64_t thread_slot(uint64_t tid) {
    return tid & (ARTERIAL_MAX_THREADS - 1ULL);
}

static ArterialThread *lookup_thread_locked(ArterialShared *s, uint64_t tid) {
    if (tid == 0) return NULL;
    uint64_t slot = thread_slot(tid);
    if (slot == 0) return NULL;
    ArterialThread *t = s->threads_by_id[slot];
    if (!t || t->thread_id != tid) return NULL;
    return t;
}

static uint64_t alloc_thread_slot_locked(ArterialShared *s) {
    uint32_t slot = 0;
    if (s->free_count > 0) {
        slot = s->free_slots[s->free_head];
        s->free_head = (s->free_head + 1u) & (uint32_t)(ARTERIAL_MAX_THREADS - 1u);
        s->free_count--;
    } else if (s->next_fresh_slot < ARTERIAL_MAX_THREADS) {
        slot = s->next_fresh_slot++;
    } else {
        return 0;
    }
    uint64_t gen = s->slot_gen[slot];
    return (gen << 12) | (uint64_t)slot;
}

static void recycle_thread_slot_locked(ArterialShared *s, uint64_t tid) {
    uint32_t slot = (uint32_t)thread_slot(tid);
    if (slot == 0 || slot >= ARTERIAL_MAX_THREADS) return;
    s->threads_by_id[slot] = NULL;
    s->slot_gen[slot]++;
    // Retire slot on the practically impossible 50-bit fixnum generation wrap.
    if ((s->slot_gen[slot] & ((1ULL << 50) - 1ULL)) == 0) return;
    s->free_slots[s->free_tail] = slot;
    s->free_tail = (s->free_tail + 1u) & (uint32_t)(ARTERIAL_MAX_THREADS - 1u);
    s->free_count++;
}

static void link_thread_locked(ArterialShared *s, ArterialThread *t) {
    t->prev = s->threads_tail;
    t->next = NULL;
    if (s->threads_tail) s->threads_tail->next = t;
    else s->threads_head = t;
    s->threads_tail = t;
    uint64_t slot = thread_slot(t->thread_id);
    if (slot != 0 && slot < ARTERIAL_MAX_THREADS) {
        s->threads_by_id[slot] = t;
    }
    s->num_live_threads++;
}

static void unlink_thread_locked(ArterialShared *s, ArterialThread *t) {
    if (t->prev) t->prev->next = t->next;
    else s->threads_head = t->next;
    if (t->next) t->next->prev = t->prev;
    else s->threads_tail = t->prev;
    t->prev = NULL;
    t->next = NULL;
}

uint64_t arterial_thread_register_main(uint64_t sp, uint64_t ctx, uint64_t stack_end) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    ArterialThread *t = (ArterialThread *)map_anon(sizeof(ArterialThread));
    if (!t) return 0;
    uint64_t *tls = alloc_tls_array();
    if (!tls) return 0;
    uint64_t *held = (uint64_t *)map_anon(ARTERIAL_HELD_CAP * sizeof(uint64_t));
    if (!held) {
        munmap(tls, (size_t)(ARTERIAL_MAX_TLS_SLOTS * sizeof(uint64_t)));
        return 0;
    }

    t->shared = s;
    t->ctx = ctx;
    t->stack_base = 0;
    t->stack_end = stack_end;
    t->tls = tls;
    t->tls_cap = ARTERIAL_MAX_TLS_SLOTS;
    t->held_base = held;
    t->held_len = 0;
    t->held_cap = ARTERIAL_HELD_CAP;
    t->tid = pthread_self();
    atomic_init(&t->state, ARTERIAL_STATE_RUNNING);
    atomic_init(&t->alive, 1);
    atomic_init(&t->finished, 0);
    t->joined = 0;
    t->freed = 0;
    t->resources_freed = 0;
    t->join_waiters = 0;
    t->waiting = 0;
    t->is_main = 1;
    t->is_pooled = 0;
    t->entry_fn = s->nil;
    t->result = s->nil;
    t->result_count = 1;
    t->results[0] = s->nil;
    t->exit_condition = s->nil;
    t->thread_obj = s->nil;
    t->error_code = 0;
    t->error_msg_len = 0;
    t->error_msg[0] = '\0';
    copy_name(t->name, &t->name_len, (uint64_t)(uintptr_t)"main", 4);

    ctx_write(ctx, s->layout.ctx_tls, (uint64_t)(uintptr_t)tls);
    ctx_write(ctx, s->layout.ctx_tls_next, (uint64_t)(uintptr_t)&s->tls_next_index);
    ctx_write(ctx, s->layout.ctx_safepoint, 0);
    ctx_write(ctx, s->layout.ctx_shared, sp);
    ctx_write(ctx, s->layout.ctx_thread, (uint64_t)(uintptr_t)t);

    pthread_mutex_lock(&s->gc_mutex);
    t->thread_id = alloc_thread_slot_locked(s);
    link_thread_locked(s, t);
    pthread_mutex_unlock(&s->gc_mutex);

    return (uint64_t)(uintptr_t)t;
}

uint64_t arterial_thread_spawn(uint64_t sp, uint64_t main_thread_ptr, uint64_t main_alloc,
                               uint64_t entry_fn, uint64_t thread_obj, uint64_t name_ptr, uint64_t name_len) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    ArterialThread *main_t = (ArterialThread *)(uintptr_t)main_thread_ptr;
    (void)main_t;

    ArterialThread *t = (ArterialThread *)calloc(1, sizeof(ArterialThread));
    if (!t) return 0;

    // Try to reuse an idle pooled OS worker thread and its mmap'd ctx/stack/tls/held blocks.
    ArterialPoolWorker *w = NULL;
    pthread_mutex_lock(&s->pool_mutex);
    if (s->idle_pool_head && !s->pool_shutting_down) {
        w = s->idle_pool_head;
        s->idle_pool_head = w->next_idle;
        w->next_idle = NULL;
        if (s->idle_pool_count > 0) s->idle_pool_count--;
    }
    pthread_mutex_unlock(&s->pool_mutex);

    int reused = (w != NULL);
    uint64_t ctx_size = 0;
    uint64_t ctx = 0;
    uint64_t stack_base = 0;
    uint64_t stack_end = 0;
    uint64_t *tls = NULL;
    uint64_t *held = NULL;

    if (reused) {
        ctx = w->ctx;
        ctx_size = w->ctx_size;
        stack_base = w->stack_base;
        stack_end = w->stack_end;
        tls = w->tls;
        held = w->held_base;
        // Reset every TLS slot that could have been assigned to a prior job.
        uint64_t tls_used = atomic_load_explicit(&s->tls_next_index, memory_order_acquire);
        if (tls_used > ARTERIAL_MAX_TLS_SLOTS) tls_used = ARTERIAL_MAX_TLS_SLOTS;
        for (uint64_t i = 0; i < tls_used; i++) {
            tls[i] = ARTERIAL_NO_TLS_BINDING;
        }
    } else {
        w = (ArterialPoolWorker *)calloc(1, sizeof(ArterialPoolWorker));
        ctx_size = s->layout.parents_offset + (s->layout.max_structures + 2ULL) * 8ULL;
        void *ctx_mem = map_anon(ctx_size);
        void *stack_mem = map_anon(ARTERIAL_WORKER_STACK);
        tls = alloc_tls_array();
        held = (uint64_t *)map_anon(ARTERIAL_HELD_CAP * sizeof(uint64_t));
        if (!w || !ctx_mem || !stack_mem || !tls || !held) {
            if (ctx_mem) munmap(ctx_mem, (size_t)ctx_size);
            if (stack_mem) munmap(stack_mem, (size_t)ARTERIAL_WORKER_STACK);
            if (tls) munmap(tls, (size_t)(ARTERIAL_MAX_TLS_SLOTS * sizeof(uint64_t)));
            if (held) munmap(held, (size_t)(ARTERIAL_HELD_CAP * sizeof(uint64_t)));
            free(w);
            free(t);
            return 0;
        }
        pthread_mutex_init(&w->mutex, NULL);
        pthread_condattr_t cattr;
        pthread_condattr_init(&cattr);
        pthread_condattr_setclock(&cattr, CLOCK_MONOTONIC);
        pthread_cond_init(&w->cond, &cattr);
        pthread_condattr_destroy(&cattr);
        ctx = (uint64_t)(uintptr_t)ctx_mem;
        stack_base = (uint64_t)(uintptr_t)stack_mem;
        stack_end = stack_base + ARTERIAL_WORKER_STACK;
        w->ctx = ctx;
        w->ctx_size = ctx_size;
        w->stack_base = stack_base;
        w->stack_end = stack_end;
        w->tls = tls;
        w->held_base = held;
        w->shared = s;
        w->shutdown = 0;
        w->has_job = 1;
        w->next_idle = NULL;
    }

    t->shared = s;
    t->ctx = ctx;
    t->ctx_size = ctx_size;
    t->stack_base = stack_base;
    t->stack_end = stack_end;
    t->tls = tls;
    t->tls_cap = ARTERIAL_MAX_TLS_SLOTS;
    // Start in BLOCKED so STW GC can trace entry_fn immediately without waiting for OS thread startup.
    atomic_init(&t->state, ARTERIAL_STATE_BLOCKED);
    atomic_init(&t->alive, 1);
    atomic_init(&t->finished, 0);
    t->joined = 0;
    t->freed = 0;
    t->resources_freed = 0;
    t->join_waiters = 0;
    t->waiting = 0;
    t->is_main = 0;
    t->is_pooled = 1;
    t->entry_fn = entry_fn;
    t->result = s->nil;
    t->result_count = 1;
    t->results[0] = s->nil;
    t->exit_condition = s->nil;
    t->thread_obj = thread_obj ? thread_obj : s->nil;
    t->error_code = 0;
    t->error_msg_len = 0;
    t->error_msg[0] = '\0';
    t->held_base = held;
    t->held_len = 0;
    t->held_cap = ARTERIAL_HELD_CAP;
    t->seg_len = 0;
    copy_name(t->name, &t->name_len, name_ptr, name_len);

    // Populate dynamic worker ctx fields (static fields/stubs are already set on reused ctx).
    ctx_write(ctx, s->layout.ctx_alloc, 0);
    ctx_write(ctx, s->layout.ctx_heap_limit, 0);
    ctx_write(ctx, s->layout.ctx_tlab_end, 0);
    ctx_write(ctx, s->layout.ctx_collections, atomic_load_explicit(&s->gc_epoch, memory_order_acquire) * 2ULL);
    ctx_write(ctx, s->layout.ctx_safepoint, 0);
    ctx_write(ctx, s->layout.ctx_thread, (uint64_t)(uintptr_t)t);
    ctx_write(ctx, s->layout.ctx_stack_top, stack_end);
    if (!reused) {
        uint64_t mctx = s->main_ctx;
        ctx_write(ctx, s->layout.ctx_stack_limit, stack_base + ARTERIAL_STACK_MARGIN);
        ctx_write(ctx, s->layout.ctx_nil, s->nil);
        ctx_write(ctx, s->layout.ctx_t, s->t);
        ctx_write(ctx, s->layout.ctx_undefined, s->undefined);
        ctx_write(ctx, s->layout.ctx_tls, (uint64_t)(uintptr_t)tls);
        ctx_write(ctx, s->layout.ctx_tls_next, (uint64_t)(uintptr_t)&s->tls_next_index);
        ctx_write(ctx, s->layout.ctx_safepoint_stub, ctx_read(mctx, s->layout.ctx_safepoint_stub));
        ctx_write(ctx, s->layout.ctx_bind_slow, ctx_read(mctx, s->layout.ctx_bind_slow));
        ctx_write(ctx, s->layout.ctx_shared, sp);
        ctx_write(ctx, s->layout.ctx_raise, ctx_read(mctx, s->layout.ctx_raise));
        ctx_write(ctx, s->layout.ctx_room, ctx_read(mctx, s->layout.ctx_room));
        ctx_write(ctx, s->layout.ctx_room_sized, ctx_read(mctx, s->layout.ctx_room_sized));
        ctx_write(ctx, s->layout.ctx_ask, ctx_read(mctx, s->layout.ctx_ask));
        ctx_write(ctx, s->layout.ctx_calculate, ctx_read(mctx, s->layout.ctx_calculate));
        ctx_write(ctx, s->layout.ctx_call_check, ctx_read(mctx, s->layout.ctx_call_check));
        ctx_write(ctx, s->layout.ctx_unwind, ctx_read(mctx, s->layout.ctx_unwind));
        ctx_write(ctx, s->layout.ctx_throw, ctx_read(mctx, s->layout.ctx_throw));
        ctx_write(ctx, s->layout.ctx_undo, ctx_read(mctx, s->layout.ctx_undo));
        for (uint64_t i = 0; i < s->layout.near_exits; i++) {
            uint64_t off = s->layout.ctx_exits + i * 8ULL;
            ctx_write(ctx, off, ctx_read(mctx, off));
        }
        for (uint64_t i = 0; i < s->layout.far_exits; i++) {
            uint64_t off = s->layout.ctx_more_exits + i * 8ULL;
            ctx_write(ctx, off, ctx_read(mctx, off));
        }
    }

    gc_mutex_lock_spin(&s->gc_mutex);
    uint64_t tid_num = alloc_thread_slot_locked(s);
    if (tid_num == 0) {
        pthread_mutex_unlock(&s->gc_mutex);
        if (reused) {
            pthread_mutex_lock(&s->pool_mutex);
            if (!s->pool_shutting_down && s->idle_pool_count < ARTERIAL_POOL_CAP) {
                pthread_mutex_lock(&w->mutex);
                w->active_thread = NULL;
                w->has_job = 0;
                w->next_idle = s->idle_pool_head;
                s->idle_pool_head = w;
                s->idle_pool_count++;
                pthread_mutex_unlock(&w->mutex);
                pthread_mutex_unlock(&s->pool_mutex);
            } else {
                pthread_mutex_unlock(&s->pool_mutex);
                pthread_mutex_lock(&w->mutex);
                w->shutdown = 1;
                pthread_cond_signal(&w->cond);
                pthread_mutex_unlock(&w->mutex);
                pthread_join(w->tid, NULL);
                destroy_pool_worker(w);
            }
        } else {
            destroy_pool_worker(w);
        }
        free(t);
        return 0;
    }
    t->thread_id = tid_num;
    // Stamp the raw thread ID into the pre-allocated OPAQUE_NAMED handle (TAG_OBJECT=7, OPAQUE_ID_OFF=24)
    // BEFORE linking or waking the worker so current-thread/thread-name never races with publication.
    if (thread_obj && thread_obj != s->nil) {
        *(uint64_t *)(uintptr_t)(thread_obj - ARTERIAL_TAG_OBJECT + 24ULL) = tid_num;
    }
    if (atomic_load_explicit(&s->multi_threaded, memory_order_relaxed) == 0) {
        // Transition from single-threaded bump pointer to shared atomic TLAB bump.
        atomic_store_explicit(&s->bump, main_alloc, memory_order_release);
        atomic_store_explicit(&s->multi_threaded, 1u, memory_order_release);
    }
    link_thread_locked(s, t);
    pthread_mutex_unlock(&s->gc_mutex);

    if (reused) {
        pthread_mutex_lock(&w->mutex);
        w->active_thread = t;
        w->has_job = 1;
        pthread_cond_signal(&w->cond);
        pthread_mutex_unlock(&w->mutex);
        return tid_num;
    }

    // Spawn a fresh joinable pool worker thread; overflow/timeout threads detach themselves.
    w->active_thread = t;
    w->has_job = 1;
    pthread_t pt;
    int rc = pthread_create(&pt, NULL, pool_worker_trampoline, w);
    if (rc != 0) {
        gc_mutex_lock_spin(&s->gc_mutex);
        atomic_store_explicit(&t->state, ARTERIAL_STATE_EXITED, memory_order_release);
        atomic_store_explicit(&t->alive, 0, memory_order_release);
        atomic_store_explicit(&t->finished, 1, memory_order_release);
        t->joined = 1;
        t->freed = 1;
        t->resources_freed = 1;
        t->entry_fn = s->nil;
        t->stack_base = 0;
        t->stack_end = 0;
        t->ctx = 0;
        t->ctx_size = 0;
        t->tls = NULL;
        t->held_base = NULL;
        t->held_len = 0;
        t->seg_len = 0;
        unlink_thread_locked(s, t);
        recycle_thread_slot_locked(s, tid_num);
        if (s->num_live_threads > 0) s->num_live_threads--;
        atomic_fetch_add_explicit(&s->reclaimed_threads, 1ULL, memory_order_release);
        pthread_mutex_unlock(&s->gc_mutex);
        destroy_pool_worker(w);
        free(t);
        return 0;
    }
    // Do NOT touch `w` after pthread_create succeeds: child sets w->tid = pthread_self()
    // before it can ever publish itself to idle_pool_head, and may self-destroy on overflow.
    return tid_num;
}

void arterial_thread_finish_full(uint64_t tp, uint64_t result, uint64_t result_count,
                                 uint64_t vals_ptr, uint64_t error_code, uint64_t exit_cond,
                                 uint64_t msg_ptr, uint64_t msg_len) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    ArterialShared *s = t->shared;

    uint64_t free_stack = 0, free_ctx = 0, free_ctx_size = 0;
    uint64_t *free_tls = NULL, *free_held = NULL;

    gc_mutex_lock_spin(&s->gc_mutex);
    int is_pooled = (t->is_pooled != 0);
    t->result = result;
    uint64_t n = (result_count > ARTERIAL_MAX_VALUES) ? ARTERIAL_MAX_VALUES : result_count;
    t->result_count = n;
    if (vals_ptr && n > 0) {
        memcpy(t->results, (const void *)(uintptr_t)vals_ptr, (size_t)(n * sizeof(uint64_t)));
    } else if (n > 0) {
        t->results[0] = result;
        for (uint64_t i = 1; i < n; i++) t->results[i] = s->nil;
    }
    t->error_code = error_code;
    t->exit_condition = exit_cond ? exit_cond : s->nil;
    if (msg_ptr && msg_len > 0) {
        uint64_t clen = (msg_len >= ARTERIAL_ERR_MSG_CAP) ? (ARTERIAL_ERR_MSG_CAP - 1) : msg_len;
        memcpy(t->error_msg, (const void *)(uintptr_t)msg_ptr, (size_t)clen);
        t->error_msg[clen] = '\0';
        t->error_msg_len = clen;
    } else {
        t->error_msg_len = 0;
        t->error_msg[0] = '\0';
    }
    t->entry_fn = s->nil;
    t->waiting = 0;
    t->seg_len = 0;
    t->held_len = 0;

    // Detach heavy per-thread mmap regions from the exited logical thread descriptor.
    // Pooled workers retain ownership of their buffers for reuse (or munmap on eviction/shutdown).
    free_stack = t->stack_base;
    free_ctx = t->ctx;
    free_ctx_size = t->ctx_size;
    free_tls = t->tls;
    free_held = t->held_base;
    t->stack_base = 0;
    t->stack_end = 0;
    t->ctx = 0;
    t->ctx_size = 0;
    t->tls = NULL;
    t->held_base = NULL;
    if (!t->resources_freed) {
        t->resources_freed = 1;
        if (free_stack || free_ctx || free_tls || free_held) {
            atomic_fetch_add_explicit(&s->reclaimed_threads, 1ULL, memory_order_release);
        }
    }

    t->joined = 1; // Pool worker handles reuse or self-detach/munmap after return.
    atomic_store_explicit(&t->state, ARTERIAL_STATE_EXITED, memory_order_release);
    atomic_store_explicit(&t->alive, 0, memory_order_release);
    atomic_store_explicit(&t->finished, 1, memory_order_release);
    if (s->num_live_threads > 0) s->num_live_threads--;
    // Wake GC coordinator only if sleeping, and wake join-thread waiters only if sleeping.
    if (atomic_load_explicit(&s->gc_coord_sleeping, memory_order_relaxed)) {
        pthread_cond_signal(&s->gc_parked_cond);
    }
    if (s->join_sleeping_count > 0) {
        pthread_cond_broadcast(&s->thread_done_cond);
    }
    pthread_mutex_unlock(&s->gc_mutex);

    // Do NOT touch `t` after releasing gc_mutex — a joiner or STW GC may free it immediately.
    if (!is_pooled) {
        if (free_stack) munmap((void *)(uintptr_t)free_stack, (size_t)ARTERIAL_WORKER_STACK);
        if (free_ctx && free_ctx_size) munmap((void *)(uintptr_t)free_ctx, (size_t)free_ctx_size);
        if (free_tls) munmap(free_tls, (size_t)(ARTERIAL_MAX_TLS_SLOTS * sizeof(uint64_t)));
        if (free_held) munmap(free_held, (size_t)(ARTERIAL_HELD_CAP * sizeof(uint64_t)));
    }
}

void arterial_thread_finish(uint64_t tp, uint64_t result, uint64_t error_code) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    uint64_t nil_v = t->shared->nil;
    arterial_thread_finish_full(tp, result, 1ULL, 0ULL, error_code, nil_v, 0ULL, 0ULL);
}

// Joins target thread id, parking the caller in STATE_BLOCKED so STW GC never stalls.
// Copies result_count, results[], error_code, exit_condition, and error_msg into out_buf:
//   out_buf[0] = error_code
//   out_buf[1] = result_count
//   out_buf[2] = exit_condition
//   out_buf[3] = error_msg_len
//   out_buf[4..4+63] = results[0..63]
//   msg_buf (if non-null) receives up to ARTERIAL_ERR_MSG_CAP bytes of error_msg.
uint64_t arterial_thread_join_full(uint64_t sp, uint64_t caller_tp, uint64_t target_id,
                                   uint64_t out_ptr, uint64_t msg_ptr) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    ArterialThread *caller = (ArterialThread *)(uintptr_t)caller_tp;
    (void)caller;
    uint64_t *out = (uint64_t *)(uintptr_t)out_ptr;

    gc_mutex_lock_spin(&s->gc_mutex);
    ArterialThread *target = lookup_thread_locked(s, target_id);
    if (!target || target->is_main) {
        pthread_mutex_unlock(&s->gc_mutex);
        if (out) {
            out[0] = 0;
            out[1] = 1;
            out[2] = s->nil;
            out[3] = 0;
            out[4] = s->nil;
        }
        return s->nil;
    }
    target->join_waiters++;
    int already_done = (atomic_load_explicit(&target->finished, memory_order_acquire) != 0);
    if (!already_done) {
        pthread_mutex_unlock(&s->gc_mutex);

        extern void arterial_gc_enter_blocked(uint64_t tp, uint64_t waiting);
        extern void arterial_gc_leave_blocked(uint64_t tp);

        arterial_gc_enter_blocked(caller_tp, 1);

        // Spin briefly in user space while BLOCKED (so STW GC never waits on us).
        int done = 0;
        for (uint32_t i = 0; i < ARTERIAL_SPIN_ITERS; i++) {
            if (atomic_load_explicit(&target->finished, memory_order_acquire)) {
                done = 1;
                break;
            }
            ARTERIAL_CPU_PAUSE();
        }
        if (!done) {
            gc_mutex_lock_spin(&s->gc_mutex);
            while (!atomic_load_explicit(&target->finished, memory_order_acquire)) {
                s->join_sleeping_count++;
                pthread_cond_wait(&s->thread_done_cond, &s->gc_mutex);
                s->join_sleeping_count--;
            }
            pthread_mutex_unlock(&s->gc_mutex);
        }

        arterial_gc_leave_blocked(caller_tp);
        gc_mutex_lock_spin(&s->gc_mutex);
    }

    uint64_t free_stack = 0, free_ctx = 0, free_ctx_size = 0;
    uint64_t *free_tls = NULL, *free_held = NULL;
    int do_destroy = 0;
    uint64_t res = target->result;
    uint64_t err = target->error_code;
    uint64_t rcount = target->result_count;
    uint64_t cond = target->exit_condition;
    uint64_t mlen = target->error_msg_len;
    if (out) {
        out[0] = err;
        out[1] = rcount;
        out[2] = cond;
        out[3] = mlen;
        if (rcount > 0) {
            uint64_t n = (rcount > ARTERIAL_MAX_VALUES) ? ARTERIAL_MAX_VALUES : rcount;
            memcpy(&out[4], target->results, (size_t)(n * sizeof(uint64_t)));
        }
    }
    if (msg_ptr && mlen > 0) {
        memcpy((void *)(uintptr_t)msg_ptr, target->error_msg, (size_t)mlen);
    }
    target->join_waiters--;
    if (atomic_load_explicit(&target->finished, memory_order_relaxed) && target->join_waiters == 0 && !target->freed) {
        // Reclaim any remaining per-thread mmap blocks, unlink descriptor, and recycle slot with
        // bumped generation so stale joined handles always see thread-alive-p == NIL.
        free_stack = target->stack_base;
        free_ctx = target->ctx;
        free_ctx_size = target->ctx_size;
        free_tls = target->tls;
        free_held = target->held_base;
        target->stack_base = 0;
        target->stack_end = 0;
        target->ctx = 0;
        target->ctx_size = 0;
        target->tls = NULL;
        target->held_base = NULL;
        target->held_len = 0;
        target->seg_len = 0;
        target->entry_fn = s->nil;
        target->exit_condition = s->nil;
        target->freed = 1;
        unlink_thread_locked(s, target);
        recycle_thread_slot_locked(s, target->thread_id);
        if (!target->resources_freed) {
            target->resources_freed = 1;
            if (free_stack || free_ctx || free_tls || free_held) {
                atomic_fetch_add_explicit(&s->reclaimed_threads, 1ULL, memory_order_release);
            }
        }
        do_destroy = 1;
    }
    pthread_mutex_unlock(&s->gc_mutex);

    if (do_destroy) {
        if (free_stack) munmap((void *)(uintptr_t)free_stack, (size_t)ARTERIAL_WORKER_STACK);
        if (free_ctx && free_ctx_size) munmap((void *)(uintptr_t)free_ctx, (size_t)free_ctx_size);
        if (free_tls) munmap(free_tls, (size_t)(ARTERIAL_MAX_TLS_SLOTS * sizeof(uint64_t)));
        if (free_held) munmap(free_held, (size_t)(ARTERIAL_HELD_CAP * sizeof(uint64_t)));
        free(target);
    }

    return res;
}

// Called exclusively by the STW GC coordinator (gc_mutex already held) to unlink, recycle the
// slot of, and free an exited thread whose Lisp handle is unreachable and has no join waiters.
void arterial_thread_reap_exited(uint64_t sp, uint64_t tp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    if (!t || t->is_main || t->freed || !atomic_load_explicit(&t->finished, memory_order_acquire) || t->join_waiters != 0) return;
    if (atomic_load_explicit(&t->state, memory_order_relaxed) != ARTERIAL_STATE_EXITED) return;
    uint64_t free_stack = t->stack_base;
    uint64_t free_ctx = t->ctx;
    uint64_t free_ctx_size = t->ctx_size;
    uint64_t *free_tls = t->tls;
    uint64_t *free_held = t->held_base;
    t->stack_base = 0;
    t->stack_end = 0;
    t->ctx = 0;
    t->ctx_size = 0;
    t->tls = NULL;
    t->held_base = NULL;
    t->held_len = 0;
    t->seg_len = 0;
    t->entry_fn = s->nil;
    t->exit_condition = s->nil;
    t->thread_obj = s->nil;
    t->freed = 1;
    unlink_thread_locked(s, t);
    recycle_thread_slot_locked(s, t->thread_id);
    if (!t->resources_freed) {
        t->resources_freed = 1;
        if (free_stack || free_ctx || free_tls || free_held) {
            atomic_fetch_add_explicit(&s->reclaimed_threads, 1ULL, memory_order_release);
        }
    }
    if (free_stack) munmap((void *)(uintptr_t)free_stack, (size_t)ARTERIAL_WORKER_STACK);
    if (free_ctx && free_ctx_size) munmap((void *)(uintptr_t)free_ctx, (size_t)free_ctx_size);
    if (free_tls) munmap(free_tls, (size_t)(ARTERIAL_MAX_TLS_SLOTS * sizeof(uint64_t)));
    if (free_held) munmap(free_held, (size_t)(ARTERIAL_HELD_CAP * sizeof(uint64_t)));
    free(t);
}

uint64_t arterial_thread_join(uint64_t sp, uint64_t caller_tp, uint64_t target_id,
                              uint64_t *error_out) {
    uint64_t out[4 + ARTERIAL_MAX_VALUES];
    uint64_t res = arterial_thread_join_full(sp, caller_tp, target_id, (uint64_t)(uintptr_t)out, 0ULL);
    if (error_out) *error_out = out[0];
    return res;
}

uint64_t arterial_thread_join_val(uint64_t sp, uint64_t caller_tp, uint64_t target_id) {
    return arterial_thread_join(sp, caller_tp, target_id, NULL);
}

uint64_t arterial_thread_alive_p(uint64_t sp, uint64_t target_id) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->gc_mutex);
    ArterialThread *t = lookup_thread_locked(s, target_id);
    uint64_t alive = t ? (uint64_t)atomic_load_explicit(&t->alive, memory_order_acquire) : 0ULL;
    pthread_mutex_unlock(&s->gc_mutex);
    return alive;
}

void arterial_thread_yield(void) {
    sched_yield();
}

uint64_t arterial_thread_id(uint64_t tp) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    return t ? t->thread_id : 0;
}

uint64_t arterial_thread_ctx(uint64_t tp) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    return t ? t->ctx : 0;
}

uint64_t arterial_thread_shared(uint64_t tp) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    return t ? (uint64_t)(uintptr_t)t->shared : 0;
}

uint64_t arterial_thread_stack_end(uint64_t tp) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    return t ? t->stack_end : 0;
}

uint64_t arterial_thread_get_entry_fn(uint64_t tp) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    return t ? t->entry_fn : 0;
}

void arterial_thread_set_obj(uint64_t sp, uint64_t tid_num, uint64_t obj) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->gc_mutex);
    ArterialThread *t = lookup_thread_locked(s, tid_num);
    if (t) t->thread_obj = obj;
    pthread_mutex_unlock(&s->gc_mutex);
}

uint64_t arterial_thread_get_obj(uint64_t sp, uint64_t tid_num) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->gc_mutex);
    ArterialThread *t = lookup_thread_locked(s, tid_num);
    uint64_t obj = t ? t->thread_obj : s->nil;
    pthread_mutex_unlock(&s->gc_mutex);
    return obj;
}

uint64_t arterial_thread_get_field(uint64_t tp, uint64_t which) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    switch (which) {
        case 0: return t->ctx;
        case 1: return (uint64_t)(uintptr_t)t->tls;
        case 2: return t->tls_cap;
        case 3: return t->entry_fn;
        case 4: return t->result;
        case 5: return t->thread_obj;
        case 6: return (uint64_t)t->waiting;
        case 7: return (uint64_t)atomic_load_explicit(&t->state, memory_order_acquire);
        case 8: return (uint64_t)(uintptr_t)t->held_base;
        case 9: return t->held_len;
        case 10: return t->main_held_ptr;
        case 11: return t->main_held_len;
        case 12: return (uint64_t)(uintptr_t)t->next;
        case 13: return t->is_main;
        case 14: return t->seg_len;
        case 15: return (uint64_t)(uintptr_t)t->segments;
        case 16: return t->thread_id;
        case 17: return (uint64_t)atomic_load_explicit(&t->alive, memory_order_acquire);
        case 18: return t->exit_condition;
        case 19: return t->result_count;
        case 20: return (uint64_t)(uintptr_t)t->results;
        case 21: return (uint64_t)t->join_waiters;
        case 22: return (uint64_t)atomic_load_explicit(&t->finished, memory_order_acquire);
        default: return 0;
    }
}

void arterial_thread_set_field(uint64_t tp, uint64_t which, uint64_t val) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    switch (which) {
        case 3: t->entry_fn = val; break;
        case 4: t->result = val; break;
        case 5: t->thread_obj = val; break;
        case 6: t->waiting = (uint32_t)val; break;
        case 9: t->held_len = val; break;
        case 10: t->main_held_ptr = val; break;
        case 11: t->main_held_len = val; break;
        case 14: t->seg_len = val; break;
        case 18: t->exit_condition = val; break;
        default: break;
    }
}

uint64_t arterial_threads_head(uint64_t sp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    return (uint64_t)(uintptr_t)s->threads_head;
}

uint64_t arterial_threads_snapshot_ids(uint64_t sp, uint64_t out_ptr, uint64_t max_out) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    uint64_t *out = (uint64_t *)(uintptr_t)out_ptr;
    uint64_t n = 0;
    pthread_mutex_lock(&s->gc_mutex);
    for (ArterialThread *t = s->threads_head; t != NULL && n < max_out; t = t->next) {
        if (atomic_load_explicit(&t->alive, memory_order_acquire)) {
            out[n++] = t->thread_id;
        }
    }
    pthread_mutex_unlock(&s->gc_mutex);
    return n;
}

// =========================================================================
// STW GC Safepoint Coordinator & TLAB Allocator
// =========================================================================

// Marks caller as BLOCKED (e.g. waiting on lock/cv/join/sleep).
// `waiting` = 1 if caller has a Lisp frame stopped in ctx (saved_rax/rdx/rsp/rbp valid).
void arterial_gc_enter_blocked(uint64_t tp, uint64_t waiting) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    if (!t) return;
    ArterialShared *s = t->shared;
    if (atomic_load_explicit(&s->multi_threaded, memory_order_acquire) == 0) return;

    // Lock-free BLOCKED transition paired with coordinator's seq_cst gc_coord_sleeping check.
    t->waiting = (uint32_t)waiting;
    atomic_store_explicit(&t->state, ARTERIAL_STATE_BLOCKED, memory_order_seq_cst);
    if (atomic_load_explicit(&s->gc_coord_sleeping, memory_order_seq_cst)) {
        gc_mutex_lock_spin(&s->gc_mutex);
        pthread_cond_signal(&s->gc_parked_cond);
        pthread_mutex_unlock(&s->gc_mutex);
    }
}

uint64_t arterial_tlab_refill(uint64_t sp, uint64_t tp, uint64_t needed, uint64_t force);

static inline void spin_wait_gc_done(ArterialShared *s) {
    for (uint32_t i = 0; i < ARTERIAL_SPIN_ITERS; i++) {
        if (atomic_load_explicit(&s->gc_active, memory_order_acquire) == 0) {
            break;
        }
        ARTERIAL_CPU_PAUSE();
    }
}

// Returns caller from BLOCKED to RUNNING, waiting if a STW GC is in progress.
void arterial_gc_leave_blocked(uint64_t tp) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    if (!t) return;
    ArterialShared *s = t->shared;
    if (atomic_load_explicit(&s->multi_threaded, memory_order_acquire) == 0) return;

    if (atomic_load_explicit(&s->gc_active, memory_order_acquire)) {
        spin_wait_gc_done(s);
    }

    gc_mutex_lock_spin(&s->gc_mutex);
    while (atomic_load_explicit(&s->safepoint_requested, memory_order_acquire) || s->gc_in_progress) {
        atomic_store_explicit(&t->state, ARTERIAL_STATE_SAFEPOINT, memory_order_release);
        s->gc_resume_waiters++;
        pthread_cond_wait(&s->gc_resume_cond, &s->gc_mutex);
        s->gc_resume_waiters--;
    }
    // Sync epoch on resume (in case GC happened while blocked).
    ctx_write(t->ctx, s->layout.ctx_collections,
              atomic_load_explicit(&s->gc_epoch, memory_order_acquire) * 2ULL);
    atomic_store_explicit(&t->state, ARTERIAL_STATE_RUNNING, memory_order_release);
    pthread_mutex_unlock(&s->gc_mutex);
    if (ctx_read(t->ctx, s->layout.ctx_alloc) == 0 && s->stress == 0) {
        (void)arterial_tlab_refill((uint64_t)(uintptr_t)s, tp, 0, 0);
    }
}

// Called when a thread hits a safepoint poll (CTX_SAFEPOINT != 0).
void arterial_gc_safepoint(uint64_t tp, uint64_t waiting) {
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    if (!t) return;
    ArterialShared *s = t->shared;

    // Park lock-free (paired with coordinator's seq_cst gc_coord_sleeping check) so
    // workers do not contend on gc_mutex just to acknowledge a safepoint.
    t->waiting = (uint32_t)waiting;
    atomic_store_explicit(&t->state, ARTERIAL_STATE_SAFEPOINT, memory_order_seq_cst);
    if (atomic_load_explicit(&s->gc_coord_sleeping, memory_order_seq_cst)) {
        gc_mutex_lock_spin(&s->gc_mutex);
        pthread_cond_signal(&s->gc_parked_cond);
        pthread_mutex_unlock(&s->gc_mutex);
    }

    if (atomic_load_explicit(&s->gc_active, memory_order_acquire)) {
        spin_wait_gc_done(s);
    }

    gc_mutex_lock_spin(&s->gc_mutex);
    t->waiting = (uint32_t)waiting;
    while (atomic_load_explicit(&s->safepoint_requested, memory_order_acquire) || s->gc_in_progress) {
        atomic_store_explicit(&t->state, ARTERIAL_STATE_SAFEPOINT, memory_order_release);
        if (atomic_load_explicit(&s->gc_coord_sleeping, memory_order_relaxed)) {
            pthread_cond_signal(&s->gc_parked_cond);
        }
        s->gc_resume_waiters++;
        pthread_cond_wait(&s->gc_resume_cond, &s->gc_mutex);
        s->gc_resume_waiters--;
    }
    ctx_write(t->ctx, s->layout.ctx_collections,
              atomic_load_explicit(&s->gc_epoch, memory_order_acquire) * 2ULL);
    atomic_store_explicit(&t->state, ARTERIAL_STATE_RUNNING, memory_order_release);
    pthread_mutex_unlock(&s->gc_mutex);
    if (ctx_read(t->ctx, s->layout.ctx_alloc) == 0 && s->stress == 0) {
        (void)arterial_tlab_refill((uint64_t)(uintptr_t)s, tp, 0, 0);
    }
}

// Requests a Stop-The-World GC.
// Returns 1 if THIS thread became the coordinator (all other threads are now SAFEPOINT or BLOCKED,
// and gc_mutex is STILL HELD — caller MUST call arterial_gc_end!).
// Returns 0 if another thread already ran GC while this thread waited (caller just resumes).
uint64_t arterial_gc_begin(uint64_t sp, uint64_t tp, uint64_t waiting) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    ArterialThread *self = (ArterialThread *)(uintptr_t)tp;

    // Fast path: if another thread already initiated STW GC, park lock-free and spin briefly.
    if (atomic_load_explicit(&s->gc_active, memory_order_acquire)) {
        uint64_t start_epoch = atomic_load_explicit(&s->gc_epoch, memory_order_acquire);
        self->waiting = (uint32_t)waiting;
        atomic_store_explicit(&self->state, ARTERIAL_STATE_SAFEPOINT, memory_order_seq_cst);
        if (atomic_load_explicit(&s->gc_coord_sleeping, memory_order_seq_cst)) {
            gc_mutex_lock_spin(&s->gc_mutex);
            pthread_cond_signal(&s->gc_parked_cond);
            pthread_mutex_unlock(&s->gc_mutex);
        }
        spin_wait_gc_done(s);
        gc_mutex_lock_spin(&s->gc_mutex);
        if (s->gc_in_progress || atomic_load_explicit(&s->safepoint_requested, memory_order_acquire) ||
            atomic_load_explicit(&s->gc_epoch, memory_order_acquire) != start_epoch) {
            while (s->gc_in_progress || atomic_load_explicit(&s->safepoint_requested, memory_order_acquire)) {
                atomic_store_explicit(&self->state, ARTERIAL_STATE_SAFEPOINT, memory_order_release);
                if (atomic_load_explicit(&s->gc_coord_sleeping, memory_order_relaxed)) {
                    pthread_cond_signal(&s->gc_parked_cond);
                }
                s->gc_resume_waiters++;
                pthread_cond_wait(&s->gc_resume_cond, &s->gc_mutex);
                s->gc_resume_waiters--;
            }
            ctx_write(self->ctx, s->layout.ctx_collections,
                      atomic_load_explicit(&s->gc_epoch, memory_order_acquire) * 2ULL);
            atomic_store_explicit(&self->state, ARTERIAL_STATE_RUNNING, memory_order_release);
            pthread_mutex_unlock(&s->gc_mutex);
            return 0;
        }
        self->waiting = (uint32_t)waiting;
    } else {
        gc_mutex_lock_spin(&s->gc_mutex);
        self->waiting = (uint32_t)waiting;
        if (s->gc_in_progress || atomic_load_explicit(&s->safepoint_requested, memory_order_acquire)) {
            while (s->gc_in_progress || atomic_load_explicit(&s->safepoint_requested, memory_order_acquire)) {
                atomic_store_explicit(&self->state, ARTERIAL_STATE_SAFEPOINT, memory_order_release);
                if (atomic_load_explicit(&s->gc_coord_sleeping, memory_order_relaxed)) {
                    pthread_cond_signal(&s->gc_parked_cond);
                }
                s->gc_resume_waiters++;
                pthread_cond_wait(&s->gc_resume_cond, &s->gc_mutex);
                s->gc_resume_waiters--;
            }
            ctx_write(self->ctx, s->layout.ctx_collections,
                      atomic_load_explicit(&s->gc_epoch, memory_order_acquire) * 2ULL);
            atomic_store_explicit(&self->state, ARTERIAL_STATE_RUNNING, memory_order_release);
            pthread_mutex_unlock(&s->gc_mutex);
            return 0;
        }
    }

    // Become the GC coordinator (gc_mutex is held).
    s->gc_in_progress = 1;
    atomic_store_explicit(&s->gc_active, 1u, memory_order_release);
    atomic_store_explicit(&s->safepoint_requested, 1u, memory_order_seq_cst);
    atomic_store_explicit(&self->state, ARTERIAL_STATE_SAFEPOINT, memory_order_release);
    mark_all_safepoints_locked(s, 1u);

    // Brief user-space spin for fast safepoint parking; workers park lock-free.
    for (uint32_t i = 0; i < ARTERIAL_SPIN_ITERS; i++) {
        if (count_unparked_others_locked(s, self) == 0) break;
        ARTERIAL_CPU_PAUSE();
    }
    if (count_unparked_others_locked(s, self) > 0) {
        atomic_store_explicit(&s->gc_coord_sleeping, 1u, memory_order_seq_cst);
        while (count_unparked_others_locked(s, self) > 0) {
            pthread_cond_wait(&s->gc_parked_cond, &s->gc_mutex);
        }
        atomic_store_explicit(&s->gc_coord_sleeping, 0u, memory_order_release);
    }

    // Return with gc_mutex HELD. All other threads are strictly stopped or blocked.
    return 1;
}

// Finishes a Stop-The-World GC, updates shared heap metadata, resets all TLABs,
// clears safepoint flags, and wakes all parked threads.
void arterial_gc_end(uint64_t sp, uint64_t tp, uint64_t new_heap, uint64_t new_heap_end,
                     uint64_t new_spare, uint64_t new_bump, uint64_t new_collect_at,
                     uint64_t new_kept_end, uint64_t new_allocated, uint64_t new_bytes_copied) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    ArterialThread *self = (ArterialThread *)(uintptr_t)tp;

    uint64_t epoch = atomic_fetch_add_explicit(&s->gc_epoch, 1ULL, memory_order_acq_rel) + 1ULL;
    atomic_store_explicit(&s->collections, epoch, memory_order_release);
    s->heap = new_heap;
    s->heap_end = new_heap_end;
    s->spare = new_spare;
    atomic_store_explicit(&s->bump, new_bump, memory_order_release);
    s->collect_at = new_collect_at;
    s->kept_end = new_kept_end;
    s->allocated = new_allocated;
    s->bytes_copied = new_bytes_copied;

    reset_all_tlabs_locked(s, epoch);
    atomic_store_explicit(&s->safepoint_requested, 0u, memory_order_release);
    s->gc_in_progress = 0;
    atomic_store_explicit(&s->gc_active, 0u, memory_order_release);
    atomic_store_explicit(&self->state, ARTERIAL_STATE_RUNNING, memory_order_release);
    if (s->gc_resume_waiters > 0) {
        pthread_cond_broadcast(&s->gc_resume_cond);
    }
    pthread_mutex_unlock(&s->gc_mutex);
}

// Parks all other mutator threads at safepoints without starting a collection.
// Returns 1 when the caller holds gc_mutex with all other threads stopped
// (caller MUST call arterial_stw_leave), or 0 if a GC/STW ran while waiting
// (caller should reload moved roots and retry or bail out).
uint64_t arterial_stw_enter(uint64_t sp, uint64_t tp, uint64_t waiting) {
    return arterial_gc_begin(sp, tp, waiting);
}

static void restore_all_safepoints_locked(ArterialShared *s) {
    for (ArterialThread *t = s->threads_head; t != NULL; t = t->next) {
        uint32_t st = atomic_load_explicit(&t->state, memory_order_relaxed);
        if (st == ARTERIAL_STATE_EXITED) continue;
        uint64_t tlab_end = ctx_read(t->ctx, s->layout.ctx_tlab_end);
        uint64_t cur_alloc = ctx_read(t->ctx, s->layout.ctx_alloc);
        _Atomic uint64_t *hl = (_Atomic uint64_t *)(uintptr_t)(t->ctx + s->layout.ctx_heap_limit);
        atomic_store_explicit(hl, (cur_alloc != 0 && cur_alloc <= tlab_end) ? tlab_end : 0ULL, memory_order_release);
        _Atomic uint64_t *sp_flag = (_Atomic uint64_t *)(uintptr_t)(t->ctx + s->layout.ctx_safepoint);
        atomic_store_explicit(sp_flag, 0ULL, memory_order_release);
    }
}

// Releases a non-GC stop-the-world pause acquired by arterial_stw_enter without
// bumping gc_epoch or discarding thread-local allocation buffers.
void arterial_stw_leave(uint64_t sp, uint64_t tp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    ArterialThread *self = (ArterialThread *)(uintptr_t)tp;
    restore_all_safepoints_locked(s);
    atomic_store_explicit(&s->safepoint_requested, 0u, memory_order_release);
    s->gc_in_progress = 0;
    atomic_store_explicit(&s->gc_active, 0u, memory_order_release);
    atomic_store_explicit(&self->state, ARTERIAL_STATE_RUNNING, memory_order_release);
    if (s->gc_resume_waiters > 0) {
        pthread_cond_broadcast(&s->gc_resume_cond);
    }
    pthread_mutex_unlock(&s->gc_mutex);
}

// Carves a TLAB of at least `needed` bytes from shared->bump.
// When `force` == 1 (immediately after STW GC confirmed space fits), ignores collect_at
// so the retrying allocation succeeds even in stress mode.
// Returns tlab_start (and writes tlab_end to ctx->CTX_HEAP_LIMIT), or 0 if GC is required.
uint64_t arterial_tlab_refill(uint64_t sp, uint64_t tp, uint64_t needed, uint64_t force) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;

    if (!force && atomic_load_explicit(&s->safepoint_requested, memory_order_acquire)) {
        return 0;
    }

    uint64_t need_aligned = (needed <= UINT64_MAX - 15ULL) ? ((needed + 15ULL) & ~15ULL) : UINT64_MAX;
    uint64_t grant = need_aligned;
    if (s->stress == 0 && grant < ARTERIAL_TLAB_SIZE) {
        grant = ARTERIAL_TLAB_SIZE;
    }

    // Serialize with has_room_for_los_bytes (which lowers collect_at/heap_end under meta_mutex)
    // so a concurrent TLAB refill cannot observe a stale ceiling and overshoot past heap_end.
    // meta_mutex is a leaf lock, so bump has a single writer here outside STW GC.
    pthread_mutex_lock(&s->meta_mutex);
    if (!force && atomic_load_explicit(&s->safepoint_requested, memory_order_acquire)) {
        pthread_mutex_unlock(&s->meta_mutex);
        return 0;
    }

    uint64_t limit = force ? s->heap_end : s->collect_at;
    uint64_t cur = atomic_load_explicit(&s->bump, memory_order_relaxed);
    // Shrink grant to fit if needed fits in remaining space up to limit.
    uint64_t actual = grant;
    if (cur > limit || actual > limit - cur) {
        if (cur <= limit && need_aligned <= limit - cur) {
            actual = need_aligned;
        } else {
            pthread_mutex_unlock(&s->meta_mutex);
            return 0; // Need STW GC!
        }
    }
    if (cur > s->heap_end || actual > s->heap_end - cur) {
        pthread_mutex_unlock(&s->meta_mutex);
        return 0;
    }
    uint64_t next = cur + actual;
    atomic_store_explicit(&s->bump, next, memory_order_release);
    pthread_mutex_unlock(&s->meta_mutex);

    _Atomic uint64_t *hl = (_Atomic uint64_t *)(uintptr_t)(t->ctx + s->layout.ctx_heap_limit);
    ctx_write(t->ctx, s->layout.ctx_alloc, cur);
    ctx_write(t->ctx, s->layout.ctx_tlab_end, next);
    if (force) {
        // Forced post-STW refill never checks safepoint_requested; release suffices.
        atomic_store_explicit(hl, next, memory_order_release);
        return cur;
    }
    // Pair with safepoint_requested + mark_all_safepoints_locked (both seq_cst) so a
    // concurrent GC initiation cannot have its heap_limit=0 overwritten.
    atomic_store_explicit(hl, next, memory_order_seq_cst);
    if (atomic_load_explicit(&s->safepoint_requested, memory_order_seq_cst)) {
        atomic_store_explicit(hl, 0ULL, memory_order_release);
        return 0;
    }
    return cur;
}

// =========================================================================
// Locks & Condition Variables
// =========================================================================

uint64_t arterial_lock_new(uint64_t sp, uint64_t name_ptr, uint64_t name_len, uint64_t recursive) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    ArterialLock *lk = (ArterialLock *)calloc(1, sizeof(ArterialLock));
    if (!lk) return 0;
    if (recursive) {
        pthread_mutexattr_t attr;
        pthread_mutexattr_init(&attr);
        pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init(&lk->mutex, &attr);
        pthread_mutexattr_destroy(&attr);
        lk->is_recursive = 1;
    } else {
        pthread_mutex_init(&lk->mutex, NULL);
        lk->is_recursive = 0;
    }
    lk->recursion_count = 0;
    atomic_init(&lk->owner_tid, 0);
    copy_name(lk->name, &lk->name_len, name_ptr, name_len);

    pthread_mutex_lock(&s->meta_mutex);
    uint64_t id = s->next_lock_id;
    if (id >= ARTERIAL_MAX_LOCKS) {
        pthread_mutex_unlock(&s->meta_mutex);
        pthread_mutex_destroy(&lk->mutex);
        free(lk);
        return 0;
    }
    s->next_lock_id = id + 1;
    lk->id = id;
    s->locks[id] = lk;
    pthread_mutex_unlock(&s->meta_mutex);
    return id;
}

// Overflow-safe deadline addition: never wraps tv_nsec or tv_sec, always leaves
// 0 <= tv_nsec < 1_000_000_000 and saturates tv_sec on overflow.
static void arterial_timespec_add_ns(struct timespec *ts, uint64_t timeout_ns) {
    const uint64_t NS_PER_SEC = 1000000000ULL;
    uint64_t add_sec = timeout_ns / NS_PER_SEC;
    uint64_t add_nsec = timeout_ns % NS_PER_SEC;
    uint64_t cur_nsec = (ts->tv_nsec >= 0 && (uint64_t)ts->tv_nsec < NS_PER_SEC)
                            ? (uint64_t)ts->tv_nsec
                            : 0ULL;
    uint64_t total_nsec = cur_nsec + add_nsec;
    if (total_nsec >= NS_PER_SEC) {
        total_nsec -= NS_PER_SEC;
        add_sec += 1ULL;
    }
    const uint64_t max_sec = (sizeof(time_t) >= 8) ? (uint64_t)INT64_MAX : (uint64_t)INT32_MAX;
    if (ts->tv_sec >= 0) {
        if (add_sec > max_sec - (uint64_t)ts->tv_sec) {
            ts->tv_sec = (time_t)max_sec;
            ts->tv_nsec = (long)(NS_PER_SEC - 1ULL);
            return;
        }
        ts->tv_sec = (time_t)((uint64_t)ts->tv_sec + add_sec);
    } else {
        uint64_t neg_mag = (uint64_t)(-(ts->tv_sec + 1)) + 1ULL;
        if (add_sec >= neg_mag) {
            uint64_t pos = add_sec - neg_mag;
            if (pos > max_sec) {
                ts->tv_sec = (time_t)max_sec;
                ts->tv_nsec = (long)(NS_PER_SEC - 1ULL);
                return;
            }
            ts->tv_sec = (time_t)pos;
        } else {
            uint64_t rem = neg_mag - add_sec;
            ts->tv_sec = (time_t)(-(time_t)(rem - 1ULL) - 1);
        }
    }
    ts->tv_nsec = (long)total_nsec;
}

// Returns 1 if acquired, 0 if non-blocking and contended or timed out.
// Encoding of `wait_p`: 0 = non-blocking trylock, 1 = infinite wait, >= 2 = timeout_ns = wait_p - 2.
uint64_t arterial_lock_acquire(uint64_t sp, uint64_t tp, uint64_t lock_id, uint64_t wait_p) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    if (lock_id == 0 || lock_id >= ARTERIAL_MAX_LOCKS) return 0;
    ArterialLock *lk = s->locks[lock_id];
    if (!lk) return 0;

    // Fast path: uncontended trylock (or recursive re-entry by owner) without leaving RUNNING state.
    if (pthread_mutex_trylock(&lk->mutex) == 0) {
        atomic_store_explicit(&lk->owner_tid, t->thread_id, memory_order_relaxed);
        if (lk->is_recursive) lk->recursion_count++;
        return 1;
    }
    if (!wait_p) return 0;
    if (wait_p >= 2ULL && (wait_p - 2ULL) == 0ULL) return 0;

    // Slow path: park in STATE_BLOCKED so STW GC never deadlocks on lock contention.
    arterial_gc_enter_blocked(tp, 1);
    int rc = 0;
    if (wait_p == 1ULL) {
        rc = pthread_mutex_lock(&lk->mutex);
    } else {
        uint64_t timeout_ns = wait_p - 2ULL;
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        arterial_timespec_add_ns(&ts, timeout_ns);
        rc = pthread_mutex_timedlock(&lk->mutex, &ts);
    }
    if (rc == 0) {
        atomic_store_explicit(&lk->owner_tid, t->thread_id, memory_order_relaxed);
        if (lk->is_recursive) lk->recursion_count++;
    }
    arterial_gc_leave_blocked(tp);
    return (rc == 0) ? 1 : 0;
}

uint64_t arterial_lock_release(uint64_t sp, uint64_t tp, uint64_t lock_id) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    if (lock_id == 0 || lock_id >= ARTERIAL_MAX_LOCKS) return 0;
    ArterialLock *lk = s->locks[lock_id];
    if (!lk) return 0;

    uint64_t owner = atomic_load_explicit(&lk->owner_tid, memory_order_relaxed);
    if (owner != t->thread_id) {
        return 0; // Not held by this thread.
    }
    if (lk->is_recursive) {
        if (lk->recursion_count > 1) {
            lk->recursion_count--;
            pthread_mutex_unlock(&lk->mutex);
            return 1;
        }
        lk->recursion_count = 0;
    }
    atomic_store_explicit(&lk->owner_tid, 0, memory_order_relaxed);
    pthread_mutex_unlock(&lk->mutex);
    return 1;
}

uint64_t arterial_cv_new(uint64_t sp, uint64_t name_ptr, uint64_t name_len) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    ArterialCv *cv = (ArterialCv *)calloc(1, sizeof(ArterialCv));
    if (!cv) return 0;
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&cv->cond, &attr);
    pthread_condattr_destroy(&attr);
    copy_name(cv->name, &cv->name_len, name_ptr, name_len);

    pthread_mutex_lock(&s->meta_mutex);
    uint64_t id = s->next_cv_id;
    if (id >= ARTERIAL_MAX_CVS) {
        pthread_mutex_unlock(&s->meta_mutex);
        free(cv);
        return 0;
    }
    s->next_cv_id = id + 1;
    cv->id = id;
    s->cvs[id] = cv;
    pthread_mutex_unlock(&s->meta_mutex);
    return id;
}

// Returns 1 if notified/woken, 0 if timed out, 2 if recursive lock depth > 1.
uint64_t arterial_cv_wait(uint64_t sp, uint64_t tp, uint64_t cv_id, uint64_t lock_id,
                          uint64_t has_timeout, uint64_t timeout_ns) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    ArterialThread *t = (ArterialThread *)(uintptr_t)tp;
    if (cv_id == 0 || cv_id >= ARTERIAL_MAX_CVS) return 0;
    if (lock_id == 0 || lock_id >= ARTERIAL_MAX_LOCKS) return 0;
    ArterialCv *cv = s->cvs[cv_id];
    ArterialLock *lk = s->locks[lock_id];
    if (!cv || !lk) return 0;

    uint64_t saved_count = 0;
    if (lk->is_recursive) {
        if (lk->recursion_count > 1) return 2;
        saved_count = lk->recursion_count;
        lk->recursion_count = 0;
    }

    arterial_gc_enter_blocked(tp, 1);
    atomic_store_explicit(&lk->owner_tid, 0, memory_order_relaxed);

    int rc = 0;
    if (!has_timeout) {
        rc = pthread_cond_wait(&cv->cond, &lk->mutex);
    } else {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        arterial_timespec_add_ns(&ts, timeout_ns);
        rc = pthread_cond_timedwait(&cv->cond, &lk->mutex, &ts);
    }

    atomic_store_explicit(&lk->owner_tid, t->thread_id, memory_order_relaxed);
    if (lk->is_recursive) lk->recursion_count = saved_count;
    arterial_gc_leave_blocked(tp);

    return (rc == ETIMEDOUT) ? 0 : 1;
}

uint64_t arterial_cv_notify(uint64_t sp, uint64_t cv_id) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    if (cv_id == 0 || cv_id >= ARTERIAL_MAX_CVS) return 0;
    ArterialCv *cv = s->cvs[cv_id];
    if (!cv) return 0;
    pthread_cond_signal(&cv->cond);
    return 1;
}

uint64_t arterial_cv_broadcast(uint64_t sp, uint64_t cv_id) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    if (cv_id == 0 || cv_id >= ARTERIAL_MAX_CVS) return 0;
    ArterialCv *cv = s->cvs[cv_id];
    if (!cv) return 0;
    pthread_cond_broadcast(&cv->cond);
    return 1;
}

// =========================================================================
// Shared finalizer & pending-finalizer tables
// =========================================================================

void arterial_fin_add(uint64_t sp, uint64_t obj, uint64_t fn) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    if (s->fin_len == s->fin_cap) {
        uint64_t next_cap = s->fin_cap ? s->fin_cap * 2 : 32;
        ArterialFinalizer *next = (ArterialFinalizer *)realloc(s->finalizers, (size_t)(next_cap * sizeof(ArterialFinalizer)));
        if (!next) {
            pthread_mutex_unlock(&s->meta_mutex);
            return;
        }
        s->finalizers = next;
        s->fin_cap = next_cap;
    }
    s->finalizers[s->fin_len].object = obj;
    s->finalizers[s->fin_len].function = fn;
    s->fin_len++;
    pthread_mutex_unlock(&s->meta_mutex);
}

void arterial_fin_cancel(uint64_t sp, uint64_t obj) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t kept = 0;
    for (uint64_t i = 0; i < s->fin_len; i++) {
        if (s->finalizers[i].object != obj) {
            if (kept != i) s->finalizers[kept] = s->finalizers[i];
            kept++;
        }
    }
    s->fin_len = kept;
    pthread_mutex_unlock(&s->meta_mutex);
}

uint64_t arterial_fin_len(uint64_t sp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    return s->fin_len;
}

void arterial_fin_set_len(uint64_t sp, uint64_t len) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    s->fin_len = len;
}

uint64_t arterial_fin_get_obj(uint64_t sp, uint64_t idx) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    return s->finalizers[idx].object;
}

uint64_t arterial_fin_get_fn(uint64_t sp, uint64_t idx) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    return s->finalizers[idx].function;
}

void arterial_fin_set_entry(uint64_t sp, uint64_t idx, uint64_t obj, uint64_t fn) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    s->finalizers[idx].object = obj;
    s->finalizers[idx].function = fn;
}

void arterial_fin_set_fn(uint64_t sp, uint64_t idx, uint64_t fn) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    s->finalizers[idx].function = fn;
}

void arterial_fin_pending_push_unlocked(uint64_t sp, uint64_t fn) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    if (s->pending_fin_len == s->pending_fin_cap) {
        uint64_t next_cap = s->pending_fin_cap ? s->pending_fin_cap * 2 : 32;
        uint64_t *next = (uint64_t *)realloc(s->pending_finalizers, (size_t)(next_cap * sizeof(uint64_t)));
        if (!next) return;
        s->pending_finalizers = next;
        s->pending_fin_cap = next_cap;
    }
    s->pending_finalizers[s->pending_fin_len++] = fn;
}

void arterial_fin_pending_push(uint64_t sp, uint64_t fn) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    arterial_fin_pending_push_unlocked(sp, fn);
    pthread_mutex_unlock(&s->meta_mutex);
}

uint64_t arterial_fin_pending_pop(uint64_t sp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t out = 0;
    if (s->pending_fin_len > 0) {
        out = s->pending_finalizers[--s->pending_fin_len];
    }
    pthread_mutex_unlock(&s->meta_mutex);
    return out;
}

uint64_t arterial_fin_pending_len(uint64_t sp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    return s->pending_fin_len;
}

uint64_t arterial_fin_pending_get(uint64_t sp, uint64_t idx) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    return s->pending_finalizers[idx];
}

void arterial_fin_pending_set(uint64_t sp, uint64_t idx, uint64_t fn) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    s->pending_finalizers[idx] = fn;
}

void arterial_pkg_set(uint64_t sp, uint64_t idx, uint64_t obj) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    if (idx >= s->pkg_cap) {
        uint64_t next_cap = s->pkg_cap ? s->pkg_cap : 32;
        while (next_cap <= idx) next_cap *= 2;
        uint64_t *next = (uint64_t *)realloc(s->pkg_objects, (size_t)(next_cap * sizeof(uint64_t)));
        if (!next) {
            pthread_mutex_unlock(&s->meta_mutex);
            return;
        }
        memset(next + s->pkg_cap, 0, (size_t)((next_cap - s->pkg_cap) * sizeof(uint64_t)));
        s->pkg_objects = next;
        s->pkg_cap = next_cap;
    }
    s->pkg_objects[idx] = obj;
    pthread_mutex_unlock(&s->meta_mutex);
}

uint64_t arterial_pkg_get(uint64_t sp, uint64_t idx) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t out = (idx < s->pkg_cap) ? s->pkg_objects[idx] : 0;
    pthread_mutex_unlock(&s->meta_mutex);
    return out;
}

void arterial_pkg_alias_set(uint64_t sp, uint64_t name_ptr, uint64_t name_len, uint64_t obj) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    if (!name_ptr || name_len == 0) return;
    const char *src = (const char *)(uintptr_t)name_ptr;
    pthread_mutex_lock(&s->meta_mutex);
    for (uint64_t i = 0; i < s->pkg_alias_len; i++) {
        if (s->pkg_aliases[i].len == name_len && memcmp(s->pkg_aliases[i].name, src, (size_t)name_len) == 0) {
            s->pkg_aliases[i].obj = obj;
            pthread_mutex_unlock(&s->meta_mutex);
            return;
        }
    }
    if (s->pkg_alias_len == s->pkg_alias_cap) {
        uint64_t next_cap = s->pkg_alias_cap ? s->pkg_alias_cap * 2 : 32;
        ArterialPkgAlias *next = (ArterialPkgAlias *)realloc(s->pkg_aliases, (size_t)(next_cap * sizeof(ArterialPkgAlias)));
        if (!next) {
            pthread_mutex_unlock(&s->meta_mutex);
            return;
        }
        s->pkg_aliases = next;
        s->pkg_alias_cap = next_cap;
    }
    char *dup = (char *)malloc((size_t)name_len + 1);
    if (!dup) {
        pthread_mutex_unlock(&s->meta_mutex);
        return;
    }
    memcpy(dup, src, (size_t)name_len);
    dup[name_len] = '\0';
    s->pkg_aliases[s->pkg_alias_len].name = dup;
    s->pkg_aliases[s->pkg_alias_len].len = name_len;
    s->pkg_aliases[s->pkg_alias_len].obj = obj;
    s->pkg_alias_len++;
    pthread_mutex_unlock(&s->meta_mutex);
}

uint64_t arterial_pkg_find(uint64_t sp, uint64_t name_ptr, uint64_t name_len) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    if (!name_ptr || name_len == 0) return 0;
    const char *src = (const char *)(uintptr_t)name_ptr;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t out = 0;
    for (uint64_t i = 0; i < s->pkg_alias_len; i++) {
        if (s->pkg_aliases[i].len == name_len && memcmp(s->pkg_aliases[i].name, src, (size_t)name_len) == 0) {
            out = s->pkg_aliases[i].obj;
            break;
        }
    }
    pthread_mutex_unlock(&s->meta_mutex);
    return out;
}

// =========================================================================
// Shared package metadata & read-only symbol index (guarded by meta_mutex)
// =========================================================================

static uint64_t fnv1a_bytes(const char *data, uint64_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (uint64_t i = 0; i < len; i++) {
        h ^= (uint8_t)data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static int ensure_pkg_cap_locked(ArterialShared *s, uint64_t idx) {
    if (idx < s->pkg_cap && s->pkg_objects && s->pkg_meta) return 1;
    uint64_t next_cap = s->pkg_cap ? s->pkg_cap : 32;
    while (next_cap <= idx) next_cap *= 2;
    uint64_t *next_obj = (uint64_t *)realloc(s->pkg_objects, (size_t)(next_cap * sizeof(uint64_t)));
    if (!next_obj) return 0;
    memset(next_obj + s->pkg_cap, 0, (size_t)((next_cap - s->pkg_cap) * sizeof(uint64_t)));
    s->pkg_objects = next_obj;
    ArterialPkgMeta *next_meta = (ArterialPkgMeta *)realloc(s->pkg_meta, (size_t)(next_cap * sizeof(ArterialPkgMeta)));
    if (!next_meta) return 0;
    memset(next_meta + s->pkg_cap, 0, (size_t)((next_cap - s->pkg_cap) * sizeof(ArterialPkgMeta)));
    s->pkg_meta = next_meta;
    s->pkg_cap = next_cap;
    return 1;
}

static void sym_table_grow_locked(ArterialPkgMeta *m) {
    uint64_t next_cap = m->syms_cap ? m->syms_cap * 2 : 64;
    ArterialSymEntry *next = (ArterialSymEntry *)calloc((size_t)next_cap, sizeof(ArterialSymEntry));
    if (!next) return;
    uint64_t mask = next_cap - 1;
    for (uint64_t i = 0; i < m->syms_cap; i++) {
        if (!m->syms[i].used) continue;
        uint64_t pos = m->syms[i].hash & mask;
        while (next[pos].used) pos = (pos + 1) & mask;
        next[pos] = m->syms[i];
    }
    free(m->syms);
    m->syms = next;
    m->syms_cap = next_cap;
}

static const ArterialSymEntry *sym_table_lookup_locked(const ArterialPkgMeta *m, const char *src, uint64_t len, uint64_t hash) {
    if (!m->syms || m->syms_cap == 0) return NULL;
    uint64_t mask = m->syms_cap - 1;
    uint64_t pos = hash & mask;
    for (uint64_t step = 0; step < m->syms_cap; step++) {
        const ArterialSymEntry *e = &m->syms[pos];
        if (!e->used) return NULL;
        if (e->hash == hash && e->len == len && (len == 0 || memcmp(e->name, src, (size_t)len) == 0)) {
            return e;
        }
        pos = (pos + 1) & mask;
    }
    return NULL;
}

void arterial_pkg_set_keywords(uint64_t sp, uint64_t kw_int, uint64_t kw_ext, uint64_t kw_inh) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    s->kw_internal = kw_int;
    s->kw_external = kw_ext;
    s->kw_inherited = kw_inh;
    pthread_mutex_unlock(&s->meta_mutex);
}

uint64_t arterial_pkg_get_keyword(uint64_t sp, uint64_t status) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t out = 0;
    if (status == 1) out = s->kw_internal;
    else if (status == 2) out = s->kw_external;
    else if (status == 3) out = s->kw_inherited;
    pthread_mutex_unlock(&s->meta_mutex);
    return out;
}

void arterial_pkg_set_meta(uint64_t sp, uint64_t idx, uint64_t obj, uint64_t name_ptr, uint64_t name_len, uint64_t is_deleted) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    if (!ensure_pkg_cap_locked(s, idx)) {
        pthread_mutex_unlock(&s->meta_mutex);
        return;
    }
    s->pkg_objects[idx] = obj;
    ArterialPkgMeta *m = &s->pkg_meta[idx];
    m->is_deleted = (uint32_t)(is_deleted != 0);
    if (name_ptr) {
        char *dup = (char *)malloc((size_t)name_len + 1);
        if (dup) {
            if (name_len > 0) memcpy(dup, (const void *)(uintptr_t)name_ptr, (size_t)name_len);
            dup[name_len] = '\0';
            free(m->name);
            m->name = dup;
            m->name_len = name_len;
        }
    }
    pthread_mutex_unlock(&s->meta_mutex);
}

void arterial_pkg_set_uses(uint64_t sp, uint64_t idx, uint64_t uses_ptr, uint64_t uses_len) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    if (!ensure_pkg_cap_locked(s, idx)) {
        pthread_mutex_unlock(&s->meta_mutex);
        return;
    }
    ArterialPkgMeta *m = &s->pkg_meta[idx];
    free(m->uses);
    m->uses = NULL;
    m->uses_len = 0;
    if (uses_ptr && uses_len > 0) {
        uint64_t *copy = (uint64_t *)malloc((size_t)(uses_len * sizeof(uint64_t)));
        if (copy) {
            memcpy(copy, (const void *)(uintptr_t)uses_ptr, (size_t)(uses_len * sizeof(uint64_t)));
            m->uses = copy;
            m->uses_len = uses_len;
        }
    }
    pthread_mutex_unlock(&s->meta_mutex);
}

uint64_t arterial_pkg_get_name(uint64_t sp, uint64_t idx, uint64_t dst_ptr, uint64_t max_len) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t out = 0;
    if (idx < s->pkg_cap && s->pkg_meta && s->pkg_meta[idx].name && !s->pkg_meta[idx].is_deleted) {
        uint64_t n = s->pkg_meta[idx].name_len;
        if (n > max_len) n = max_len;
        if (dst_ptr && n > 0) memcpy((void *)(uintptr_t)dst_ptr, s->pkg_meta[idx].name, (size_t)n);
        out = n;
    }
    pthread_mutex_unlock(&s->meta_mutex);
    return out;
}

uint64_t arterial_pkg_is_deleted(uint64_t sp, uint64_t idx) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t out = 1;
    if (idx < s->pkg_cap && s->pkg_meta) {
        out = (uint64_t)s->pkg_meta[idx].is_deleted;
    }
    pthread_mutex_unlock(&s->meta_mutex);
    return out;
}

void arterial_sym_table_reset(uint64_t sp, uint64_t idx) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    if (ensure_pkg_cap_locked(s, idx)) {
        ArterialPkgMeta *m = &s->pkg_meta[idx];
        for (uint64_t i = 0; i < m->syms_cap; i++) {
            if (m->syms[i].used) {
                free(m->syms[i].name);
                m->syms[i].name = NULL;
                m->syms[i].used = 0;
            }
        }
        m->syms_len = 0;
    }
    pthread_mutex_unlock(&s->meta_mutex);
}

void arterial_sym_table_put(uint64_t sp, uint64_t idx, uint64_t name_ptr, uint64_t name_len, uint64_t sym, uint64_t exported) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    if (!name_ptr) return;
    const char *src = (const char *)(uintptr_t)name_ptr;
    uint64_t hash = fnv1a_bytes(src, name_len);
    pthread_mutex_lock(&s->meta_mutex);
    if (!ensure_pkg_cap_locked(s, idx)) {
        pthread_mutex_unlock(&s->meta_mutex);
        return;
    }
    ArterialPkgMeta *m = &s->pkg_meta[idx];
    if (m->syms_cap == 0 || (m->syms_len + 1) * 10 >= m->syms_cap * 7) {
        sym_table_grow_locked(m);
    }
    if (!m->syms || m->syms_cap == 0) {
        pthread_mutex_unlock(&s->meta_mutex);
        return;
    }
    uint64_t mask = m->syms_cap - 1;
    uint64_t pos = hash & mask;
    while (m->syms[pos].used) {
        if (m->syms[pos].hash == hash && m->syms[pos].len == name_len &&
            (name_len == 0 || memcmp(m->syms[pos].name, src, (size_t)name_len) == 0)) {
            m->syms[pos].sym = sym;
            m->syms[pos].exported = (uint32_t)(exported != 0);
            pthread_mutex_unlock(&s->meta_mutex);
            return;
        }
        pos = (pos + 1) & mask;
    }
    char *dup = (char *)malloc((size_t)name_len + 1);
    if (!dup) {
        pthread_mutex_unlock(&s->meta_mutex);
        return;
    }
    if (name_len > 0) memcpy(dup, src, (size_t)name_len);
    dup[name_len] = '\0';
    m->syms[pos].name = dup;
    m->syms[pos].len = name_len;
    m->syms[pos].hash = hash;
    m->syms[pos].sym = sym;
    m->syms[pos].exported = (uint32_t)(exported != 0);
    m->syms[pos].used = 1;
    m->syms_len++;
    pthread_mutex_unlock(&s->meta_mutex);
}

// Returns 0=not found, 1=INTERNAL, 2=EXTERNAL, 3=INHERITED. Writes symbol address to sym_out_ptr if non-zero.
uint64_t arterial_sym_table_find(uint64_t sp, uint64_t idx, uint64_t name_ptr, uint64_t name_len, uint64_t sym_out_ptr) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    if (!name_ptr) return 0;
    const char *src = (const char *)(uintptr_t)name_ptr;
    uint64_t hash = fnv1a_bytes(src, name_len);
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t status = 0;
    uint64_t found_sym = 0;
    if (idx < s->pkg_cap && s->pkg_meta) {
        const ArterialPkgMeta *m = &s->pkg_meta[idx];
        const ArterialSymEntry *e = sym_table_lookup_locked(m, src, name_len, hash);
        if (e) {
            status = e->exported ? 2ULL : 1ULL;
            found_sym = e->sym;
        } else {
            for (uint64_t i = 0; i < m->uses_len; i++) {
                uint64_t u = m->uses[i];
                if (u < s->pkg_cap) {
                    const ArterialSymEntry *ue = sym_table_lookup_locked(&s->pkg_meta[u], src, name_len, hash);
                    if (ue && ue->exported) {
                        status = 3ULL;
                        found_sym = ue->sym;
                        break;
                    }
                }
            }
        }
    }
    pthread_mutex_unlock(&s->meta_mutex);
    if (sym_out_ptr) {
        memcpy((void *)(uintptr_t)sym_out_ptr, &found_sym, sizeof(found_sym));
    }
    return status;
}

static void pending_sym_push_locked(ArterialShared *s, uint64_t pkg_idx, uint64_t sym, uint64_t entry_bits) {
    uint64_t len = atomic_load_explicit(&s->pending_syms_len, memory_order_relaxed);
    if (len == s->pending_syms_cap) {
        uint64_t next_cap = s->pending_syms_cap ? s->pending_syms_cap * 2 : 64;
        ArterialPendingSym *next = (ArterialPendingSym *)realloc(s->pending_syms, (size_t)(next_cap * sizeof(ArterialPendingSym)));
        if (!next) return;
        s->pending_syms = next;
        s->pending_syms_cap = next_cap;
    }
    s->pending_syms[len].pkg_idx = pkg_idx;
    s->pending_syms[len].sym = sym;
    s->pending_syms[len].entry_bits = entry_bits;
    atomic_store_explicit(&s->pending_syms_len, len + 1, memory_order_release);
}

uint64_t arterial_sym_pending_len(uint64_t sp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    return atomic_load_explicit(&s->pending_syms_len, memory_order_acquire);
}

// Pops one pending symbol entry into out[0]=pkg_idx, out[1]=sym, out[2]=entry_bits.
// Returns 1 if an entry was popped, 0 if empty.
uint64_t arterial_sym_pending_pop(uint64_t sp, uint64_t out_ptr) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    if (!out_ptr) return 0;
    uint64_t *out = (uint64_t *)(uintptr_t)out_ptr;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t len = atomic_load_explicit(&s->pending_syms_len, memory_order_relaxed);
    if (len == 0) {
        pthread_mutex_unlock(&s->meta_mutex);
        return 0;
    }
    len--;
    ArterialPendingSym e = s->pending_syms[len];
    atomic_store_explicit(&s->pending_syms_len, len, memory_order_release);
    pthread_mutex_unlock(&s->meta_mutex);
    out[0] = e.pkg_idx;
    out[1] = e.sym;
    out[2] = e.entry_bits;
    return 1;
}

static inline uint64_t make_header(uint64_t kind, uint64_t values, uint64_t bytes) {
    return ARTERIAL_TAG_HEADER | (kind << 4) | (values << 8) | (bytes << 36);
}

static inline uint64_t sym_obj_size(uint64_t h) {
    uint64_t values = (h >> 8) & ((1ULL << 28) - 1ULL);
    uint64_t bytes = h >> 36;
    return (8ULL + values * 8ULL + bytes + 15ULL) / 16ULL * 16ULL;
}

static uint64_t sym_chunk_alloc_locked(ArterialShared *s, uint64_t min_bytes) {
    uint64_t page = 4096ULL;
    uint64_t cap = ARTERIAL_SYM_CHUNK_BYTES;
    if (min_bytes > cap) {
        if (min_bytes > UINT64_MAX - page) return UINT64_MAX;
        cap = (min_bytes + page - 1ULL) / page * page;
    }
    void *mem = map_anon(cap);
    if (!mem) return UINT64_MAX;
    if (s->sym_chunks_len == s->sym_chunks_cap) {
        uint64_t new_cap = s->sym_chunks_cap ? s->sym_chunks_cap * 2ULL : 8ULL;
        ArterialSymChunk *next = (ArterialSymChunk *)realloc(s->sym_chunks, (size_t)(new_cap * sizeof(ArterialSymChunk)));
        if (!next) {
            munmap(mem, (size_t)cap);
            return UINT64_MAX;
        }
        s->sym_chunks = next;
        s->sym_chunks_cap = new_cap;
    }
    uint64_t idx = s->sym_chunks_len;
    s->sym_chunks[idx].base = (uint64_t)(uintptr_t)mem;
    s->sym_chunks[idx].used = 0ULL;
    s->sym_chunks[idx].cap = cap;
    s->sym_chunks[idx].base_num = s->sym_next_base_num;
    s->sym_next_base_num += cap / 16ULL;
    s->sym_chunks_len = idx + 1ULL;
    return idx;
}

uint64_t arterial_sym_chunk_count(uint64_t sp) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    return s ? s->sym_chunks_len : 0ULL;
}

uint64_t arterial_sym_chunk_get(uint64_t sp, uint64_t idx, uint64_t field) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    if (!s || idx >= s->sym_chunks_len) return 0ULL;
    switch (field) {
        case 0: return s->sym_chunks[idx].base;
        case 1: return s->sym_chunks[idx].used;
        case 2: return s->sym_chunks[idx].cap;
        case 3: return s->sym_chunks[idx].base_num;
        default: return 0ULL;
    }
}

void arterial_sym_chunk_set_used(uint64_t sp, uint64_t idx, uint64_t used) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    if (!s || idx >= s->sym_chunks_len) return;
    s->sym_chunks[idx].used = used;
}

uint64_t arterial_sym_chunk_alloc(uint64_t sp, uint64_t min_bytes) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    if (!s) return UINT64_MAX;
    uint64_t idx = sym_chunk_alloc_locked(s, min_bytes);
    return idx;
}

// Looks up or creates & interns a symbol in package `idx` under `meta_mutex`.
// Returns:
//   1 = found INTERNAL
//   2 = found EXTERNAL
//   3 = found INHERITED
//   4 = newly created, inserted into C mirror, and queued in pending_syms for main sync
//   0 = refused (invalid/deleted package, CL/ARTERIAL absent symbol, or symbol_space full)
uint64_t arterial_sym_table_intern(uint64_t sp, uint64_t idx, uint64_t name_ptr, uint64_t name_len, uint64_t sym_out_ptr) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    if (!name_ptr) return 0;
    const char *src = (const char *)(uintptr_t)name_ptr;
    uint64_t hash = fnv1a_bytes(src, name_len);

    pthread_mutex_lock(&s->meta_mutex);
    if (idx == 0 || idx >= s->pkg_cap || !s->pkg_meta || s->pkg_meta[idx].is_deleted) {
        pthread_mutex_unlock(&s->meta_mutex);
        return 0;
    }

    ArterialPkgMeta *m = &s->pkg_meta[idx];
    const ArterialSymEntry *e = sym_table_lookup_locked(m, src, name_len, hash);
    if (e) {
        uint64_t status = e->exported ? 2ULL : 1ULL;
        uint64_t sym = e->sym;
        pthread_mutex_unlock(&s->meta_mutex);
        if (sym_out_ptr) memcpy((void *)(uintptr_t)sym_out_ptr, &sym, sizeof(sym));
        return status;
    }
    for (uint64_t i = 0; i < m->uses_len; i++) {
        uint64_t u = m->uses[i];
        if (u < s->pkg_cap) {
            const ArterialSymEntry *ue = sym_table_lookup_locked(&s->pkg_meta[u], src, name_len, hash);
            if (ue && ue->exported) {
                uint64_t sym = ue->sym;
                pthread_mutex_unlock(&s->meta_mutex);
                if (sym_out_ptr) memcpy((void *)(uintptr_t)sym_out_ptr, &sym, sizeof(sym));
                return 3ULL;
            }
        }
    }

    // Refuse creating brand-new absent symbols in COMMON-LISP or ARTERIAL.
    if (idx == ARTERIAL_COMMON_LISP_PKG || idx == ARTERIAL_ARTERIAL_PKG) {
        pthread_mutex_unlock(&s->meta_mutex);
        return 0;
    }

    // Sanity check: a single symbol name must fit in ARTERIAL_SYMBOL_BYTES.
    if (name_len >= ARTERIAL_SYMBOL_BYTES) {
        pthread_mutex_unlock(&s->meta_mutex);
        return 0;
    }
    uint64_t sym_h = make_header(ARTERIAL_KIND_SYMBOL, ARTERIAL_SYMBOL_VALUES, 0ULL);
    uint64_t sym_sz = sym_obj_size(sym_h); // 48 bytes
    uint64_t name_h = make_header(ARTERIAL_KIND_BYTES, 0ULL, name_len);
    uint64_t name_sz = sym_obj_size(name_h);
    uint64_t need = sym_sz + name_sz;
    uint64_t at = 0ULL;
    uint64_t chunk_idx = UINT64_MAX;
    uint64_t new_used = 0ULL;
    if (s->symbol_bytes_used + need <= ARTERIAL_SYMBOL_BYTES) {
        at = s->symbol_space + s->symbol_bytes_used;
        new_used = s->symbol_bytes_used + need;
    } else {
        for (uint64_t ci = s->sym_chunks_len; ci > 0; ci--) {
            ArterialSymChunk *ch = &s->sym_chunks[ci - 1];
            if (ch->used + need <= ch->cap) {
                at = ch->base + ch->used;
                new_used = ch->used + need;
                chunk_idx = ci - 1;
                break;
            }
        }
        if (at == 0ULL) {
            uint64_t ci = sym_chunk_alloc_locked(s, need);
            if (ci == UINT64_MAX) {
                pthread_mutex_unlock(&s->meta_mutex);
                return 0;
            }
            ArterialSymChunk *ch = &s->sym_chunks[ci];
            at = ch->base;
            new_used = need;
            chunk_idx = ci;
        }
    }

    // Initialize the entire non-moving symbol and name object before advancing bump offset.
    uint64_t name_at = at + sym_sz;
    memset((void *)(uintptr_t)name_at, 0, (size_t)name_sz);
    memcpy((void *)(uintptr_t)name_at, &name_h, sizeof(name_h));
    if (name_len > 0) {
        memcpy((void *)(uintptr_t)(name_at + 8ULL), src, (size_t)name_len);
    }

    uint64_t sym = at + ARTERIAL_TAG_SYMBOL;
    uint64_t name_obj = name_at + ARTERIAL_TAG_OBJECT;
    uint64_t marks = (idx == ARTERIAL_KEYWORD_PKG) ? ARTERIAL_KEYWORD_FLAG
                   : (idx == ARTERIAL_INTERNAL_PKG) ? ARTERIAL_INTERNAL_FLAG : 0ULL;
    uint64_t sym_flags = marks | (idx << ARTERIAL_PACKAGE_SHIFT);
    uint64_t entry_bits = (idx == ARTERIAL_KEYWORD_PKG) ? ARTERIAL_EXPORTED_BIT : 0ULL;
    uint64_t val = (idx == ARTERIAL_KEYWORD_PKG) ? sym : s->undefined;
    uint64_t zero = 0ULL;

    memcpy((void *)(uintptr_t)at, &sym_h, sizeof(sym_h));
    memcpy((void *)(uintptr_t)(at + ARTERIAL_SYMBOL_NAME), &name_obj, sizeof(name_obj));
    memcpy((void *)(uintptr_t)(at + ARTERIAL_SYMBOL_FUNCTION), &s->undefined, sizeof(s->undefined));
    memcpy((void *)(uintptr_t)(at + ARTERIAL_SYMBOL_MACRO), &zero, sizeof(zero));
    memcpy((void *)(uintptr_t)(at + ARTERIAL_SYMBOL_FLAGS), &sym_flags, sizeof(sym_flags));
    memcpy((void *)(uintptr_t)(at + ARTERIAL_SYMBOL_VALUE), &val, sizeof(val));

    // Ensure all symbol fields are visible before STW GC or other readers observe the new bump.
    atomic_thread_fence(memory_order_release);
    if (chunk_idx == UINT64_MAX) {
        s->symbol_bytes_used = new_used;
    } else {
        s->sym_chunks[chunk_idx].used = new_used;
    }
    s->symbol_count += 1;

    // Insert into C mirror table.
    if (m->syms_cap == 0 || (m->syms_len + 1) * 10 >= m->syms_cap * 7) {
        sym_table_grow_locked(m);
    }
    if (m->syms && m->syms_cap > 0) {
        uint64_t mask = m->syms_cap - 1;
        uint64_t pos = hash & mask;
        while (m->syms[pos].used) pos = (pos + 1) & mask;
        char *dup = (char *)malloc((size_t)name_len + 1);
        if (dup) {
            if (name_len > 0) memcpy(dup, src, (size_t)name_len);
            dup[name_len] = '\0';
            m->syms[pos].name = dup;
            m->syms[pos].len = name_len;
            m->syms[pos].hash = hash;
            m->syms[pos].sym = sym;
            m->syms[pos].exported = (uint32_t)(entry_bits != 0);
            m->syms[pos].used = 1;
            m->syms_len++;
        }
    }

    // Queue for main thread to drain into rt.packages[idx].names.
    pending_sym_push_locked(s, idx, sym, entry_bits);

    pthread_mutex_unlock(&s->meta_mutex);
    if (sym_out_ptr) memcpy((void *)(uintptr_t)sym_out_ptr, &sym, sizeof(sym));
    return 4ULL;
}

// =========================================================================
// Shared condition / structure metadata mirror (guarded by meta_mutex)
// =========================================================================

static int ensure_cond_cap_locked(ArterialShared *s, uint64_t idx) {
    if (idx < s->cond_types_cap && s->cond_types) return 1;
    uint64_t next_cap = s->cond_types_cap ? s->cond_types_cap : 64;
    while (next_cap <= idx) next_cap *= 2;
    ArterialCondType *next = (ArterialCondType *)realloc(s->cond_types, (size_t)(next_cap * sizeof(ArterialCondType)));
    if (!next) return 0;
    memset(next + s->cond_types_cap, 0, (size_t)((next_cap - s->cond_types_cap) * sizeof(ArterialCondType)));
    s->cond_types = next;
    s->cond_types_cap = next_cap;
    return 1;
}

static void copy_u64_arr(uint64_t **dst, uint64_t *dst_len, uint64_t src_ptr, uint64_t src_len) {
    free(*dst);
    *dst = NULL;
    *dst_len = 0;
    if (src_ptr && src_len > 0) {
        uint64_t *copy = (uint64_t *)malloc((size_t)(src_len * sizeof(uint64_t)));
        if (copy) {
            memcpy(copy, (const void *)(uintptr_t)src_ptr, (size_t)(src_len * sizeof(uint64_t)));
            *dst = copy;
            *dst_len = src_len;
        }
    }
}

void arterial_cond_set_globals(uint64_t sp, uint64_t base, uint64_t prog_error_text, uint64_t unbound_sym, uint64_t unknown_sym) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    s->cond_base = base;
    s->cond_prog_error_text = prog_error_text;
    s->cond_unbound_sym = unbound_sym;
    s->cond_unknown_sym = unknown_sym;
    pthread_mutex_unlock(&s->meta_mutex);
}

uint64_t arterial_cond_get_global(uint64_t sp, uint64_t which) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t out = 0;
    switch (which) {
        case 0: out = s->cond_base; break;
        case 1: out = s->cond_prog_error_text; break;
        case 2: out = s->cond_unbound_sym; break;
        case 3: out = s->cond_unknown_sym; break;
        case 4: out = s->cond_types_len; break;
        default: break;
    }
    pthread_mutex_unlock(&s->meta_mutex);
    return out;
}

void arterial_cond_set_row(uint64_t sp, uint64_t idx, uint64_t name, uint64_t parent,
                           uint64_t is_condition, uint64_t is_gone, uint64_t defaults, uint64_t report) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    if (!ensure_cond_cap_locked(s, idx)) {
        pthread_mutex_unlock(&s->meta_mutex);
        return;
    }
    ArterialCondType *ct = &s->cond_types[idx];
    ct->name = name;
    ct->parent = parent;
    ct->is_condition = (uint32_t)(is_condition != 0);
    ct->is_gone = (uint32_t)(is_gone != 0);
    ct->defaults = defaults;
    ct->report = report;
    if (idx + 1 > s->cond_types_len) s->cond_types_len = idx + 1;
    pthread_mutex_unlock(&s->meta_mutex);
}

void arterial_cond_set_arr(uint64_t sp, uint64_t idx, uint64_t which, uint64_t ptr, uint64_t len) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    if (!ensure_cond_cap_locked(s, idx)) {
        pthread_mutex_unlock(&s->meta_mutex);
        return;
    }
    ArterialCondType *ct = &s->cond_types[idx];
    switch (which) {
        case 0: copy_u64_arr(&ct->slots, &ct->slots_len, ptr, len); break;
        case 1: copy_u64_arr(&ct->ancestors, &ct->ancestors_len, ptr, len); break;
        case 2: copy_u64_arr(&ct->plan, &ct->plan_len, ptr, len); break;
        case 3: copy_u64_arr(&ct->own_inits, &ct->own_inits_len, ptr, len); break;
        default: break;
    }
    if (idx + 1 > s->cond_types_len) s->cond_types_len = idx + 1;
    pthread_mutex_unlock(&s->meta_mutex);
}

uint64_t arterial_cond_get_field(uint64_t sp, uint64_t idx, uint64_t which) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t out = 0;
    if (idx < s->cond_types_len) {
        const ArterialCondType *ct = &s->cond_types[idx];
        switch (which) {
            case 0: out = ct->name; break;
            case 1: out = ct->parent; break;
            case 2: out = ct->is_condition; break;
            case 3: out = ct->is_gone; break;
            case 4: out = ct->defaults; break;
            case 5: out = ct->report; break;
            default: break;
        }
    }
    pthread_mutex_unlock(&s->meta_mutex);
    return out;
}

uint64_t arterial_cond_find_number(uint64_t sp, uint64_t sym, uint64_t require_condition) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t out = 0;
    for (uint64_t i = 0; i < s->cond_types_len; i++) {
        if (!s->cond_types[i].is_gone && s->cond_types[i].name == sym) {
            if (!require_condition || s->cond_types[i].is_condition) out = i;
            break;
        }
    }
    pthread_mutex_unlock(&s->meta_mutex);
    return out;
}

static uint64_t cond_arr_len_locked(const ArterialCondType *ct, uint64_t which) {
    switch (which) {
        case 0: return ct->slots_len;
        case 1: return ct->ancestors_len;
        case 2: return ct->plan_len;
        case 3: return ct->own_inits_len;
        default: return 0;
    }
}

static const uint64_t *cond_arr_ptr_locked(const ArterialCondType *ct, uint64_t which) {
    switch (which) {
        case 0: return ct->slots;
        case 1: return ct->ancestors;
        case 2: return ct->plan;
        case 3: return ct->own_inits;
        default: return NULL;
    }
}

uint64_t arterial_cond_arr_len(uint64_t sp, uint64_t idx, uint64_t which) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t out = (idx < s->cond_types_len) ? cond_arr_len_locked(&s->cond_types[idx], which) : 0;
    pthread_mutex_unlock(&s->meta_mutex);
    return out;
}

uint64_t arterial_cond_arr_get(uint64_t sp, uint64_t idx, uint64_t which, uint64_t elem) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t out = 0;
    if (idx < s->cond_types_len) {
        const uint64_t *arr = cond_arr_ptr_locked(&s->cond_types[idx], which);
        uint64_t len = cond_arr_len_locked(&s->cond_types[idx], which);
        if (arr && elem < len) out = arr[elem];
    }
    pthread_mutex_unlock(&s->meta_mutex);
    return out;
}

uint64_t arterial_cond_arr_contains(uint64_t sp, uint64_t idx, uint64_t which, uint64_t val) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t found = 0;
    if (idx < s->cond_types_len) {
        const uint64_t *arr = cond_arr_ptr_locked(&s->cond_types[idx], which);
        uint64_t len = cond_arr_len_locked(&s->cond_types[idx], which);
        for (uint64_t i = 0; i < len; i++) {
            if (arr[i] == val) { found = 1; break; }
        }
    }
    pthread_mutex_unlock(&s->meta_mutex);
    return found;
}

uint64_t arterial_cond_is_under(uint64_t sp, uint64_t n, uint64_t other) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t at = n;
    uint64_t steps = 0;
    while (at != 0 && at != other && at < s->cond_types_len && steps < s->cond_types_len) {
        at = s->cond_types[at].parent;
        steps++;
    }
    uint64_t out = (at != 0 && at == other) ? 1 : 0;
    pthread_mutex_unlock(&s->meta_mutex);
    return out;
}

uint64_t arterial_cond_inherited_report(uint64_t sp, uint64_t idx, uint64_t nil_v) {
    ArterialShared *s = (ArterialShared *)(uintptr_t)sp;
    pthread_mutex_lock(&s->meta_mutex);
    uint64_t out = nil_v;
    if (idx < s->cond_types_len) {
        const ArterialCondType *ct = &s->cond_types[idx];
        for (uint64_t i = 0; i < ct->ancestors_len; i++) {
            uint64_t a = ct->ancestors[i];
            if (a < s->cond_types_len && s->cond_types[a].report != nil_v && s->cond_types[a].report != 0) {
                out = s->cond_types[a].report;
                break;
            }
        }
    }
    pthread_mutex_unlock(&s->meta_mutex);
    return out;
}
