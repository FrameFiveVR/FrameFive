/*
 * eng_smb - PS5VR: SMB shares (Windows, macOS, a NAS), over libsmb2 (SMB 2/3).
 *
 * A link names a share and a path in it:
 *
 *   smb://[domain;][user[:password]@]host[:port]/share[/path]
 *
 * user and password may be %-encoded (a / in a password must be: it would
 * end the host). With no user, the share is opened as a guest. A .local host
 * is looked up on the network (mDNS). A link with no share lists the
 * host's shares. Each eng_smb is one connection, used by one thread at a time;
 * every call blocks, and returns early once stop() says so.
 */
#ifndef ENG_SMB_H
#define ENG_SMB_H

#include <stddef.h>
#include <stdint.h>

#include "eng_remote.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct eng_smb eng_smb;

/* non-zero: give up what is waiting (playback is being stopped) */
typedef eng_remote_stop_fn eng_smb_stop_fn;

/* Connect to the link's share (to the host alone when it names none). path,
 * when not NULL, gets the path within the share ("" for its top). NULL on
 * failure, err saying why. */
eng_smb *eng_smb_connect(const char *url, eng_smb_stop_fn stop, void *opaque,
                         char *path, size_t path_size, char *err, size_t err_size);
void eng_smb_close(eng_smb *s);

/* Open a file in the share for reading (one at a time per connection); its
 * size in *size. 0, or negative with eng_smb_error() saying why. */
int eng_smb_open(eng_smb *s, const char *path, int64_t *size);
/* Read from the open file at off: bytes read (0 at its end), negative on error. */
int eng_smb_pread(eng_smb *s, uint8_t *buf, int len, int64_t off);

/* A folder of the share, or the host's shares when connected with none:
 * each entry (not "." / ".." nor hidden "$" shares) to cb. 0, or negative. */
typedef void (*eng_smb_entry_fn)(void *ud, const char *name, int is_dir, int64_t size);
int eng_smb_list(eng_smb *s, const char *path, eng_smb_entry_fn cb, void *ud);

const char *eng_smb_error(eng_smb *s);

/* SMB servers on the local network, asked for for about ms: Bonjour (mDNS
 * _smb._tcp: macOS, Samba with Avahi, most NAS) and WS-Discovery (Windows
 * 10/11, Samba's wsdd), a Windows PC named by NetBIOS. Each once to cb, by
 * address ("192.168.0.20", or with ":port"), with a name to show ("Studio
 * MacBook Pro") and its host name ("Studio-MacBook-Pro.local", "DESKTOP-ABC"),
 * each "" if none was found. Only those whose SMB port takes a connection
 * (a router answers WS-Discovery too). Returns how many. */
typedef void (*eng_smb_found_fn)(void *ud, const char *name, const char *host, const char *address);
int eng_smb_discover(int ms, eng_smb_found_fn cb, void *ud);

#ifdef __cplusplus
}
#endif

#endif
