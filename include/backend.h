#ifndef BACKEND_H_
#define BACKEND_H_

#include <rocksdb/c.h>
#include "common.h"

struct fs_backend_root {
    const char *db_path;
    rocksdb_t *db;
    rocksdb_options_t *options;
};

extern int fs_backend_init(struct funnfyfs_cmd_options *); 
extern void fs_backend_destory();

#define ROCKSDB_OPEN_FAIL 1

#endif