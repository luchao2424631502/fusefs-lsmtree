#include "backend.h"
#include "inode.pb-c.h"
#include "fs.h"

#include <inttypes.h> 
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>

#define FUSE_ROOT_ID 1          /// 根对象 Inode号
#define KEY_LEN_LIMIT 64 

#define INODE       "inode"     /// inode:n
#define DIRENTRY    "entry"     /// entry:n:./../a.txt/childdir
#define DATA        "data"      /// data:n

enum fs_key_kind {
    FS_KEY_INODE = 0,
    FS_KEY_DIRENTRY = 1,
    FS_KEY_DATA = 2,
};

static struct fs_backend_root backend_root;

int GEN_KEY(char buffer[], size_t buffer_len, const char *prefix, uint64_t value) {
    return snprintf(buffer, buffer_len, "%s:%" PRIu64, prefix, value);
}

void Value_init(struct Value *value, size_t len) {
    value->buffer = NULL;
    value->len = 0;
    value->buffer = (void *)malloc(len);
    value->len = len;
}

void Value_free(struct Value *value) {
    if (value->buffer) {
        free(value->buffer);
        value->buffer = NULL;
    }
    value->len = 0;
}

///  序列化
struct Value inode_serialize(const struct fs_inode *mem_inode) {
    Funnyfs__Inode inode = FUNNYFS__INODE__INIT;

    inode.version = 1;
    inode.ino = mem_inode->ino;
    inode.type = mem_inode->kind;
    inode.permissions = mem_inode->permissions;
    inode.uid = mem_inode->uid;
    inode.gid = mem_inode->gid;
    inode.nlink = mem_inode->nlink;
    if (mem_inode->kind == FS_INODE_DIR) {
        inode.details_case = FUNNYFS__INODE__DETAILS_PARENT_INO;
        inode.parent_ino = mem_inode->details.parent_ino;
    } else if (mem_inode->kind == FS_INODE_REG) {
        inode.details_case = FUNNYFS__INODE__DETAILS_SIZE;
        inode.size = mem_inode->details.size;
    } else {
        return (struct Value){0};
    }

    struct Value value = {0};
    Value_init(&value, funnyfs__inode__get_packed_size(&inode));
    if (value.buffer == NULL)
        return (struct Value){0};

    funnyfs__inode__pack(&inode, value.buffer);

    return value;
}


/// 反序列化
int inode_deserialize(struct Value *value, struct fs_inode *mem_inode) {
    Funnyfs__Inode *inode = funnyfs__inode__unpack(NULL, value->len, value->buffer);

    if (NULL == inode) {
        return -1;
    }

    if (inode->version != 1) {
        funnyfs__inode__free_unpacked(inode, NULL);
        return -1;
    }

    mem_inode->ino = inode->ino;
    mem_inode->kind = inode->type;
    mem_inode->permissions = inode->permissions;
    mem_inode->uid = inode->uid;
    mem_inode->gid = inode->gid;
    mem_inode->nlink = inode->nlink;

    if (inode->details_case == FUNNYFS__INODE__DETAILS_PARENT_INO &&
        inode->type == FS_INODE_DIR) {
        mem_inode->details.parent_ino = inode->parent_ino;
    } else if (inode->details_case == FUNNYFS__INODE__DETAILS_SIZE &&
        inode->type == FS_INODE_REG) {
        mem_inode->details.size = inode->size;
    } else {
        funnyfs__inode__free_unpacked(inode, NULL);
        return -1;
    }

    funnyfs__inode__free_unpacked(inode, NULL);
    return 0;
}

int fs_backend_put_inode(const struct fs_inode *inode) {
    if (backend_root.db == NULL || inode == NULL)
        return ROCKSDB_PUT_FAIL;

    char key[KEY_LEN_LIMIT];
    int key_len = GEN_KEY(key, sizeof(key), INODE, inode->ino);
    if (key_len < 0 || (size_t)key_len >= sizeof(key))
        return ROCKSDB_PUT_FAIL;

    struct Value value = inode_serialize(inode);
    if (value.buffer == NULL)
        return ROCKSDB_PUT_FAIL;

    rocksdb_writeoptions_t *write_options = rocksdb_writeoptions_create();
    char *error = NULL;
    rocksdb_put(backend_root.db, write_options, key, key_len,
                value.buffer, value.len, &error);
    rocksdb_writeoptions_destroy(write_options);
    Value_free(&value);

    if (error != NULL) {
        fprintf(stderr, "Failed to store inode %" PRIu64 ": %s\n", inode->ino, error);
        rocksdb_free(error);
        return ROCKSDB_PUT_FAIL;
    }

    return 0;
}

int fs_backend_get_inode(uint64_t ino, struct fs_inode *out) {
    if (backend_root.db == NULL || out == NULL)
        return ROCKSDB_GET_FAIL;

    char key[KEY_LEN_LIMIT];
    int key_len = GEN_KEY(key, sizeof(key), INODE, ino);
    if (key_len < 0 || (size_t)key_len >= sizeof(key))
        return ROCKSDB_GET_FAIL;

    rocksdb_readoptions_t *read_options = rocksdb_readoptions_create();
    struct Value value = {0};
    char *error = NULL;
    value.buffer = rocksdb_get(backend_root.db, read_options, key, key_len,
                        &value.len, &error);
    rocksdb_readoptions_destroy(read_options);

    /// not found inode
    if (error == NULL && value.buffer == NULL) {
        return ROCKSDB_NOT_FOUND;
    }

    if (error != NULL) {
        rocksdb_free(value.buffer);
        rocksdb_free(error);
        return ROCKSDB_GET_FAIL;
    }

    if (0 != inode_deserialize(&value, out)) {
        rocksdb_free(value.buffer);
        rocksdb_free(error);
        return ROCKSDB_GET_FAIL;
    }

    // 校验inode编号
    if (out->ino != ino) {
        rocksdb_free(value.buffer);
        rocksdb_free(error);
        return ROCKSDB_GET_FAIL;
    }

    rocksdb_free(value.buffer);
    return 0;
}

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

    int rc = 0;
    char *error = NULL;
    /// create_db
    backend_root.db = rocksdb_open(backend_root.options, backend_root.db_path, &error);
    if (NULL != error) {
        rocksdb_free(error);
        rc = ROCKSDB_OPEN_FAIL;
        goto fail;
    }

    /// 初始化 根目录元数据
    if (INIT == cmd_options->f_mount_type) {
        struct fs_inode root = {
            .ino = FUSE_ROOT_ID,
            .kind = FS_INODE_DIR,
            .permissions = 0755,
            .gid = getgid(),
            .uid = getuid(),
            .nlink = 2,

            .details.parent_ino = FUSE_ROOT_ID,
        };

        rc = fs_backend_put_inode(&root);
        if (rc != 0) {
            goto fail;
        }
    }
    /// remount -> 恢复文件系统元数据 -> 校验元数据
    else {
        struct fs_inode root; 
        rc = fs_backend_get_inode(FUSE_ROOT_ID, &root);
        if (0 != rc) { // 记录存在
            goto fail;
        }

        // 类型为目录?
        if (root.kind != FS_INODE_DIR) {
            rc = ROCKSDB_INVALID_ROOT;
            goto fail;
        }

        // ino = 1?
        if (root.ino != FUSE_ROOT_ID || root.details.parent_ino != FUSE_ROOT_ID) {
            rc = ROCKSDB_INVALID_ROOT;
            goto fail;
        }
    }

    return 0;

fail: 
    fs_backend_destory();
    return rc;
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