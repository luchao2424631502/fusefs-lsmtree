#define _DARWIN_C_SOURCE

#include <fuse.h>
#include <rocksdb/c.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    printf("FUSE version: %d\n", fuse_version());

    char path[] = "rocksdb-smoke-XXXXXX";
    if (mkdtemp(path) == NULL) {
        perror("mkdtemp");
        return EXIT_FAILURE;
    }

    const char key[] = "key";
    const char expected[] = "value";
    char *error = NULL;
    char *value = NULL;
    size_t value_size = 0;
    int result = EXIT_FAILURE;
    rocksdb_options_t *options = rocksdb_options_create();
    rocksdb_writeoptions_t *write_options = rocksdb_writeoptions_create();
    rocksdb_readoptions_t *read_options = rocksdb_readoptions_create();

    rocksdb_options_set_create_if_missing(options, 1);
    rocksdb_t *db = rocksdb_open(options, path, &error);
    if (error != NULL)
        goto cleanup;

    rocksdb_put(db, write_options, key, sizeof(key) - 1,
                expected, sizeof(expected) - 1, &error);
    if (error != NULL)
        goto cleanup;

    value = rocksdb_get(db, read_options, key, sizeof(key) - 1,
                        &value_size, &error);
    if (error != NULL)
        goto cleanup;
    if (value == NULL || value_size != sizeof(expected) - 1 ||
        memcmp(value, expected, value_size) != 0) {
        fputs("RocksDB returned an unexpected value\n", stderr);
        goto cleanup;
    }
    result = EXIT_SUCCESS;

cleanup:
    if (error != NULL) {
        fprintf(stderr, "RocksDB: %s\n", error);
        rocksdb_free(error);
        error = NULL;
    }
    rocksdb_free(value);
    if (db != NULL)
        rocksdb_close(db);
    rocksdb_destroy_db(options, path, &error);
    if (error != NULL) {
        fprintf(stderr, "RocksDB cleanup: %s\n", error);
        rocksdb_free(error);
        result = EXIT_FAILURE;
    }
    rocksdb_readoptions_destroy(read_options);
    rocksdb_writeoptions_destroy(write_options);
    rocksdb_options_destroy(options);
    return result;
}
