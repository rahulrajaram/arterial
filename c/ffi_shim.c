// C11/libffi shim for Arterial general CFFI/FFI runtime.
// Uses dlopen/dlsym/dlclose, C-heap calloc/free, memcpy-safe peek/poke,
// and libffi (ffi_prep_cif / ffi_call) for dynamic foreign calls.
// Blocking safety (gc_enter_blocked / gc_leave_blocked) is handled by
// the Blood caller in src/ffi.blood right around arterial_ffi_call.

#include <dlfcn.h>
#include <errno.h>
#include <ffi.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ART_FFI_DEFAULT_HANDLE 1ULL
#define ART_FFI_MAX_ARGS       64u

#define ART_FFI_VOID    0u
#define ART_FFI_INT8    1u
#define ART_FFI_UINT8   2u
#define ART_FFI_INT16   3u
#define ART_FFI_UINT16  4u
#define ART_FFI_INT32   5u
#define ART_FFI_UINT32  6u
#define ART_FFI_INT64   7u
#define ART_FFI_UINT64  8u
#define ART_FFI_FLOAT   9u
#define ART_FFI_DOUBLE  10u
#define ART_FFI_POINTER 11u
#define ART_FFI_STRING  12u

static void set_err(char *errbuf, uint64_t errlen, const char *msg) {
    if (!errbuf || errlen == 0) return;
    if (!msg) {
        errbuf[0] = '\0';
        return;
    }
    size_t n = strlen(msg);
    if (n >= (size_t)errlen) n = (size_t)errlen - 1;
    memcpy(errbuf, msg, n);
    errbuf[n] = '\0';
}

static ffi_type *type_for_code(uint32_t code) {
    switch (code) {
        case ART_FFI_VOID:    return &ffi_type_void;
        case ART_FFI_INT8:    return &ffi_type_sint8;
        case ART_FFI_UINT8:   return &ffi_type_uint8;
        case ART_FFI_INT16:   return &ffi_type_sint16;
        case ART_FFI_UINT16:  return &ffi_type_uint16;
        case ART_FFI_INT32:   return &ffi_type_sint32;
        case ART_FFI_UINT32:  return &ffi_type_uint32;
        case ART_FFI_INT64:   return &ffi_type_sint64;
        case ART_FFI_UINT64:  return &ffi_type_uint64;
        case ART_FFI_FLOAT:   return &ffi_type_float;
        case ART_FFI_DOUBLE:  return &ffi_type_double;
        case ART_FFI_POINTER: return &ffi_type_pointer;
        case ART_FFI_STRING:  return &ffi_type_pointer;
        default:              return NULL;
    }
}

uint64_t arterial_ffi_open(const char *path, char *errbuf, uint64_t errlen) {
    set_err(errbuf, errlen, NULL);
    if (!path || path[0] == '\0') {
        return ART_FFI_DEFAULT_HANDLE;
    }
    (void)dlerror();
    void *h = dlopen(path, RTLD_LAZY | RTLD_GLOBAL);
    if (!h) {
        const char *err = dlerror();
        set_err(errbuf, errlen, err ? err : "dlopen failed");
        return 0;
    }
    return (uint64_t)(uintptr_t)h;
}

int32_t arterial_ffi_close(uint64_t handle, char *errbuf, uint64_t errlen) {
    set_err(errbuf, errlen, NULL);
    if (handle == 0 || handle == ART_FFI_DEFAULT_HANDLE) {
        return 0;
    }
    (void)dlerror();
    int rc = dlclose((void *)(uintptr_t)handle);
    if (rc != 0) {
        const char *err = dlerror();
        set_err(errbuf, errlen, err ? err : "dlclose failed");
        return -1;
    }
    return 0;
}

