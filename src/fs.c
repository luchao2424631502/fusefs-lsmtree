#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "fs.h"
#include "backend.h"

void funnyfs_ll_init(void *userdata, struct fuse_conn_info *conn) {
    (void)userdata;
    (void)conn;

    fprintf(stderr, "FUSE 初始化回调被调用了\n");
}

void funnyfs_ll_getattr(fuse_req_t req, fuse_ino_t ino,
                        struct fuse_file_info *fi) {
    (void)fi;

    // fprintf(stderr, "{.getattr() INO = %" PRIu64 "}\n", (uint64_t)ino);

    struct fs_inode inode;
    int rc = fs_backend_get_inode(ino, &inode);
    if (rc == ROCKSDB_NOT_FOUND) {
        fuse_reply_err(req, ENOENT);
        return;
    }
    if (rc != 0) {
        fuse_reply_err(req, EIO);
        return;
    }

    struct stat stbuf;
    memset(&stbuf, 0, sizeof(stbuf));
    stbuf.st_ino = inode.ino;
    if (inode.kind == FS_INODE_DIR) {
        stbuf.st_mode = S_IFDIR | inode.permissions;
    } else if (inode.kind == FS_INODE_REG) {
        stbuf.st_mode = S_IFREG | inode.permissions;
        stbuf.st_size = inode.details.size;
    } else {
        fuse_reply_err(req, EIO);
        return;
    }
    stbuf.st_nlink = inode.nlink;
    stbuf.st_uid = inode.uid;
    stbuf.st_gid = inode.gid;

    fuse_reply_attr(req, &stbuf, 0.0);
}