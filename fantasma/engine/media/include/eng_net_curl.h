#ifndef ENG_NET_CURL_H
#define ENG_NET_CURL_H
#include "eng_net_scope.h"
#include <curl/curl.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Apply a job's destination pins before any transfer. Keep *rules alive until
 * every easy handle using them has been cleaned up. Does nothing unscoped. */
int eng_net_curl_apply(CURL *easy, eng_net_scope *scope, const char *host, int port,
                        struct curl_slist **rules);
#ifdef __cplusplus
}
#endif
#endif
