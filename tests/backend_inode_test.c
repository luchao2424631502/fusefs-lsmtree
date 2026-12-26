#define _DARWIN_C_SOURCE

#include "backend.h"
#include "common.h"
#include "fs.h"
#include "inode.pb-c.h"

#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK_TRUE(cond)                                                     \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "FAIL %s:%d: condition failed: %s\n",            \
                    __FILE__, __LINE__, #cond);                              \
            return 1;                                                        \
        }                                                                    \
    } while (0)

#define CHECK_EQ_INT(expected, actual)                                       \
    do {                                                                     \
        int _exp = (expected);                                               \
        int _act = (actual);                                                 \
        if (_exp != _act) {                                                  \
            fprintf(stderr, "FAIL %s:%d: %s expected %d, got %d\n",          \
                    __FILE__, __LINE__, #actual, _exp, _act);                \
            return 1;                                                        \
        }                                                                    \
    } while (0)

#define CHECK_EQ_U32(expected, actual)                                       \
    do {                                                                     \
        uint32_t _exp = (expected);                                          \
        uint32_t _act = (actual);                                            \
        if (_exp != _act) {                                                  \
            fprintf(stderr,                                                  \
                    "FAIL %s:%d: %s expected %" PRIu32 ", got %" PRIu32 "\n",\
                    __FILE__, __LINE__, #actual, _exp, _act);                \
            return 1;                                                        \
        }                                                                    \
    } while (0)

#define CHECK_EQ_U64(expected, actual)                                       \
    do {                                                                     \
        uint64_t _exp = (expected);                                          \
        uint64_t _act = (actual);                                            \
        if (_exp != _act) {                                                  \
            fprintf(stderr,                                                  \
                    "FAIL %s:%d: %s expected %" PRIu64 ", got %" PRIu64 "\n",\
                    __FILE__, __LINE__, #actual, _exp, _act);                \
            return 1;                                                        \
        }                                                                    \
    } while (0)

static int check_inode_equal(const struct fs_inode *expected,
                             const struct fs_inode *actual) {
    CHECK_EQ_U64(expected->ino, actual->ino);
    CHECK_EQ_INT((int)expected->kind, (int)actual->kind);
    CHECK_EQ_U32(expected->permissions, actual->permissions);
    CHECK_EQ_U32(expected->uid, actual->uid);
    CHECK_EQ_U32(expected->gid, actual->gid);
    CHECK_EQ_U32(expected->nlink, actual->nlink);

    if (expected->kind == FS_INODE_DIR) {
        CHECK_EQ_U64(expected->details.parent_ino, actual->details.parent_ino);
    } else if (expected->kind == FS_INODE_REG) {
        CHECK_EQ_U64(expected->details.size, actual->details.size);
    } else {
        CHECK_TRUE(0 && "unexpected inode kind in check_inode_equal");
    }

    return 0;
}

static struct Value pack_raw_proto(const Funnyfs__Inode *proto) {
    struct Value v = {0};
    size_t len = funnyfs__inode__get_packed_size(proto);
    Value_init(&v, len);
    if (v.buffer != NULL) {
        funnyfs__inode__pack(proto, v.buffer);
    }
    return v;
}

struct test_db_env {
    char parent_dir[64];
    char db_path[128];
    int parent_created;
};

static int test_db_create_and_init(struct test_db_env *env) {
    memset(env, 0, sizeof(*env));
    snprintf(env->parent_dir, sizeof(env->parent_dir), "backend-inode-test-XXXXXX");
    if (mkdtemp(env->parent_dir) == NULL) {
        perror("mkdtemp");
        return 1;
    }
    env->parent_created = 1;

    int n = snprintf(env->db_path, sizeof(env->db_path), "%s/db", env->parent_dir);
    CHECK_TRUE(n > 0 && (size_t)n < sizeof(env->db_path));

    struct funnfyfs_cmd_options opts = {
        .db_path = env->db_path,
        .f_mount_type = INIT,
    };
    CHECK_EQ_INT(0, fs_backend_init(&opts));
    return 0;
}

static int test_db_reopen_remount(struct test_db_env *env) {
    fs_backend_destory();
    struct funnfyfs_cmd_options opts = {
        .db_path = env->db_path,
        .f_mount_type = REMOUNT,
    };
    CHECK_EQ_INT(0, fs_backend_init(&opts));
    return 0;
}

static int test_db_cleanup(struct test_db_env *env) {
    int rc = 0;
    fs_backend_destory();

    if (env->db_path[0] != '\0') {
        rocksdb_options_t *options = rocksdb_options_create();
        char *error = NULL;
        rocksdb_destroy_db(options, env->db_path, &error);
        if (error != NULL) {
            fprintf(stderr, "RocksDB cleanup failed: %s\n", error);
            rocksdb_free(error);
            rc = 1;
        }
        rocksdb_options_destroy(options);
    }

    if (env->parent_created) {
        if (rmdir(env->parent_dir) != 0) {
            perror("rmdir");
            rc = 1;
        }
        env->parent_created = 0;
    }

    return rc;
}

static int raw_rocksdb_put(const char *db_path, const char *key,
                           const void *val, size_t val_len) {
    rocksdb_options_t *options = rocksdb_options_create();
    rocksdb_writeoptions_t *write_options = rocksdb_writeoptions_create();
    char *error = NULL;
    int rc = 0;

    rocksdb_t *db = rocksdb_open(options, db_path, &error);
    if (error != NULL || db == NULL) {
        fprintf(stderr, "raw rocksdb_open failed: %s\n",
                error ? error : "unknown");
        rocksdb_free(error);
        rc = 1;
        goto out;
    }

    rocksdb_put(db, write_options, key, strlen(key),
                (const char *)val, val_len, &error);
    if (error != NULL) {
        fprintf(stderr, "raw rocksdb_put failed: %s\n", error);
        rocksdb_free(error);
        rc = 1;
    }

    rocksdb_close(db);
out:
    rocksdb_writeoptions_destroy(write_options);
    rocksdb_options_destroy(options);
    return rc;
}

static int raw_rocksdb_delete(const char *db_path, const char *key) {
    rocksdb_options_t *options = rocksdb_options_create();
    rocksdb_writeoptions_t *write_options = rocksdb_writeoptions_create();
    char *error = NULL;
    int rc = 0;

    rocksdb_t *db = rocksdb_open(options, db_path, &error);
    if (error != NULL || db == NULL) {
        fprintf(stderr, "raw rocksdb_open failed: %s\n",
                error ? error : "unknown");
        rocksdb_free(error);
        rc = 1;
        goto out;
    }

    rocksdb_delete(db, write_options, key, strlen(key), &error);
    if (error != NULL) {
        fprintf(stderr, "raw rocksdb_delete failed: %s\n", error);
        rocksdb_free(error);
        rc = 1;
    }

    rocksdb_close(db);
out:
    rocksdb_writeoptions_destroy(write_options);
    rocksdb_options_destroy(options);
    return rc;
}

/* -------------------------------------------------------------------------
 * 1. inode_serialize / inode_deserialize 单元测试
 * ------------------------------------------------------------------------- */

static int test_serialize_deserialize_dir(void) {
    struct fs_inode dir = {
        .ino = 42,
        .kind = FS_INODE_DIR,
        .permissions = 0755,
        .uid = 501,
        .gid = 20,
        .nlink = 3,
        .details.parent_ino = 1,
    };

    struct Value val = inode_serialize(&dir);
    CHECK_TRUE(val.buffer != NULL);
    CHECK_TRUE(val.len > 0);

    /* 校验编码后的 protobuf 关键字段 */
    Funnyfs__Inode *raw = funnyfs__inode__unpack(NULL, val.len, val.buffer);
    CHECK_TRUE(raw != NULL);
    CHECK_EQ_U32(1, raw->version);
    CHECK_EQ_U64(42, raw->ino);
    CHECK_EQ_U32(FS_INODE_DIR, raw->type);
    CHECK_EQ_INT(FUNNYFS__INODE__DETAILS_PARENT_INO, (int)raw->details_case);
    CHECK_EQ_U64(1, raw->parent_ino);
    funnyfs__inode__free_unpacked(raw, NULL);

    struct fs_inode decoded = {0};
    int rc = inode_deserialize(&val, &decoded);
    Value_free(&val);
    CHECK_TRUE(val.buffer == NULL);
    CHECK_EQ_U64(0, val.len);

    CHECK_EQ_INT(0, rc);
    return check_inode_equal(&dir, &decoded);
}

static int test_serialize_deserialize_reg(void) {
    const struct fs_inode cases[] = {
        {
            .ino = 100,
            .kind = FS_INODE_REG,
            .permissions = 0644,
            .uid = 1000,
            .gid = 1000,
            .nlink = 1,
            .details.size = 4096,
        },
        {
            /* 边界值：空文件 (size == 0) 应保留 oneof size 分支 */
            .ino = 101,
            .kind = FS_INODE_REG,
            .permissions = 0600,
            .uid = 0,
            .gid = 0,
            .nlink = 1,
            .details.size = 0,
        },
        {
            /* 边界值：最大整型字段 */
            .ino = UINT64_MAX,
            .kind = FS_INODE_REG,
            .permissions = 07777,
            .uid = UINT32_MAX,
            .gid = UINT32_MAX,
            .nlink = UINT32_MAX,
            .details.size = UINT64_MAX,
        },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        struct Value val = inode_serialize(&cases[i]);
        CHECK_TRUE(val.buffer != NULL);
        CHECK_TRUE(val.len > 0);

        struct fs_inode decoded;
        memset(&decoded, 0xAA, sizeof(decoded));
        int rc = inode_deserialize(&val, &decoded);
        Value_free(&val);

        CHECK_EQ_INT(0, rc);
        if (check_inode_equal(&cases[i], &decoded) != 0) {
            return 1;
        }
    }

    return 0;
}

static int test_serialize_invalid_kind(void) {
    struct fs_inode bad_zero = {
        .ino = 10,
        .kind = (enum fs_inode_kind)0,
        .permissions = 0644,
        .nlink = 1,
    };
    struct Value v1 = inode_serialize(&bad_zero);
    CHECK_TRUE(v1.buffer == NULL);
    CHECK_EQ_U64(0, v1.len);

    struct fs_inode bad_unknown = {
        .ino = 11,
        .kind = (enum fs_inode_kind)99,
        .permissions = 0644,
        .nlink = 1,
    };
    struct Value v2 = inode_serialize(&bad_unknown);
    CHECK_TRUE(v2.buffer == NULL);
    CHECK_EQ_U64(0, v2.len);

    return 0;
}

static int test_deserialize_invalid_payloads(void) {
    struct fs_inode out = {0};

    /* 1. 非法/截断 protobuf 字节流 */
    uint8_t garbage[] = {0xff, 0xff, 0xff, 0xff, 0xff};
    struct Value garbage_val = {.buffer = garbage, .len = sizeof(garbage)};
    CHECK_EQ_INT(-1, inode_deserialize(&garbage_val, &out));

    /* 2. 空字节流（proto3 解出 version = 0） */
    uint8_t empty_byte = 0;
    struct Value empty_val = {.buffer = &empty_byte, .len = 0};
    CHECK_EQ_INT(-1, inode_deserialize(&empty_val, &out));

    /* 3. version != 1（version = 0 和 version = 2） */
    Funnyfs__Inode wrong_ver = FUNNYFS__INODE__INIT;
    wrong_ver.version = 2;
    wrong_ver.ino = 5;
    wrong_ver.type = FS_INODE_DIR;
    wrong_ver.details_case = FUNNYFS__INODE__DETAILS_PARENT_INO;
    wrong_ver.parent_ino = 1;
    struct Value v_ver2 = pack_raw_proto(&wrong_ver);
    CHECK_TRUE(v_ver2.buffer != NULL);
    int rc = inode_deserialize(&v_ver2, &out);
    Value_free(&v_ver2);
    CHECK_EQ_INT(-1, rc);

    wrong_ver.version = 0;
    struct Value v_ver0 = pack_raw_proto(&wrong_ver);
    CHECK_TRUE(v_ver0.buffer != NULL);
    rc = inode_deserialize(&v_ver0, &out);
    Value_free(&v_ver0);
    CHECK_EQ_INT(-1, rc);

    /* 4. DIR 类型携带 REG 的 size oneof */
    Funnyfs__Inode dir_with_size = FUNNYFS__INODE__INIT;
    dir_with_size.version = 1;
    dir_with_size.ino = 6;
    dir_with_size.type = FS_INODE_DIR;
    dir_with_size.details_case = FUNNYFS__INODE__DETAILS_SIZE;
    dir_with_size.size = 128;
    struct Value v_mismatch1 = pack_raw_proto(&dir_with_size);
    CHECK_TRUE(v_mismatch1.buffer != NULL);
    rc = inode_deserialize(&v_mismatch1, &out);
    Value_free(&v_mismatch1);
    CHECK_EQ_INT(-1, rc);

    /* 5. REG 类型携带 DIR 的 parent_ino oneof */
    Funnyfs__Inode reg_with_parent = FUNNYFS__INODE__INIT;
    reg_with_parent.version = 1;
    reg_with_parent.ino = 7;
    reg_with_parent.type = FS_INODE_REG;
    reg_with_parent.details_case = FUNNYFS__INODE__DETAILS_PARENT_INO;
    reg_with_parent.parent_ino = 1;
    struct Value v_mismatch2 = pack_raw_proto(&reg_with_parent);
    CHECK_TRUE(v_mismatch2.buffer != NULL);
    rc = inode_deserialize(&v_mismatch2, &out);
    Value_free(&v_mismatch2);
    CHECK_EQ_INT(-1, rc);

    /* 6. 未设置 details oneof */
    Funnyfs__Inode no_details = FUNNYFS__INODE__INIT;
    no_details.version = 1;
    no_details.ino = 8;
    no_details.type = FS_INODE_DIR;
    no_details.details_case = FUNNYFS__INODE__DETAILS__NOT_SET;
    struct Value v_nodetails = pack_raw_proto(&no_details);
    CHECK_TRUE(v_nodetails.buffer != NULL);
    rc = inode_deserialize(&v_nodetails, &out);
    Value_free(&v_nodetails);
    CHECK_EQ_INT(-1, rc);

    /* 7. 未知节点类型 */
    Funnyfs__Inode bad_type = FUNNYFS__INODE__INIT;
    bad_type.version = 1;
    bad_type.ino = 9;
    bad_type.type = 99;
    bad_type.details_case = FUNNYFS__INODE__DETAILS_PARENT_INO;
    bad_type.parent_ino = 1;
    struct Value v_badtype = pack_raw_proto(&bad_type);
    CHECK_TRUE(v_badtype.buffer != NULL);
    rc = inode_deserialize(&v_badtype, &out);
    Value_free(&v_badtype);
    CHECK_EQ_INT(-1, rc);

    return 0;
}

/* -------------------------------------------------------------------------
 * 2. fs_backend_put_inode / fs_backend_get_inode 单元测试
 * ------------------------------------------------------------------------- */

static int test_backend_uninitialized_and_null_args(void) {
    struct fs_inode sample = {
        .ino = 2,
        .kind = FS_INODE_REG,
        .permissions = 0644,
        .uid = 100,
        .gid = 100,
        .nlink = 1,
        .details.size = 10,
    };
    struct fs_inode out = {0};

    /* 未初始化 DB 时调用应失败 */
    fs_backend_destory();
    CHECK_EQ_INT(ROCKSDB_PUT_FAIL, fs_backend_put_inode(&sample));
    CHECK_EQ_INT(ROCKSDB_GET_FAIL, fs_backend_get_inode(1, &out));

    /* 初始化 DB 后检查空指针与非法 inode */
    struct test_db_env env;
    if (test_db_create_and_init(&env) != 0) {
        test_db_cleanup(&env);
        return 1;
    }

    int failed = 0;
    if (fs_backend_put_inode(NULL) != ROCKSDB_PUT_FAIL) {
        fprintf(stderr, "FAIL: expected ROCKSDB_PUT_FAIL for NULL inode\n");
        failed = 1;
    }

    struct fs_inode invalid_inode = sample;
    invalid_inode.kind = (enum fs_inode_kind)99;
    if (fs_backend_put_inode(&invalid_inode) != ROCKSDB_PUT_FAIL) {
        fprintf(stderr, "FAIL: expected ROCKSDB_PUT_FAIL for invalid kind\n");
        failed = 1;
    }

    if (fs_backend_get_inode(1, NULL) != ROCKSDB_GET_FAIL) {
        fprintf(stderr, "FAIL: expected ROCKSDB_GET_FAIL for NULL out\n");
        failed = 1;
    }

    /* 销毁后再次调用应失败 */
    if (test_db_cleanup(&env) != 0) {
        failed = 1;
    }
    if (fs_backend_put_inode(&sample) != ROCKSDB_PUT_FAIL) {
        fprintf(stderr, "FAIL: expected ROCKSDB_PUT_FAIL after destroy\n");
        failed = 1;
    }
    if (fs_backend_get_inode(1, &out) != ROCKSDB_GET_FAIL) {
        fprintf(stderr, "FAIL: expected ROCKSDB_GET_FAIL after destroy\n");
        failed = 1;
    }

    return failed;
}

static int test_backend_put_get_and_overwrite(void) {
    struct test_db_env env;
    if (test_db_create_and_init(&env) != 0) {
        test_db_cleanup(&env);
        return 1;
    }

    int rc = 0;

    /* 1. 校验 INIT 自动写入的根 inode (ino = 1) */
    struct fs_inode expected_root = {
        .ino = 1,
        .kind = FS_INODE_DIR,
        .permissions = 0755,
        .uid = getuid(),
        .gid = getgid(),
        .nlink = 2,
        .details.parent_ino = 1,
    };
    struct fs_inode got = {0};
    if (fs_backend_get_inode(1, &got) != 0 ||
        check_inode_equal(&expected_root, &got) != 0) {
        fprintf(stderr, "FAIL: root inode mismatch after INIT\n");
        rc = 1;
        goto cleanup;
    }

    /* 2. 查询不存在的 inode 返回 ROCKSDB_NOT_FOUND */
    if (fs_backend_get_inode(9999, &got) != ROCKSDB_NOT_FOUND) {
        fprintf(stderr, "FAIL: expected ROCKSDB_NOT_FOUND for missing inode\n");
        rc = 1;
        goto cleanup;
    }

    /* 3. 写入并读回目录、空文件、大文件、最大 uint64 编号 */
    const struct fs_inode items[] = {
        {
            .ino = 2,
            .kind = FS_INODE_DIR,
            .permissions = 0750,
            .uid = 501,
            .gid = 20,
            .nlink = 2,
            .details.parent_ino = 1,
        },
        {
            .ino = 3,
            .kind = FS_INODE_REG,
            .permissions = 0644,
            .uid = 501,
            .gid = 20,
            .nlink = 1,
            .details.size = 0,
        },
        {
            .ino = 4,
            .kind = FS_INODE_REG,
            .permissions = 0600,
            .uid = 0,
            .gid = 0,
            .nlink = 2,
            .details.size = 123456789012ULL,
        },
        {
            .ino = UINT64_MAX,
            .kind = FS_INODE_REG,
            .permissions = 0444,
            .uid = 1000,
            .gid = 1000,
            .nlink = 1,
            .details.size = 512,
        },
    };

    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); i++) {
        if (fs_backend_put_inode(&items[i]) != 0) {
            fprintf(stderr, "FAIL: fs_backend_put_inode failed for ino=%" PRIu64 "\n",
                    items[i].ino);
            rc = 1;
            goto cleanup;
        }
        memset(&got, 0, sizeof(got));
        if (fs_backend_get_inode(items[i].ino, &got) != 0 ||
            check_inode_equal(&items[i], &got) != 0) {
            fprintf(stderr, "FAIL: fs_backend_get_inode mismatch for ino=%" PRIu64 "\n",
                    items[i].ino);
            rc = 1;
            goto cleanup;
        }
    }

    /* 4. 覆盖写已有 inode，确认读回的是新元数据 */
    struct fs_inode updated = items[1];
    updated.permissions = 0600;
    updated.nlink = 3;
    updated.details.size = 8192;
    if (fs_backend_put_inode(&updated) != 0) {
        fprintf(stderr, "FAIL: overwrite fs_backend_put_inode failed\n");
        rc = 1;
        goto cleanup;
    }
    memset(&got, 0, sizeof(got));
    if (fs_backend_get_inode(updated.ino, &got) != 0 ||
        check_inode_equal(&updated, &got) != 0) {
        fprintf(stderr, "FAIL: overwrite fs_backend_get_inode mismatch\n");
        rc = 1;
        goto cleanup;
    }

cleanup:
    if (test_db_cleanup(&env) != 0) {
        rc = 1;
    }
    return rc;
}

static int test_backend_persistence_across_remount(void) {
    struct test_db_env env;
    if (test_db_create_and_init(&env) != 0) {
        test_db_cleanup(&env);
        return 1;
    }

    int rc = 0;
    struct fs_inode dir = {
        .ino = 10,
        .kind = FS_INODE_DIR,
        .permissions = 0700,
        .uid = 501,
        .gid = 20,
        .nlink = 4,
        .details.parent_ino = 1,
    };
    struct fs_inode reg = {
        .ino = 11,
        .kind = FS_INODE_REG,
        .permissions = 0640,
        .uid = 501,
        .gid = 20,
        .nlink = 1,
        .details.size = 65536,
    };

    if (fs_backend_put_inode(&dir) != 0 || fs_backend_put_inode(&reg) != 0) {
        fprintf(stderr, "FAIL: put before remount failed\n");
        rc = 1;
        goto cleanup;
    }

    /* 关闭并以 REMOUNT 重新打开数据库，验证数据持久落盘 */
    if (test_db_reopen_remount(&env) != 0) {
        rc = 1;
        goto cleanup;
    }

    struct fs_inode got = {0};
    if (fs_backend_get_inode(10, &got) != 0 || check_inode_equal(&dir, &got) != 0) {
        fprintf(stderr, "FAIL: dir inode lost or corrupted after remount\n");
        rc = 1;
        goto cleanup;
    }

    memset(&got, 0, sizeof(got));
    if (fs_backend_get_inode(11, &got) != 0 || check_inode_equal(&reg, &got) != 0) {
        fprintf(stderr, "FAIL: reg inode lost or corrupted after remount\n");
        rc = 1;
        goto cleanup;
    }

    if (fs_backend_get_inode(12, &got) != ROCKSDB_NOT_FOUND) {
        fprintf(stderr, "FAIL: expected ROCKSDB_NOT_FOUND after remount\n");
        rc = 1;
        goto cleanup;
    }

cleanup:
    if (test_db_cleanup(&env) != 0) {
        rc = 1;
    }
    return rc;
}

static int test_backend_get_corrupted_and_ino_mismatch(void) {
    struct test_db_env env;
    if (test_db_create_and_init(&env) != 0) {
        test_db_cleanup(&env);
        return 1;
    }

    int rc = 0;

    /* 关闭 backend，通过底层 RocksDB 注入异常记录 */
    fs_backend_destory();

    /* 1. inode:500 对应损坏的字节流 */
    const uint8_t corrupted[] = {0xff, 0xee, 0xdd, 0xcc, 0xbb};
    if (raw_rocksdb_put(env.db_path, "inode:500", corrupted, sizeof(corrupted)) != 0) {
        rc = 1;
        goto cleanup;
    }

    /* 2. inode:600 对应的合法序列化数据，但内部 ino=777 与 key 不一致 */
    struct fs_inode mismatched = {
        .ino = 777,
        .kind = FS_INODE_REG,
        .permissions = 0644,
        .uid = 501,
        .gid = 20,
        .nlink = 1,
        .details.size = 42,
    };
    struct Value packed = inode_serialize(&mismatched);
    if (packed.buffer == NULL) {
        fprintf(stderr, "FAIL: inode_serialize failed for mismatch setup\n");
        rc = 1;
        goto cleanup;
    }
    int put_rc = raw_rocksdb_put(env.db_path, "inode:600", packed.buffer, packed.len);
    Value_free(&packed);
    if (put_rc != 0) {
        rc = 1;
        goto cleanup;
    }

    /* REMOUNT 重新打开，验证 fs_backend_get_inode 能拒绝两类异常 */
    if (test_db_reopen_remount(&env) != 0) {
        rc = 1;
        goto cleanup;
    }

    struct fs_inode got = {0};
    if (fs_backend_get_inode(500, &got) != ROCKSDB_GET_FAIL) {
        fprintf(stderr, "FAIL: expected ROCKSDB_GET_FAIL for corrupted value\n");
        rc = 1;
        goto cleanup;
    }
    if (fs_backend_get_inode(600, &got) != ROCKSDB_GET_FAIL) {
        fprintf(stderr, "FAIL: expected ROCKSDB_GET_FAIL for mismatched ino\n");
        rc = 1;
        goto cleanup;
    }

cleanup:
    if (test_db_cleanup(&env) != 0) {
        rc = 1;
    }
    return rc;
}

/* -------------------------------------------------------------------------
 * 3. fs_backend_init (REMOUNT 校验) 单元测试
 * ------------------------------------------------------------------------- */

static int try_remount(const char *db_path) {
    struct funnfyfs_cmd_options opts = {
        .db_path = (char *)db_path,
        .f_mount_type = REMOUNT,
    };
    return fs_backend_init(&opts);
}

static int test_remount_nonexistent_db(void) {
    struct test_db_env env;
    memset(&env, 0, sizeof(env));
    snprintf(env.parent_dir, sizeof(env.parent_dir),
             "backend-remount-missing-XXXXXX");
    if (mkdtemp(env.parent_dir) == NULL) {
        perror("mkdtemp");
        return 1;
    }
    env.parent_created = 1;

    int rc = 0;
    int n = snprintf(env.db_path, sizeof(env.db_path),
                     "%s/does-not-exist", env.parent_dir);
    if (n <= 0 || (size_t)n >= sizeof(env.db_path)) {
        rc = 1;
        goto cleanup;
    }

    if (try_remount(env.db_path) != ROCKSDB_OPEN_FAIL) {
        fprintf(stderr, "FAIL: expected ROCKSDB_OPEN_FAIL for nonexistent DB\n");
        rc = 1;
        goto cleanup;
    }

    struct fs_inode out = {0};
    if (fs_backend_get_inode(1, &out) != ROCKSDB_GET_FAIL) {
        fprintf(stderr, "FAIL: backend should stay closed after open failure\n");
        rc = 1;
    }

cleanup:
    /* RocksDB 在 create_if_missing=0 失败前仍可能创建目录与 LOCK/LOG，需用 destroy_db 清理 */
    if (test_db_cleanup(&env) != 0) {
        rc = 1;
    }
    return rc;
}

static int test_remount_missing_root_inode(void) {
    struct test_db_env env;
    if (test_db_create_and_init(&env) != 0) {
        test_db_cleanup(&env);
        return 1;
    }

    int rc = 0;
    fs_backend_destory();

    /* 删除根 inode 记录，模拟未正确初始化的空库 */
    if (raw_rocksdb_delete(env.db_path, "inode:1") != 0) {
        rc = 1;
        goto cleanup;
    }

    int remount_rc = try_remount(env.db_path);
    if (remount_rc != ROCKSDB_NOT_FOUND) {
        fprintf(stderr, "FAIL: expected ROCKSDB_NOT_FOUND (%d), got %d\n",
                ROCKSDB_NOT_FOUND, remount_rc);
        rc = 1;
        goto cleanup;
    }

    /* 验证失败路径已主动释放资源（不手动调用 fs_backend_destory） */
    struct fs_inode out = {0};
    if (fs_backend_get_inode(1, &out) != ROCKSDB_GET_FAIL) {
        fprintf(stderr, "FAIL: backend should be closed after remount failure\n");
        rc = 1;
        goto cleanup;
    }

cleanup:
    if (test_db_cleanup(&env) != 0) {
        rc = 1;
    }
    return rc;
}

static int test_remount_corrupted_or_mismatched_root_inode(void) {
    struct test_db_env env;
    if (test_db_create_and_init(&env) != 0) {
        test_db_cleanup(&env);
        return 1;
    }

    int rc = 0;
    fs_backend_destory();

    /* 1. inode:1 写入损坏字节流 -> ROCKSDB_GET_FAIL */
    const uint8_t corrupted[] = {0xff, 0xaa, 0xbb, 0xcc};
    if (raw_rocksdb_put(env.db_path, "inode:1", corrupted, sizeof(corrupted)) != 0) {
        rc = 1;
        goto cleanup;
    }

    int remount_rc = try_remount(env.db_path);
    if (remount_rc != ROCKSDB_GET_FAIL) {
        fprintf(stderr, "FAIL: expected ROCKSDB_GET_FAIL for corrupted root, got %d\n",
                remount_rc);
        rc = 1;
        goto cleanup;
    }

    struct fs_inode out = {0};
    if (fs_backend_get_inode(1, &out) != ROCKSDB_GET_FAIL) {
        fprintf(stderr, "FAIL: backend not cleaned up after corrupted root\n");
        rc = 1;
        goto cleanup;
    }

    /* 2. inode:1 内部 ino=2 与 key 不一致 -> ROCKSDB_GET_FAIL
     *    直接用 raw_rocksdb_put 也能顺带验证上一步失败已释放 RocksDB 锁 */
    struct fs_inode wrong_ino = {
        .ino = 2,
        .kind = FS_INODE_DIR,
        .permissions = 0755,
        .uid = getuid(),
        .gid = getgid(),
        .nlink = 2,
        .details.parent_ino = 1,
    };
    struct Value packed = inode_serialize(&wrong_ino);
    if (packed.buffer == NULL) {
        rc = 1;
        goto cleanup;
    }
    int put_rc = raw_rocksdb_put(env.db_path, "inode:1", packed.buffer, packed.len);
    Value_free(&packed);
    if (put_rc != 0) {
        rc = 1;
        goto cleanup;
    }

    remount_rc = try_remount(env.db_path);
    if (remount_rc != ROCKSDB_GET_FAIL) {
        fprintf(stderr, "FAIL: expected ROCKSDB_GET_FAIL for mismatched root ino, got %d\n",
                remount_rc);
        rc = 1;
        goto cleanup;
    }

    if (fs_backend_get_inode(1, &out) != ROCKSDB_GET_FAIL) {
        fprintf(stderr, "FAIL: backend not cleaned up after mismatched root ino\n");
        rc = 1;
        goto cleanup;
    }

cleanup:
    if (test_db_cleanup(&env) != 0) {
        rc = 1;
    }
    return rc;
}

static int test_remount_invalid_root_metadata(void) {
    struct test_db_env env;
    if (test_db_create_and_init(&env) != 0) {
        test_db_cleanup(&env);
        return 1;
    }

    int rc = 0;
    fs_backend_destory();

    const struct fs_inode invalid_roots[] = {
        {
            /* 类型为普通文件而非目录 */
            .ino = 1,
            .kind = FS_INODE_REG,
            .permissions = 0644,
            .uid = getuid(),
            .gid = getgid(),
            .nlink = 1,
            .details.size = 0,
        },
        {
            /* 目录但 parent_ino != 1 (非 1 正数) */
            .ino = 1,
            .kind = FS_INODE_DIR,
            .permissions = 0755,
            .uid = getuid(),
            .gid = getgid(),
            .nlink = 2,
            .details.parent_ino = 2,
        },
        {
            /* 目录但 parent_ino == 0 */
            .ino = 1,
            .kind = FS_INODE_DIR,
            .permissions = 0755,
            .uid = getuid(),
            .gid = getgid(),
            .nlink = 2,
            .details.parent_ino = 0,
        },
    };

    for (size_t i = 0; i < sizeof(invalid_roots) / sizeof(invalid_roots[0]); i++) {
        struct Value packed = inode_serialize(&invalid_roots[i]);
        if (packed.buffer == NULL) {
            fprintf(stderr, "FAIL: inode_serialize failed for invalid_roots[%zu]\n", i);
            rc = 1;
            goto cleanup;
        }
        /* 若上一次 remount 失败未关闭 DB，这里 raw_rocksdb_put 会因锁冲突直接失败 */
        int put_rc = raw_rocksdb_put(env.db_path, "inode:1", packed.buffer, packed.len);
        Value_free(&packed);
        if (put_rc != 0) {
            rc = 1;
            goto cleanup;
        }

        int remount_rc = try_remount(env.db_path);
        if (remount_rc != ROCKSDB_INVALID_ROOT) {
            fprintf(stderr,
                    "FAIL: invalid_roots[%zu] expected ROCKSDB_INVALID_ROOT (%d), got %d\n",
                    i, ROCKSDB_INVALID_ROOT, remount_rc);
            rc = 1;
            goto cleanup;
        }

        struct fs_inode out = {0};
        if (fs_backend_get_inode(1, &out) != ROCKSDB_GET_FAIL) {
            fprintf(stderr,
                    "FAIL: backend not cleaned up after invalid_roots[%zu]\n", i);
            rc = 1;
            goto cleanup;
        }
    }

    /* 恢复合法根元数据后，再次 REMOUNT 应成功 */
    struct fs_inode valid_root = {
        .ino = 1,
        .kind = FS_INODE_DIR,
        .permissions = 0755,
        .uid = getuid(),
        .gid = getgid(),
        .nlink = 2,
        .details.parent_ino = 1,
    };
    struct Value packed = inode_serialize(&valid_root);
    if (packed.buffer == NULL) {
        rc = 1;
        goto cleanup;
    }
    int put_rc = raw_rocksdb_put(env.db_path, "inode:1", packed.buffer, packed.len);
    Value_free(&packed);
    if (put_rc != 0) {
        rc = 1;
        goto cleanup;
    }

    if (try_remount(env.db_path) != 0) {
        fprintf(stderr, "FAIL: expected remount to succeed after restoring valid root\n");
        rc = 1;
        goto cleanup;
    }

    struct fs_inode got = {0};
    if (fs_backend_get_inode(1, &got) != 0 || check_inode_equal(&valid_root, &got) != 0) {
        fprintf(stderr, "FAIL: restored root inode mismatch after remount\n");
        rc = 1;
        goto cleanup;
    }

cleanup:
    if (test_db_cleanup(&env) != 0) {
        rc = 1;
    }
    return rc;
}

typedef int (*test_fn)(void);

struct test_case {
    const char *name;
    test_fn fn;
};

int main(void) {
    const struct test_case suite[] = {
        {"test_serialize_deserialize_dir", test_serialize_deserialize_dir},
        {"test_serialize_deserialize_reg", test_serialize_deserialize_reg},
        {"test_serialize_invalid_kind", test_serialize_invalid_kind},
        {"test_deserialize_invalid_payloads", test_deserialize_invalid_payloads},
        {"test_backend_uninitialized_and_null_args", test_backend_uninitialized_and_null_args},
        {"test_backend_put_get_and_overwrite", test_backend_put_get_and_overwrite},
        {"test_backend_persistence_across_remount", test_backend_persistence_across_remount},
        {"test_backend_get_corrupted_and_ino_mismatch", test_backend_get_corrupted_and_ino_mismatch},
        {"test_remount_nonexistent_db", test_remount_nonexistent_db},
        {"test_remount_missing_root_inode", test_remount_missing_root_inode},
        {"test_remount_corrupted_or_mismatched_root_inode", test_remount_corrupted_or_mismatched_root_inode},
        {"test_remount_invalid_root_metadata", test_remount_invalid_root_metadata},
    };

    int failed = 0;
    size_t total = sizeof(suite) / sizeof(suite[0]);
    for (size_t i = 0; i < total; i++) {
        printf("[ RUN      ] %s\n", suite[i].name);
        if (suite[i].fn() == 0) {
            printf("[       OK ] %s\n", suite[i].name);
        } else {
            printf("[  FAILED  ] %s\n", suite[i].name);
            failed++;
        }
    }

    printf("\nSummary: %zu/%zu passed\n", total - (size_t)failed, total);
    return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