uint64_t arterial_ffi_sym(uint64_t handle, const char *name, char *errbuf, uint64_t errlen) {
    set_err(errbuf, errlen, NULL);
    if (!name || name[0] == '\0') {
        set_err(errbuf, errlen, "symbol name must not be empty");
        return 0;
    }
    void *h = (handle == 0 || handle == ART_FFI_DEFAULT_HANDLE)
                  ? RTLD_DEFAULT
                  : (void *)(uintptr_t)handle;
    (void)dlerror();
    void *sym = dlsym(h, name);
    const char *err = dlerror();
    if (err != NULL) {
        set_err(errbuf, errlen, err);
        return 0;
    }
    return (uint64_t)(uintptr_t)sym;
}

uint64_t arterial_ffi_alloc(uint64_t bytes) {
    size_t sz = (bytes == 0) ? 1u : (size_t)bytes;
    void *p = calloc(1u, sz);
    return (uint64_t)(uintptr_t)p;
}

void arterial_ffi_free(uint64_t ptr) {
    if (ptr != 0) {
        free((void *)(uintptr_t)ptr);
    }
}

static _Thread_local int32_t g_last_ffi_errno = 0;

int32_t arterial_ffi_errno(void) {
    return g_last_ffi_errno;
}

int32_t arterial_ffi_write_bytes(uint64_t ptr, const uint8_t *src, uint64_t len) {
    if (ptr == 0) return -1;
    if (len > 0 && src != NULL) {
        memcpy((void *)(uintptr_t)ptr, src, (size_t)len);
    }
    return 0;
}

uint64_t arterial_ffi_cstr_len(uint64_t ptr, uint64_t max_len) {
    if (ptr == 0) return 0;
    if (max_len == 0) return (uint64_t)strlen((const char *)(uintptr_t)ptr);
    return (uint64_t)strnlen((const char *)(uintptr_t)ptr, (size_t)max_len);
}

int32_t arterial_ffi_peek(uint64_t ptr, uint32_t type_code, uint64_t *out_bits) {
    if (ptr == 0 || !out_bits) return -1;
    const void *src = (const void *)(uintptr_t)ptr;
    switch (type_code) {
        case ART_FFI_INT8: {
            int8_t v;
            memcpy(&v, src, sizeof(v));
            *out_bits = (uint64_t)(int64_t)v;
            return 0;
        }
        case ART_FFI_UINT8: {
            uint8_t v;
            memcpy(&v, src, sizeof(v));
            *out_bits = (uint64_t)v;
            return 0;
        }
        case ART_FFI_INT16: {
            int16_t v;
            memcpy(&v, src, sizeof(v));
            *out_bits = (uint64_t)(int64_t)v;
            return 0;
        }
        case ART_FFI_UINT16: {
            uint16_t v;
            memcpy(&v, src, sizeof(v));
            *out_bits = (uint64_t)v;
            return 0;
        }
        case ART_FFI_INT32: {
            int32_t v;
            memcpy(&v, src, sizeof(v));
            *out_bits = (uint64_t)(int64_t)v;
            return 0;
        }
        case ART_FFI_UINT32: {
            uint32_t v;
            memcpy(&v, src, sizeof(v));
            *out_bits = (uint64_t)v;
            return 0;
        }
        case ART_FFI_INT64: {
            int64_t v;
            memcpy(&v, src, sizeof(v));
            *out_bits = (uint64_t)v;
            return 0;
        }
        case ART_FFI_UINT64: {
            uint64_t v;
            memcpy(&v, src, sizeof(v));
            *out_bits = v;
            return 0;
        }
        case ART_FFI_FLOAT: {
            uint32_t v;
            memcpy(&v, src, sizeof(v));
            *out_bits = (uint64_t)v;
            return 0;
        }
        case ART_FFI_DOUBLE: {
            uint64_t v;
            memcpy(&v, src, sizeof(v));
            *out_bits = v;
            return 0;
        }
        case ART_FFI_POINTER:
        case ART_FFI_STRING: {
            void *p;
            memcpy(&p, src, sizeof(p));
            *out_bits = (uint64_t)(uintptr_t)p;
            return 0;
        }
        default:
            return -1;
    }
}

