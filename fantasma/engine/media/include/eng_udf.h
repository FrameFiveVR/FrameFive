/*
 * eng_udf - PS5VR: files inside a Blu-ray disc image (.iso), read-only.
 *
 * A Blu-ray image is UDF 2.50 or 2.60, its files and folders usually in a
 * metadata partition (eng_udf.c). The image itself is read through a callback,
 * so it can be a local file or one on a server of the network alike.
 *
 * Used by one thread at a time; nothing here is thread-safe.
 */
#ifndef ENG_UDF_H
#define ENG_UDF_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Reads len bytes of the image at off: bytes read (0 at its end), negative on error. */
typedef int (*eng_udf_read_fn)(void *opaque, uint8_t *buf, int len, int64_t off);

typedef struct eng_udf eng_udf;
typedef struct eng_udf_file eng_udf_file;

/* NULL when the image holds no UDF filesystem this can read, err saying why. */
eng_udf *eng_udf_open(eng_udf_read_fn read, void *opaque, char *err, size_t err_size);
void eng_udf_close(eng_udf *u);
/* The volume's name ("" for none). */
const char *eng_udf_volume(const eng_udf *u);

/* A file by its path from the image's root ("BDMV/STREAM/00001.m2ts"), names
 * matched without regard to case. NULL: not there, or not a file. */
eng_udf_file *eng_udf_file_open(eng_udf *u, const char *path);
int64_t eng_udf_file_size(const eng_udf_file *f);
/* Reads from the file at off: bytes read (0 at its end), negative on error. */
int eng_udf_file_read(eng_udf_file *f, uint8_t *buf, int len, int64_t off);
void eng_udf_file_close(eng_udf_file *f);

/* A folder's entries (not "." or "..") to cb, a file's size with them when
 * sizes is non-zero (a read each; else -1). 0, or -1: not a folder. */
typedef void (*eng_udf_entry_fn)(void *ud, const char *name, int is_dir, int64_t size);
int eng_udf_list(eng_udf *u, const char *path, int sizes, eng_udf_entry_fn cb, void *ud);

#ifdef __cplusplus
}
#endif

#endif
