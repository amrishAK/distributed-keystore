
#include "unity.h"
#include "utils/memory_manager.h"
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

enum { POOL_TEST_THREADS = 4, POOL_TEST_BLOCKS_PER_THREAD = 512 };

typedef struct {
    void **blocks;
    atomic_bool *start;
    bool release;
} pool_test_thread_args;

static void *pool_test_worker(void *arg) {
    pool_test_thread_args *args = arg;
    while (!atomic_load(args->start)) { }

    for (size_t i = 0; i < POOL_TEST_BLOCKS_PER_THREAD; ++i) {
        if (args->release) {
            free_memory(args->blocks[i], true);
        } else {
            args->blocks[i] = allocate_memory_from_pool();
        }
    }
    return NULL;
}

static int run_pool_test_workers(void **blocks, bool release) {
    pthread_t threads[POOL_TEST_THREADS];
    pool_test_thread_args args[POOL_TEST_THREADS];
    atomic_bool start = ATOMIC_VAR_INIT(false);
    int created = 0;
    int result = 0;

    for (int i = 0; i < POOL_TEST_THREADS; ++i) {
        args[i] = (pool_test_thread_args){blocks + i * POOL_TEST_BLOCKS_PER_THREAD, &start, release};
        result = pthread_create(&threads[i], NULL, pool_test_worker, &args[i]);
        if (result != 0) break;
        ++created;
    }
    atomic_store(&start, true);
    for (int i = 0; i < created; ++i) {
        int join_result = pthread_join(threads[i], NULL);
        if (join_result != 0) result = join_result;
    }
    return result;
}

static int compare_pool_test_blocks(const void *left, const void *right) {
    uintptr_t a = (uintptr_t)*(void *const *)left;
    uintptr_t b = (uintptr_t)*(void *const *)right;
    return (a > b) - (a < b);
}

// =============================
// Memory Manager Test Utilities
// =============================

// Helper: valid config for pool
static memory_manager_config valid_pool_config() {
    memory_manager_config config = {0};
    config.bucket_size = 8;
    config.sub_bucket_size = 0;
    config.pre_allocation_factor = 0.5;
    config.allocate_list_pool = true;
    config.is_concurrency_enabled = false;
    return config;
}

// Helper: valid config for no pool
static memory_manager_config valid_no_pool_config() {
    memory_manager_config config = {0};
    config.bucket_size = 8;
    config.sub_bucket_size = 0;
    config.pre_allocation_factor = 0.5;
    config.allocate_list_pool = false;
    config.is_concurrency_enabled = false;
    return config;
}


// =============================
// Initialization & Config Tests
// =============================
void test_initialize_memory_manager_invalid_config(void) {
    // Arrange
    memory_manager_config bad1 = valid_pool_config();
    bad1.bucket_size = 0;

    // Act
    int res1 = initialize_memory_manager(bad1);

    // Assert
    TEST_ASSERT_EQUAL_INT(ERR_INVALID_CONFIG, res1);
    cleanup_memory_manager();

    // Arrange
    memory_manager_config bad2 = valid_pool_config();
    bad2.pre_allocation_factor = 0;

    // Act
    int res2 = initialize_memory_manager(bad2);

    // Assert: zero pre-allocation is valid and means no pool pre-allocation
    TEST_ASSERT_EQUAL_INT(SUCCESS, res2);
    cleanup_memory_manager();

    // Arrange
    memory_manager_config bad3 = valid_pool_config();
    bad3.pre_allocation_factor = 2.0;

    // Act
    int res3 = initialize_memory_manager(bad3);

    // Assert
    TEST_ASSERT_EQUAL_INT(ERR_INVALID_CONFIG, res3);
    cleanup_memory_manager();
}


void test_initialize_and_cleanup_memory_manager_pool(void) {
    // Arrange
    memory_manager_config config = valid_pool_config();

    // Act
    int res = initialize_memory_manager(config);

    // Assert
    TEST_ASSERT_EQUAL_INT(0, res);
    TEST_ASSERT_EQUAL_INT(0, cleanup_memory_manager());
}

void test_initialize_and_cleanup_memory_manager_no_pool(void) {
    // Arrange
    memory_manager_config config = valid_no_pool_config();

    // Act
    int res = initialize_memory_manager(config);

    // Assert
    TEST_ASSERT_EQUAL_INT(0, res);
    TEST_ASSERT_EQUAL_INT(0, cleanup_memory_manager());
}


// =============================
// Allocation & Free Tests
// =============================
void test_allocate_and_free_memory_from_pool(void) {
    // Arrange
    memory_manager_config config = valid_pool_config();
    TEST_ASSERT_EQUAL_INT(0, initialize_memory_manager(config));

    // Act
    void *ptr = allocate_memory_from_pool();

    // Assert
    TEST_ASSERT_NOT_NULL(ptr);
    free_memory(ptr, true);
    cleanup_memory_manager();
}

