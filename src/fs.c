#include <fuse_lowlevel.h>

void funnyfs_ll_init(void *userdata, struct fuse_conn_info *conn) {

    (void)userdata;
    (void)conn;

    fprintf(stderr, "FUSE 初始化回调被调用了\n");
    return ;
}

void funnyfs_ll_getattr(fuse_req_t req, fuse_ino_t ino,
                        struct fuse_file_info *fi) {

    return ;
}