int32_t arterial_ffi_poke(uint64_t ptr, uint32_t type_code, uint64_t bits) {
    if (ptr == 0) return -1;
    void *dst = (void *)(uintptr_t)ptr;
    switch (type_code) {
        case ART_FFI_INT8: {
            int8_t v = (int8_t)(int64_t)bits;
            memcpy(dst, &v, sizeof(v));
            return 0;
        }
        case ART_FFI_UINT8: {
            uint8_t v = (uint8_t)bits;
            memcpy(dst, &v, sizeof(v));
            return 0;
        }
        case ART_FFI_INT16: {
            int16_t v = (int16_t)(int64_t)bits;
            memcpy(dst, &v, sizeof(v));
            return 0;
        }
        case ART_FFI_UINT16: {
            uint16_t v = (uint16_t)bits;
            memcpy(dst, &v, sizeof(v));
            return 0;
        }
        case ART_FFI_INT32: {
            int32_t v = (int32_t)(int64_t)bits;
            memcpy(dst, &v, sizeof(v));
            return 0;
        }
        case ART_FFI_UINT32: {
            uint32_t v = (uint32_t)bits;
            memcpy(dst, &v, sizeof(v));
            return 0;
        }
        case ART_FFI_INT64: {
            int64_t v = (int64_t)bits;
            memcpy(dst, &v, sizeof(v));
            return 0;
        }
        case ART_FFI_UINT64: {
            uint64_t v = bits;
            memcpy(dst, &v, sizeof(v));
            return 0;
        }
        case ART_FFI_FLOAT: {
            uint32_t v = (uint32_t)bits;
            memcpy(dst, &v, sizeof(v));
            return 0;
        }
        case ART_FFI_DOUBLE: {
            uint64_t v = bits;
            memcpy(dst, &v, sizeof(v));
            return 0;
        }
        case ART_FFI_POINTER:
        case ART_FFI_STRING: {
            void *p = (void *)(uintptr_t)bits;
            memcpy(dst, &p, sizeof(p));
            return 0;
        }
        default:
            return -1;
    }
}

typedef union ArtFfiSlot {
    int8_t   i8;
    uint8_t  u8;
    int16_t  i16;
    uint16_t u16;
    int32_t  i32;
    uint32_t u32;
    int64_t  i64;
    uint64_t u64;
    float    f;
    double   d;
    void    *p;
} ArtFfiSlot;

