#ifndef ENG_REMOTE_TRUST_H
#define ENG_REMOTE_TRUST_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { ENG_TRUST_OK = 0, ENG_TRUST_IO = -1, ENG_TRUST_INVALID = -2,
       ENG_TRUST_CONFLICT = -3, ENG_TRUST_UNSUPPORTED = -4 };
typedef struct {
    int port, legacy;
    char algorithm[64], fingerprint[128];
} eng_remote_trust_key;
/* Public-key fingerprints only. Never contains raw file contents or URLs.
 * FTPS port 0 means BOTH automatic-mode endpoints, 21 and 990; SSH/DAVS
 * defaults are 22/443. More than eight keys or ambiguous records fail closed. */
typedef struct {
    char revision[65];
    unsigned count;
    eng_remote_trust_key keys[8];
} eng_remote_trust_view;
/* Blocking local file I/O; no DNS, connections or authentication. Callers
 * authorize access and bind scheme/host/port to a current saved source.
 * Reset is CAS against this exact scope and store revision. Unrelated lines,
 * SSH host aliases and legacy TLS pins for other protocols remain intact. */
int eng_remote_trust_inspect(const char *scheme, const char *host, int port, eng_remote_trust_view *out);
int eng_remote_trust_reset(const char *scheme, const char *host, int port, const char *revision);
/* Explicit out-of-band approval. SSH input is an OpenSSH public key
 * ("algorithm base64"), TLS input is a sha256// SPKI pin or SHA256: digest.
 * Preview is pure; approval writes only the chosen port after scope CAS.
 * Neither operation connects to a server or handles an account password. */
int eng_remote_trust_key_parse(const char *scheme, const char *input, eng_remote_trust_key *out);
int eng_remote_trust_approve(const char *scheme, const char *host, int scope_port, int chosen_port,
                              const char *revision, const char *input);
/* Internal driver integration: one lock serializes TOFU, inspection, reset
 * and global forget. A reset epoch rejects late first-use key writes. */
uint64_t eng_remote_trust_epoch(void);
int eng_remote_trust_ssh(const char *host, int port, const char *algorithm,
                         const void *key, size_t bytes, uint64_t epoch);
int eng_remote_trust_tls_pin(const char *scheme, const char *host, int port, int automatic,
                             char *pin, size_t capacity);
int eng_remote_trust_tls_keep(const char *scheme, const char *host, int port, int automatic,
                              const char *pin, uint64_t epoch);
int eng_remote_trust_mode(const char *host, int port, int *implicit);
int eng_remote_trust_mode_keep(const char *host, int port, int implicit, uint64_t epoch);
int eng_remote_trust_forget_all(int tls_only);
#ifdef __cplusplus
}
#endif
#endif
