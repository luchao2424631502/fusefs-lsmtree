#ifndef FS_H_
#define FS_H_

#include <fuse_lowlevel.h>

void funnyfs_ll_init(void *userdata, struct fuse_conn_info *conn);
void funnyfs_ll_getattr(fuse_req_t req, fuse_ino_t ino,
                        struct fuse_file_info *fi);


#endif