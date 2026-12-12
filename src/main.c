#include <fuse_lowlevel.h>
#include <stdio.h>
#include <stdlib.h>

#include "fs.h"

#define OPTION(t, p)                           \
    { t, offsetof(struct funnfyfs_cmd_options, p), 1 }


struct fuse_lowlevel_ops funnyfs_ll_ops = {
    .init = funnyfs_ll_init,
};

enum funnyfs_mount_type {
    INIT = 1,
    REMOUNT,
};

struct funnfyfs_cmd_options {
    char *db_path;
    enum funnyfs_mount_type f_mount_type;
};

static const struct fuse_opt option_spec[] = {
	OPTION("--db=%s", db_path),
	{"--init", offsetof(struct funnfyfs_cmd_options, f_mount_type), INIT},
	FUSE_OPT_END
};

void funnyfs_show_help(void)
{
    printf("\nfunnyfs options:\n"
           "    --db=PATH          Path to the RocksDB database\n"
           "    --init             Use initial-mount mode (default: remount)\n"
           "\n");
}

void funnyfs_context_init() {

}

void funnyfs_context_destory() {

}

int main(int argc, char *argv[])
{
        struct fuse_args args = FUSE_ARGS_INIT(argc, argv);
        struct fuse_session *se;
        struct fuse_cmdline_opts opts;
        struct fuse_loop_config *config;
        int ret = -1;
        
        /// funnfyfs options
        struct funnfyfs_cmd_options customize_cmd_options = {
            .db_path = NULL,
            .f_mount_type = REMOUNT,
        };
 
        if (fuse_parse_cmdline(&args, &opts) != 0)
                return 1;

        /// 解析app提供选项
        if (0 != fuse_opt_parse(&args, &customize_cmd_options, option_spec, NULL)) {
            goto err_out1;
        }

        if (opts.show_help) {
                printf("usage: %s [options] <mountpoint>\n\n", argv[0]);
                fuse_cmdline_help();
                fuse_lowlevel_help();
                funnyfs_show_help();
                ret = 0;
                goto err_out1;
        } else if (opts.show_version) {
                printf("FUSE library version %s\n", fuse_pkgversion());
                fuse_lowlevel_version();
                ret = 0;
                goto err_out1;
        }
 
        if(opts.mountpoint == NULL) {
                printf("usage: %s [options] <mountpoint>\n", argv[0]);
                printf("       %s --help\n", argv[0]);
                ret = 1;
                goto err_out1;
        }
 
        se = fuse_session_new(&args, &funnyfs_ll_ops,
                              sizeof(funnyfs_ll_ops), NULL);
        if (se == NULL)
            goto err_out1;
 
        if (fuse_set_signal_handlers(se) != 0)
            goto err_out2;
 
        if (fuse_session_mount(se, opts.mountpoint) != 0)
            goto err_out3;
 
        fuse_daemonize(opts.foreground);
 
        /* Block until ctrl+c or fusermount -u */
        if (opts.singlethread)
                ret = fuse_session_loop(se);
        else {
                config = fuse_loop_cfg_create();
                fuse_loop_cfg_set_clone_fd(config, opts.clone_fd);
                fuse_loop_cfg_set_max_threads(config, opts.max_threads);
                ret = fuse_session_loop_mt(se, config);
                fuse_loop_cfg_destroy(config);
                config = NULL;
        }
 
        fuse_session_unmount(se);
err_out3:
        fuse_remove_signal_handlers(se);
err_out2:
        fuse_session_destroy(se);
err_out1:
        free(customize_cmd_options.db_path);
        free(opts.mountpoint);
        fuse_opt_free_args(&args);
 
        return ret ? 1 : 0;
}
