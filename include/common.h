#ifndef COMMON_H_
#define COMMON_H_

#include <stdint.h>

enum funnyfs_mount_type {
    INIT = 1,
    REMOUNT,
};

struct funnfyfs_cmd_options {
    char *db_path;
    enum funnyfs_mount_type f_mount_type;
};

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