int32_t arterial_ffi_call(uint64_t fn_ptr, uint32_t ret_type,
                          const uint32_t *arg_types, uint32_t n_args,
                          const uint64_t *arg_values, uint64_t *ret_out,
                          char *errbuf, uint64_t errlen) {
    set_err(errbuf, errlen, NULL);
    if (fn_ptr == 0) {
        set_err(errbuf, errlen, "cannot call NULL function pointer");
        return -1;
    }
    if (n_args > ART_FFI_MAX_ARGS) {
        set_err(errbuf, errlen, "too many foreign call arguments (max 64)");
        return -1;
    }
    ffi_type *rtype = type_for_code(ret_type);
    if (!rtype) {
        set_err(errbuf, errlen, "unsupported foreign return type");
        return -1;
    }

    ffi_type *atypes[ART_FFI_MAX_ARGS];
    ArtFfiSlot slots[ART_FFI_MAX_ARGS];
    void *avalues[ART_FFI_MAX_ARGS];

    for (uint32_t i = 0; i < n_args; i++) {
        uint32_t code = arg_types[i];
        if (code == ART_FFI_VOID) {
            set_err(errbuf, errlen, ":void is not valid as a foreign argument type");
            return -1;
        }
        ffi_type *at = type_for_code(code);
        if (!at) {
            set_err(errbuf, errlen, "unsupported foreign argument type");
            return -1;
        }
        atypes[i] = at;
        uint64_t raw = arg_values[i];
        switch (code) {
            case ART_FFI_INT8:    slots[i].i8  = (int8_t)(int64_t)raw; avalues[i] = &slots[i].i8;  break;
            case ART_FFI_UINT8:   slots[i].u8  = (uint8_t)raw;         avalues[i] = &slots[i].u8;  break;
            case ART_FFI_INT16:   slots[i].i16 = (int16_t)(int64_t)raw;avalues[i] = &slots[i].i16; break;
            case ART_FFI_UINT16:  slots[i].u16 = (uint16_t)raw;        avalues[i] = &slots[i].u16; break;
            case ART_FFI_INT32:   slots[i].i32 = (int32_t)(int64_t)raw;avalues[i] = &slots[i].i32; break;
            case ART_FFI_UINT32:  slots[i].u32 = (uint32_t)raw;        avalues[i] = &slots[i].u32; break;
            case ART_FFI_INT64:   slots[i].i64 = (int64_t)raw;         avalues[i] = &slots[i].i64; break;
            case ART_FFI_UINT64:  slots[i].u64 = raw;                  avalues[i] = &slots[i].u64; break;
            case ART_FFI_FLOAT: {
                uint32_t bits = (uint32_t)raw;
                memcpy(&slots[i].f, &bits, sizeof(float));
                avalues[i] = &slots[i].f;
                break;
            }
            case ART_FFI_DOUBLE: {
                memcpy(&slots[i].d, &raw, sizeof(double));
                avalues[i] = &slots[i].d;
                break;
            }
            case ART_FFI_POINTER:
            case ART_FFI_STRING:
                slots[i].p = (void *)(uintptr_t)raw;
                avalues[i] = &slots[i].p;
                break;
            default:
                set_err(errbuf, errlen, "unsupported foreign argument type");
                return -1;
        }
    }

    ffi_cif cif;
    if (ffi_prep_cif(&cif, FFI_DEFAULT_ABI, n_args, rtype, atypes) != FFI_OK) {
        set_err(errbuf, errlen, "ffi_prep_cif failed");
        return -1;
    }

    union {
        ffi_arg  u;
        ffi_sarg s;
        float    f;
        double   d;
        void    *p;
    } rval;
    memset(&rval, 0, sizeof(rval));

    ffi_call(&cif, (void (*)(void))(uintptr_t)fn_ptr, &rval, avalues);
    g_last_ffi_errno = (int32_t)errno;

    if (ret_out) {
        switch (ret_type) {
            case ART_FFI_VOID:    *ret_out = 0; break;
            case ART_FFI_INT8:    *ret_out = (uint64_t)(int64_t)(int8_t)rval.s; break;
            case ART_FFI_UINT8:   *ret_out = (uint64_t)(uint8_t)rval.u; break;
            case ART_FFI_INT16:   *ret_out = (uint64_t)(int64_t)(int16_t)rval.s; break;
            case ART_FFI_UINT16:  *ret_out = (uint64_t)(uint16_t)rval.u; break;
            case ART_FFI_INT32:   *ret_out = (uint64_t)(int64_t)(int32_t)rval.s; break;
            case ART_FFI_UINT32:  *ret_out = (uint64_t)(uint32_t)rval.u; break;
            case ART_FFI_INT64:   *ret_out = (uint64_t)(int64_t)rval.s; break;
            case ART_FFI_UINT64:  *ret_out = (uint64_t)rval.u; break;
            case ART_FFI_FLOAT: {
                uint32_t bits = 0;
                memcpy(&bits, &rval.f, sizeof(uint32_t));
                *ret_out = (uint64_t)bits;
                break;
            }
            case ART_FFI_DOUBLE: {
                uint64_t bits = 0;
                memcpy(&bits, &rval.d, sizeof(uint64_t));
                *ret_out = bits;
                break;
            }
            case ART_FFI_POINTER:
            case ART_FFI_STRING:
                *ret_out = (uint64_t)(uintptr_t)rval.p;
                break;
            default:
                *ret_out = 0;
                break;
        }
    }
    return 0;
}

// =========================================================================
// GC-rooted libffi closure callbacks
// =========================================================================

#define ART_FFI_CB_MAX_DEPTH 16u

