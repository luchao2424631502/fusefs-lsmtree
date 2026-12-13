#ifndef COMMON_H_
#define COMMON_H_

enum funnyfs_mount_type {
    INIT = 1,
    REMOUNT,
};

struct funnfyfs_cmd_options {
    char *db_path;
    enum funnyfs_mount_type f_mount_type;
};

#endif