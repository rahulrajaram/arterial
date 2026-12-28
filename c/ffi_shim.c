// C11/libffi shim for Arterial general CFFI/FFI runtime.
// Uses dlopen/dlsym/dlclose, C-heap calloc/free, memcpy-safe peek/poke,
// and libffi (ffi_prep_cif / ffi_call) for dynamic foreign calls.
// Blocking safety (gc_enter_blocked / gc_leave_blocked) is handled by
// the Blood caller in src/ffi.blood right around arterial_ffi_call.

#include <dlfcn.h>
#include <errno.h>
#include <ffi.h>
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

int32_t arterial_ffi_errno(void) {
    return (int32_t)errno;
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