typedef struct ArtFfiCallback {
    int      in_use;
    uint64_t idx;
    ffi_closure *closure;
    void    *code_ptr;
    ffi_cif  cif;
    ffi_type *arg_types[ART_FFI_MAX_ARGS];
    uint32_t ret_code;
    uint32_t arg_codes[ART_FFI_MAX_ARGS];
    uint32_t n_args;
    uint64_t lisp_fn;
} ArtFfiCallback;

static pthread_mutex_t g_cb_mutex = PTHREAD_MUTEX_INITIALIZER;
static ArtFfiCallback **g_callbacks = NULL;
static uint64_t g_cb_len = 0;
static uint64_t g_cb_cap = 0;
static _Atomic uint64_t g_unregistered_refusals = 0;

static _Thread_local uint64_t t_cb_state_stack[ART_FFI_CB_MAX_DEPTH][32];
static _Thread_local uint64_t *t_cb_caller_buf[ART_FFI_CB_MAX_DEPTH];
static _Thread_local uint32_t t_cb_depth = 0;
static _Thread_local uint32_t t_cb_overflow = 0;

extern int32_t arterial_ffi_callback_dispatch(uint64_t cb_idx, uint64_t args_ptr, uint64_t ret_ptr);

static void art_ffi_zero_ret(void *ret, uint32_t ret_code) {
    if (!ret) return;
    switch (ret_code) {
        case ART_FFI_VOID:    break;
        case ART_FFI_INT8:    *(ffi_sarg *)ret = 0; break;
        case ART_FFI_UINT8:   *(ffi_arg *)ret = 0; break;
        case ART_FFI_INT16:   *(ffi_sarg *)ret = 0; break;
        case ART_FFI_UINT16:  *(ffi_arg *)ret = 0; break;
        case ART_FFI_INT32:   *(ffi_sarg *)ret = 0; break;
        case ART_FFI_UINT32:  *(ffi_arg *)ret = 0; break;
        case ART_FFI_INT64:   *(ffi_sarg *)ret = 0; break;
        case ART_FFI_UINT64:  *(ffi_arg *)ret = 0; break;
        case ART_FFI_FLOAT:   *(float *)ret = 0.0f; break;
        case ART_FFI_DOUBLE:  *(double *)ret = 0.0; break;
        case ART_FFI_POINTER:
        case ART_FFI_STRING:  *(void **)ret = NULL; break;
        default: break;
    }
}

static void art_ffi_closure_handler(ffi_cif *cif, void *ret, void **args, void *user_data) {
    (void)cif;
    int saved_errno = errno;
    ArtFfiCallback *cb = (ArtFfiCallback *)user_data;
    if (!cb || !cb->in_use) {
        if (cb) art_ffi_zero_ret(ret, cb->ret_code);
        errno = saved_errno;
        return;
    }
    if (t_cb_depth == 0 || t_cb_overflow > 0) {
        // Refuse cleanly when invoked from an unregistered foreign OS thread
        // or outside an active Arterial foreign-call. Never touch r13!
        atomic_fetch_add_explicit(&g_unregistered_refusals, 1, memory_order_relaxed);
        art_ffi_zero_ret(ret, cb->ret_code);
        errno = saved_errno;
        return;
    }
    int32_t rc = arterial_ffi_callback_dispatch(
        cb->idx,
        (uint64_t)(uintptr_t)args,
        (uint64_t)(uintptr_t)ret
    );
    if (rc != 0) {
        art_ffi_zero_ret(ret, cb->ret_code);
    }
    errno = saved_errno;
}

