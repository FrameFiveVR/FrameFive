#ifndef ENG_DNS_SD_H
#define ENG_DNS_SD_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum eng_dns_sd_kind { ENG_SD_SMB, ENG_SD_NFS, ENG_SD_SFTP, ENG_SD_FTP, ENG_SD_FTPS,
                       ENG_SD_DAV, ENG_SD_DAVS, ENG_SD_COUNT };
#define ENG_SD_MASK(kind) (1u << (kind))
#define ENG_SD_ALL ((1u << ENG_SD_COUNT) - 1u)
typedef struct eng_dns_sd eng_dns_sd;
typedef struct {
    int kind, port, ipv6_only;
    uint32_t interface_id;
    uint64_t expires_ms;
    char instance[512], name[64], host[256], address[64], path[1024];
} eng_dns_sd_service;
typedef void (*eng_dns_sd_found_fn)(void *opaque, const eng_dns_sd_service *service);
typedef int (*eng_dns_sd_stop_fn)(void *opaque);

/* One worker owns a cache. Network/interface identity is part of every record;
 * use a new cache for a new network rather than persisting DHCP addresses. */
eng_dns_sd *eng_dns_sd_create(void);
void eng_dns_sd_free(eng_dns_sd *cache);
void eng_dns_sd_clear(eng_dns_sd *cache);
const char *eng_dns_sd_type(int kind);
/* Transactional parse: malformed packets do not partially modify the cache. */
int eng_dns_sd_ingest(eng_dns_sd *cache, const uint8_t *packet, size_t bytes,
                      uint32_t interface_id, uint64_t now_ms);
int eng_dns_sd_services(eng_dns_sd *cache, unsigned kinds, uint32_t interface_id, uint64_t now_ms,
                        uint32_t choice, eng_dns_sd_found_fn found, void *opaque);
/* Legacy one-shot DNS-SD questions, including missing SRV/TXT/address records.
 * Names with literal dots/backslashes in instance labels retain their bounds. */
size_t eng_dns_sd_questions(eng_dns_sd *cache, unsigned kinds, uint32_t interface_id, uint64_t now_ms,
                            uint16_t transaction, uint8_t *packet, size_t capacity);
/* Bounded legacy-unicast browse: no multicast listener/responder or perpetual
 * polling. interface_ipv4 is the console's currently selected local address. */
int eng_dns_sd_browse(unsigned kinds, const char *interface_ipv4, unsigned timeout_ms,
                      eng_dns_sd_stop_fn stop, void *stop_opaque,
                      eng_dns_sd_found_fn found, void *found_opaque);
#ifdef __cplusplus
}
#endif
#endif