void test_pool_is_synchronized_when_client_concurrency_is_disabled(void) {
    enum { BLOCK_COUNT = POOL_TEST_THREADS * POOL_TEST_BLOCKS_PER_THREAD };
    void *blocks[BLOCK_COUNT];
    void *original_blocks[BLOCK_COUNT];
    memory_manager_config config = valid_pool_config();
    config.bucket_size = BLOCK_COUNT;
    config.pre_allocation_factor = 1.0;
    TEST_ASSERT_EQUAL_INT(SUCCESS, initialize_memory_manager(config));

    for (int round = 0; round < 8; ++round) {
        TEST_ASSERT_EQUAL_INT(0, run_pool_test_workers(blocks, false));
        qsort(blocks, BLOCK_COUNT, sizeof(blocks[0]), compare_pool_test_blocks);
        for (size_t i = 0; i < BLOCK_COUNT; ++i) {
            TEST_ASSERT_NOT_NULL(blocks[i]);
            if (i > 0) TEST_ASSERT_TRUE(blocks[i - 1] != blocks[i]);
            if (round > 0) TEST_ASSERT_EQUAL_PTR(original_blocks[i], blocks[i]);
        }
        if (round == 0) memcpy(original_blocks, blocks, sizeof(blocks));
        TEST_ASSERT_EQUAL_INT(0, run_pool_test_workers(blocks, true));
    }
    TEST_ASSERT_EQUAL_INT(SUCCESS, cleanup_memory_manager());
}

void test_allocate_and_free_memory_no_pool(void) {
    // Arrange
    memory_manager_config config = valid_no_pool_config();
    TEST_ASSERT_EQUAL_INT(0, initialize_memory_manager(config));

    // Act
    void *ptr = allocate_memory_from_pool();

    // Assert
    TEST_ASSERT_NOT_NULL(ptr);
    free_memory(ptr, false);
    cleanup_memory_manager();
}


void test_allocate_memory_and_free(void) {
    // Arrange
    TEST_ASSERT_EQUAL_INT(0, initialize_memory_manager(valid_no_pool_config()));

    // Act
    void *ptr = allocate_memory(32);

    // Assert
    TEST_ASSERT_NOT_NULL(ptr);
    free_memory(ptr, false);
    cleanup_memory_manager();
}

void test_callocate_memory_and_free(void) {
    // Arrange
    TEST_ASSERT_EQUAL_INT(0, initialize_memory_manager(valid_no_pool_config()));

    // Act
    void *ptr = callocate_memory(4, 8);

    // Assert
    TEST_ASSERT_NOT_NULL(ptr);
    unsigned char *c = (unsigned char*)ptr;
    for (size_t i = 0; i < 32; ++i) TEST_ASSERT_EQUAL_UINT8(0, c[i]);
    free_memory(ptr, false);
    cleanup_memory_manager();
}


// =============================
// Reallocation Tests
// =============================
void test_reallocate_memory_grow_and_shrink(void) {
    // Arrange
    TEST_ASSERT_EQUAL_INT(0, initialize_memory_manager(valid_no_pool_config()));

    // Act
    void *ptr = allocate_memory(16);
    TEST_ASSERT_NOT_NULL(ptr);
    memset(ptr, 0xAB, 16);
    void *ptr2 = reallocate_memory(ptr, 32);
    TEST_ASSERT_NOT_NULL(ptr2);
    void *ptr3 = reallocate_memory(ptr2, 8);

    // Assert
    TEST_ASSERT_NOT_NULL(ptr3);
    free_memory(ptr3, false);
    cleanup_memory_manager();
}

void test_reallocate_memory_nullptr_and_zero(void) {
    // Arrange
    TEST_ASSERT_EQUAL_INT(0, initialize_memory_manager(valid_no_pool_config()));

    // Act
    void *ptr = reallocate_memory(NULL, 24);
    void *ptr2 = reallocate_memory(ptr, 0);

    // Assert
    TEST_ASSERT_NOT_NULL(ptr);
    TEST_ASSERT_NULL(ptr2);
    cleanup_memory_manager();
}



// =============================
// Test Suite Entrypoint
// =============================
int test_memory_manager_main(void) {
    UNITY_BEGIN();
    printf("Running Memory Manager Unit Tests...\n");

    // Initialization & Config
    RUN_TEST(test_initialize_memory_manager_invalid_config);
    RUN_TEST(test_initialize_and_cleanup_memory_manager_pool);
    RUN_TEST(test_initialize_and_cleanup_memory_manager_no_pool);

    // Allocation & Free
    RUN_TEST(test_allocate_and_free_memory_from_pool);
    RUN_TEST(test_pool_is_synchronized_when_client_concurrency_is_disabled);
    RUN_TEST(test_allocate_and_free_memory_no_pool);
    RUN_TEST(test_allocate_memory_and_free);
    RUN_TEST(test_callocate_memory_and_free);

    // Reallocation
    RUN_TEST(test_reallocate_memory_grow_and_shrink);
    RUN_TEST(test_reallocate_memory_nullptr_and_zero);

    printf("Memory Manager Unit Tests Completed.\n");
    return UNITY_END();
}