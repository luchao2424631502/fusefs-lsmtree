#ifndef BACKEND_H_
#define BACKEND_H_

#include <rocksdb/c.h>
#include "common.h"

struct fs_inode;

struct fs_backend_root {
    const char *db_path;
    rocksdb_t *db;
    rocksdb_options_t *options;
};

extern int fs_backend_init(struct funnfyfs_cmd_options *); 
extern void fs_backend_destory();
extern int fs_backend_put_inode(const struct fs_inode *inode);
extern int fs_backend_get_inode(uint64_t ino, struct fs_inode *out);

#define ROCKSDB_OPEN_FAIL 1
#define ROCKSDB_PUT_FAIL  2
#define ROCKSDB_GET_FAIL  3
#define ROCKSDB_NOT_FOUND 4

#endif
