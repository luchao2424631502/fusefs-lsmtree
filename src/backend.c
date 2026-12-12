#include <rocksdb/c.h>

struct fs_backend_root {
    const char *db_path;
    rocksdb_t *db;
};