int32_t arterial_ffi_cb_create(uint64_t lisp_fn, uint32_t ret_type,
                               const uint32_t *arg_types, uint32_t n_args,
                               uint64_t *out_code_ptr,
                               char *errbuf, uint64_t errlen) {
    set_err(errbuf, errlen, NULL);
    if (!out_code_ptr) {
        set_err(errbuf, errlen, "callback output pointer is NULL");
        return -1;
    }
    if (n_args > ART_FFI_MAX_ARGS) {
        set_err(errbuf, errlen, "too many callback arguments (max 64)");
        return -1;
    }
    ffi_type *rtype = type_for_code(ret_type);
    if (!rtype) {
        set_err(errbuf, errlen, "unsupported callback return type");
        return -1;
    }
    ArtFfiCallback *cb = (ArtFfiCallback *)calloc(1u, sizeof(ArtFfiCallback));
    if (!cb) {
        set_err(errbuf, errlen, "out of C heap memory allocating callback slot");
        return -1;
    }
    cb->ret_code = ret_type;
    cb->n_args = n_args;
    cb->lisp_fn = lisp_fn;
    for (uint32_t i = 0; i < n_args; i++) {
        uint32_t code = arg_types[i];
        if (code == ART_FFI_VOID) {
            free(cb);
            set_err(errbuf, errlen, ":void is not valid as a callback argument type");
            return -1;
        }
        ffi_type *at = type_for_code(code);
        if (!at) {
            free(cb);
            set_err(errbuf, errlen, "unsupported callback argument type");
            return -1;
        }
        cb->arg_codes[i] = code;
        cb->arg_types[i] = at;
    }
    if (ffi_prep_cif(&cb->cif, FFI_DEFAULT_ABI, n_args, rtype, cb->arg_types) != FFI_OK) {
        free(cb);
        set_err(errbuf, errlen, "ffi_prep_cif failed for callback");
        return -1;
    }
    cb->closure = (ffi_closure *)ffi_closure_alloc(sizeof(ffi_closure), &cb->code_ptr);
    if (!cb->closure || !cb->code_ptr) {
        if (cb->closure) ffi_closure_free(cb->closure);
        free(cb);
        set_err(errbuf, errlen, "ffi_closure_alloc failed");
        return -1;
    }
    if (ffi_prep_closure_loc(cb->closure, &cb->cif, art_ffi_closure_handler, cb, cb->code_ptr) != FFI_OK) {
        ffi_closure_free(cb->closure);
        free(cb);
        set_err(errbuf, errlen, "ffi_prep_closure_loc failed");
        return -1;
    }

    pthread_mutex_lock(&g_cb_mutex);
    uint64_t slot = g_cb_len;
    for (uint64_t i = 0; i < g_cb_len; i++) {
        if (!g_callbacks[i]) {
            slot = i;
            break;
        }
    }
    if (slot == g_cb_len) {
        if (g_cb_len == g_cb_cap) {
            uint64_t next_cap = g_cb_cap ? g_cb_cap * 2 : 32;
            ArtFfiCallback **next = (ArtFfiCallback **)realloc(g_callbacks, (size_t)(next_cap * sizeof(ArtFfiCallback *)));
            if (!next) {
                pthread_mutex_unlock(&g_cb_mutex);
                ffi_closure_free(cb->closure);
                free(cb);
                set_err(errbuf, errlen, "out of C heap memory growing callback table");
                return -1;
            }
            g_callbacks = next;
            g_cb_cap = next_cap;
        }
        g_cb_len++;
    }
    cb->idx = slot;
    cb->in_use = 1;
    g_callbacks[slot] = cb;
    *out_code_ptr = (uint64_t)(uintptr_t)cb->code_ptr;
    pthread_mutex_unlock(&g_cb_mutex);
    return 0;
}

int32_t arterial_ffi_cb_free(uint64_t code_ptr) {
    if (code_ptr == 0) return 1;
    pthread_mutex_lock(&g_cb_mutex);
    for (uint64_t i = 0; i < g_cb_len; i++) {
        ArtFfiCallback *cb = g_callbacks[i];
        if (cb && cb->in_use && (uint64_t)(uintptr_t)cb->code_ptr == code_ptr) {
            cb->in_use = 0;
            cb->lisp_fn = 0;
            g_callbacks[i] = NULL;
            pthread_mutex_unlock(&g_cb_mutex);
            ffi_closure_free(cb->closure);
            free(cb);
            return 0;
        }
    }
    pthread_mutex_unlock(&g_cb_mutex);
    return -1;
}

