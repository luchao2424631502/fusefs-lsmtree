#include "backend.h"

static struct fs_backend_root backend_root;

int fs_backend_init(struct funnfyfs_cmd_options *cmd_options) {
    backend_root.db_path = cmd_options->db_path; /// 声明周期由cmd_options决定
    backend_root.options = rocksdb_options_create();
    
    /// create_if_missing 
    if (INIT == cmd_options->f_mount_type) {
        rocksdb_options_set_create_if_missing(backend_root.options, 1);
        /// error_if_exists = ture
        rocksdb_options_set_error_if_exists(backend_root.options, 1);
    }
    else {
        rocksdb_options_set_create_if_missing(backend_root.options, 0);
        /// error_if_exists = false
        rocksdb_options_set_error_if_exists(backend_root.options, 0);
    }

    char *error = NULL;
    /// create_db
    backend_root.db = rocksdb_open(backend_root.options, backend_root.db_path, &error);
    if (NULL != error) {
        rocksdb_free(error);
        return ROCKSDB_OPEN_FAIL;
    }

    return 0;
}

void fs_backend_destory() {
    if (backend_root.options) {
        rocksdb_options_destroy(backend_root.options);
        backend_root.options = NULL;
    }

    if (backend_root.db) {
        rocksdb_close(backend_root.db);
        backend_root.db = NULL;
    }
}