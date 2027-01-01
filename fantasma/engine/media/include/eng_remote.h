/*
 * eng_remote - PS5VR: files on a server of the network, by link, whatever
 * protocol it speaks:
 *
 *   smb://[domain;][user[:password]@]host[:port]/share[/path]     (eng_smb.c)
 *   nfs://host[:port]/export[/path]                               (eng_nfs.c)
 *   sftp://user[:password]@host[:port]/path                       (eng_sftp.c)
 *   ftp:// ftps:// [user[:password]@]host[:port]/path             (eng_ftp.c)
 *   dav:// davs:// [user[:password]@]host[:port]/path             (WebDAV)
 *
 * user and password may be %-encoded (a / in a password must be: it would
 * end the host); the path is as written, %-encoded or not. A .local host is
 * looked up on the network (mDNS). ftps is FTP with TLS asked for (AUTH TLS),
 * or TLS from the start where the server wants that (port 990). nfs://host:port
 * names a server with no portmapper, whose whole tree is the export.
 *
 * Each eng_remote is one connection, used by one thread at a time; every
 * call blocks, and returns early once stop() says so.
 */
#ifndef ENG_REMOTE_H
#define ENG_REMOTE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct eng_remote eng_remote;

/* non-zero: give up what is waiting (playback is being stopped) */
typedef int (*eng_remote_stop_fn)(void *opaque);

/* A link's parts, %-decoded. port 0: the protocol's own. Query is separated
 * before decoding for NFS, so an encoded '?' remains filename data. */
typedef struct {
    char scheme[8];                /* "smb", "nfs", "sftp", "ftp", "ftps", "dav", "davs" */
    char domain[128], user[128], password[256];
    char host[256];
    char logical_host[256];        /* original identity, not a resolved DHCP address */
    int  port;
    char path[1024];               /* from the / after the host on ("" for none) */
    char query[512];               /* NFS options, without '?'; never part of path */
} eng_remote_link;

/* 1 for a link of one of the protocols above. */
int eng_remote_handles(const char *url);
/* 0, or -1 with err saying why. password is wiped by the caller. */
int eng_remote_parse(const char *url, eng_remote_link *l, char *err, size_t err_size);
/* NFS's supported AUTH_SYS options. Reject malformed/overflowing IDs rather
 * than silently converting them to another identity. -1 means unspecified. */
int eng_remote_nfs_identity(const eng_remote_link *l, int *uid, int *gid, char *err, size_t err_size);
/* %-decodes [from, to) into out. */
void eng_remote_decode(const char *from, const char *to, char *out, size_t size);
/* A name from a listing as a link's last part: % # ? written %XX (what a
 * link would read otherwise), the rest as it is. 0, or -1 (out "") when it
 * does not fit. */
int eng_remote_encode_name(const char *name, char *out, size_t size);

/* The link with a .local host looked up (any other as it is, and FTP and
 * WebDAV links, whose name curl keeps), for links connected to again and
 * again (out: not url's buffer). 0, or -1: not found, or stopped. */
int eng_remote_resolve(const char *url, char *out, size_t out_size, eng_remote_stop_fn stop, void *opaque);

/* Connect to the link's server (its share or export, for SMB and NFS). NULL
 * on failure, err saying why. */
eng_remote *eng_remote_connect(const char *url, eng_remote_stop_fn stop, void *opaque,
                               char *err, size_t err_size);
void eng_remote_close(eng_remote *r);

/* Open the link's file for reading; its size in *size. 0, or negative with
 * eng_remote_error() saying why. */
int eng_remote_open(eng_remote *r, int64_t *size);
/* Read from the open file at off: bytes read (0 at its end), negative on
 * error. Reads that follow each other are cheapest (FTP and SFTP stream). */
int eng_remote_read(eng_remote *r, uint8_t *buf, int len, int64_t off);

/* The link's folder - an SMB host's shares, an NFS server's exports - each
 * entry (not "." / "..") to cb. 0, or negative. */
typedef void (*eng_remote_entry_fn)(void *ud, const char *name, int is_dir, int64_t size);
int eng_remote_list(eng_remote *r, eng_remote_entry_fn cb, void *ud);

const char *eng_remote_error(eng_remote *r);

/* Where server keys are kept, trusted the first time and checked after that:
 * SFTP's (OpenSSH known_hosts) there, FTPS and WebDAVS servers' TLS keys
 * beside it (".tls"). /data/ps5vr/known_hosts on the console; NULL (the
 * default elsewhere): not checked. */
void eng_remote_set_known_hosts(const char *path);
/* Forgets every server key kept (SFTP and TLS): a server set up again is
 * trusted on its next connection. */
void eng_remote_forget_known_hosts(void);
/* Global SFTP/FTPS/WebDAVS reset: 0 if both stores were removed/absent.
 * Failure can be partial; callers must not claim every key was removed. */
int eng_remote_forget_known_hosts_checked(void);

#ifdef __cplusplus
}
#endif

#endif