uint64_t arterial_ffi_cb_len(void) {
    pthread_mutex_lock(&g_cb_mutex);
    uint64_t n = g_cb_len;
    pthread_mutex_unlock(&g_cb_mutex);
    return n;
}

uint64_t arterial_ffi_cb_get_fn(uint64_t idx) {
    pthread_mutex_lock(&g_cb_mutex);
    uint64_t fn = 0;
    if (idx < g_cb_len) {
        ArtFfiCallback *cb = g_callbacks[idx];
        if (cb && cb->in_use) fn = cb->lisp_fn;
    }
    pthread_mutex_unlock(&g_cb_mutex);
    return fn;
}

void arterial_ffi_cb_set_fn(uint64_t idx, uint64_t lisp_fn) {
    pthread_mutex_lock(&g_cb_mutex);
    if (idx < g_cb_len) {
        ArtFfiCallback *cb = g_callbacks[idx];
        if (cb && cb->in_use) {
            cb->lisp_fn = lisp_fn;
        }
    }
    pthread_mutex_unlock(&g_cb_mutex);
}

uint32_t arterial_ffi_cb_ret_code(uint64_t idx) {
    pthread_mutex_lock(&g_cb_mutex);
    uint32_t code = (idx < g_cb_len && g_callbacks[idx]) ? g_callbacks[idx]->ret_code : ART_FFI_VOID;
    pthread_mutex_unlock(&g_cb_mutex);
    return code;
}

uint32_t arterial_ffi_cb_n_args(uint64_t idx) {
    pthread_mutex_lock(&g_cb_mutex);
    uint32_t n = (idx < g_cb_len && g_callbacks[idx]) ? g_callbacks[idx]->n_args : 0;
    pthread_mutex_unlock(&g_cb_mutex);
    return n;
}

uint32_t arterial_ffi_cb_arg_code(uint64_t idx, uint32_t arg_idx) {
    pthread_mutex_lock(&g_cb_mutex);
    uint32_t code = ART_FFI_VOID;
    if (idx < g_cb_len && g_callbacks[idx] && arg_idx < g_callbacks[idx]->n_args) {
        code = g_callbacks[idx]->arg_codes[arg_idx];
    }
    pthread_mutex_unlock(&g_cb_mutex);
    return code;
}

uint64_t arterial_ffi_cb_read_arg(uint64_t args_ptr, uint32_t arg_idx, uint32_t type_code) {
    if (args_ptr == 0) return 0;
    void **args = (void **)(uintptr_t)args_ptr;
    const void *src = args[arg_idx];
    if (!src) return 0;
    switch (type_code) {
        case ART_FFI_INT8:   { int8_t v;   memcpy(&v, src, sizeof(v)); return (uint64_t)(int64_t)v; }
        case ART_FFI_UINT8:  { uint8_t v;  memcpy(&v, src, sizeof(v)); return (uint64_t)v; }
        case ART_FFI_INT16:  { int16_t v;  memcpy(&v, src, sizeof(v)); return (uint64_t)(int64_t)v; }
        case ART_FFI_UINT16: { uint16_t v; memcpy(&v, src, sizeof(v)); return (uint64_t)v; }
        case ART_FFI_INT32:  { int32_t v;  memcpy(&v, src, sizeof(v)); return (uint64_t)(int64_t)v; }
        case ART_FFI_UINT32: { uint32_t v; memcpy(&v, src, sizeof(v)); return (uint64_t)v; }
        case ART_FFI_INT64:  { int64_t v;  memcpy(&v, src, sizeof(v)); return (uint64_t)v; }
        case ART_FFI_UINT64: { uint64_t v; memcpy(&v, src, sizeof(v)); return v; }
        case ART_FFI_FLOAT:  { uint32_t v; memcpy(&v, src, sizeof(v)); return (uint64_t)v; }
        case ART_FFI_DOUBLE: { uint64_t v; memcpy(&v, src, sizeof(v)); return v; }
        case ART_FFI_POINTER:
        case ART_FFI_STRING: { void *p;    memcpy(&p, src, sizeof(p)); return (uint64_t)(uintptr_t)p; }
        default: return 0;
    }
}

