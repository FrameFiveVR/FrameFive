#ifndef ENG_NET_SCOPE_H
#define ENG_NET_SCOPE_H
#include <stddef.h>
#include <stdint.h>
#ifdef __APPLE__
#define ENG_NET_OPTIONAL __attribute__((weak_import))
#else
#define ENG_NET_OPTIONAL __attribute__((weak))
#endif
#ifdef __cplusplus
extern "C" {
#endif

#define ENG_NET_ADDRS 10
#define ENG_NET_PINS 16
enum eng_net_error { ENG_NET_OK, ENG_NET_CANCELLED, ENG_NET_TIMEOUT, ENG_NET_BLOCKED,
                     ENG_NET_RESOLVE, ENG_NET_LIMIT };
typedef struct eng_net_scope eng_net_scope;
typedef int (*eng_net_resolver_fn)(const char *host, uint32_t *addresses, size_t cap,
                                   size_t *count, const eng_net_scope *scope);
struct eng_net_scope {
    uint64_t deadline_ms;
    int (*stop)(void *);
    uint64_t (*now)(void *);
    int (*allow)(const char *host, uint32_t address, void *);
    void *opaque;
    eng_net_resolver_fn resolve;
    enum eng_net_error error;
    unsigned count;
    struct { char host[256]; uint32_t addresses[ENG_NET_ADDRS]; size_t count; } pins[ENG_NET_PINS];
};
/* Scope is owned by one job worker and outlives all its transport calls.
 * Watchdogs receive the explicit pointer; they do not depend on another
 * thread's TLS. An unscoped caller retains the engine's previous behavior. */
eng_net_scope *eng_net_scope_current(void);
eng_net_scope *eng_net_scope_enter(eng_net_scope *scope);
void eng_net_scope_leave(eng_net_scope *previous);
int eng_net_scope_stopped(const eng_net_scope *scope);
uint64_t eng_net_scope_now(const eng_net_scope *scope);
int eng_net_scope_resolve(eng_net_scope *scope, const char *host, uint32_t *addresses,
                          size_t cap, size_t *count);
/* The app's native DNS shim implements this with a joined cancellation
 * watchdog. Weak callers may fail closed if that platform support is absent. */
int eng_dns_lookup_bounded(const char *host, uint32_t *addresses, size_t cap,
                           size_t *count, const eng_net_scope *scope);
#ifdef __cplusplus
}
#endif
#endif
