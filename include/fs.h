#ifndef FS_H_
#define FS_H_

#include <stdint.h>

struct fuse_conn_info;

void funnyfs_ll_init(void *userdata, struct fuse_conn_info *conn);

enum fs_inode_kind {
    FS_INODE_DIR = 1,
    FS_INODE_REG = 2,
};

struct fs_inode {
    uint64_t ino;
    enum fs_inode_kind kind;
    uint32_t permissions;
    uint32_t uid;
    uint32_t gid;
    uint32_t nlink;

    union {
        uint64_t parent_ino;  /* DIR: 父目录编号 */
        uint64_t size;        /* REG: 文件长度 */
    } details;
};

#endif