void arterial_ffi_cb_write_ret(uint64_t ret_ptr, uint32_t type_code, uint64_t bits) {
    if (ret_ptr == 0) return;
    void *dst = (void *)(uintptr_t)ret_ptr;
    switch (type_code) {
        case ART_FFI_VOID:    break;
        case ART_FFI_INT8:    *(ffi_sarg *)dst = (ffi_sarg)(int8_t)(int64_t)bits; break;
        case ART_FFI_UINT8:   *(ffi_arg *)dst  = (ffi_arg)(uint8_t)bits; break;
        case ART_FFI_INT16:   *(ffi_sarg *)dst = (ffi_sarg)(int16_t)(int64_t)bits; break;
        case ART_FFI_UINT16:  *(ffi_arg *)dst  = (ffi_arg)(uint16_t)bits; break;
        case ART_FFI_INT32:   *(ffi_sarg *)dst = (ffi_sarg)(int32_t)(int64_t)bits; break;
        case ART_FFI_UINT32:  *(ffi_arg *)dst  = (ffi_arg)(uint32_t)bits; break;
        case ART_FFI_INT64:   *(ffi_sarg *)dst = (ffi_sarg)(int64_t)bits; break;
        case ART_FFI_UINT64:  *(ffi_arg *)dst  = (ffi_arg)bits; break;
        case ART_FFI_FLOAT: {
            uint32_t b = (uint32_t)bits;
            memcpy(dst, &b, sizeof(float));
            break;
        }
        case ART_FFI_DOUBLE: {
            memcpy(dst, &bits, sizeof(double));
            break;
        }
        case ART_FFI_POINTER:
        case ART_FFI_STRING: {
            void *p = (void *)(uintptr_t)bits;
            memcpy(dst, &p, sizeof(void *));
            break;
        }
        default: break;
    }
}

void arterial_ffi_cb_call_enter(uint64_t state_buf) {
    if (t_cb_depth < ART_FFI_CB_MAX_DEPTH && state_buf != 0) {
        t_cb_caller_buf[t_cb_depth] = (uint64_t *)(uintptr_t)state_buf;
        memcpy(t_cb_state_stack[t_cb_depth], (const void *)(uintptr_t)state_buf, sizeof(t_cb_state_stack[0]));
        t_cb_depth++;
    } else {
        t_cb_overflow++;
    }
}

void arterial_ffi_cb_call_leave(void) {
    if (t_cb_overflow > 0) {
        t_cb_overflow--;
        return;
    }
    if (t_cb_depth > 0) {
        t_cb_depth--;
        if (t_cb_caller_buf[t_cb_depth]) {
            memcpy(t_cb_caller_buf[t_cb_depth], t_cb_state_stack[t_cb_depth], sizeof(t_cb_state_stack[0]));
            t_cb_caller_buf[t_cb_depth] = NULL;
        }
        memset(t_cb_state_stack[t_cb_depth], 0, sizeof(t_cb_state_stack[0]));
    }
}

uint64_t arterial_ffi_cb_active_state(void) {
    if (t_cb_depth == 0 || t_cb_overflow > 0) return 0;
    return (uint64_t)(uintptr_t)t_cb_state_stack[t_cb_depth - 1];
}

uint32_t arterial_ffi_cb_depth(void) {
    return t_cb_overflow > 0 ? 0u : t_cb_depth;
}

uint64_t arterial_ffi_cb_state_at(uint32_t idx) {
    if (t_cb_overflow > 0 || idx >= t_cb_depth) return 0;
    return (uint64_t)(uintptr_t)t_cb_state_stack[idx];
}

uint64_t arterial_ffi_cb_unregistered_refusals(void) {
    return atomic_load_explicit(&g_unregistered_refusals, memory_order_relaxed);
}
