#include <fuse_lowlevel.h>
#include <stdio.h>
#include <stdlib.h>

#include "fs.h"
#include "backend.h"
#include "common.h"

#define OPTION(t, p)                           \
    { t, offsetof(struct funnfyfs_cmd_options, p), 1 }


struct fuse_lowlevel_ops funnyfs_ll_ops = {
    .init = funnyfs_ll_init,
    .getattr = funnyfs_ll_getattr,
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

int funnyfs_context_init(struct funnfyfs_cmd_options *cmd_options) {
    return fs_backend_init(cmd_options);
}

void funnyfs_context_destory() {
    fs_backend_destory();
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

        if (customize_cmd_options.db_path == NULL ||
            customize_cmd_options.db_path[0] == '\0')
        {
            fprintf(stderr, "必须通过 --db=PATH 指定数据库路径\n");
            ret = 1;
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

        /// fuse_daemonize 可能fork() 于是在下面初始化我的资源
        if (0 != funnyfs_context_init(&customize_cmd_options)) {
            goto err_unmount;
        }
 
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
 
err_unmount:
        fuse_session_unmount(se);
err_out3:
        fuse_remove_signal_handlers(se);
        funnyfs_context_destory();
err_out2:
        fuse_session_destroy(se);
err_out1:
        free(customize_cmd_options.db_path);
        free(opts.mountpoint);
        fuse_opt_free_args(&args);
 
        return ret ? 1 : 0;
}
