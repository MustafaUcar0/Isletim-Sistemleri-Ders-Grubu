/**
 * @file test_buffer.c
 * @brief Sınırlı tamponun FIFO, sınır ve eşzamanlılık testleri.
 */

#include "test_common.h"
#include "buffer.h"
#include "common/utils.h"

#define PRODUCERS 8
#define CONSUMERS 8
#define ITEMS_PER_PRODUCER 5000
#define TOTAL_ITEMS (PRODUCERS * ITEMS_PER_PRODUCER)

typedef struct {
    WorkerContext ctx;
    BoundedBuffer *buf;
    int first_item;
} StressArgs;

/* Her değerin kaç kez tüketildiği; doğru çalışmada hepsi tam 1 olmalıdır */
static atomic_int g_seen[TOTAL_ITEMS];
static atomic_int g_in_critical;   /* Kritik bölgedeki iş parçacığı sayısı */
static atomic_int g_violations;    /* Karşılıklı dışlama ihlali sayısı */

static void test_fifo_and_bounds(void) {
    BoundedBuffer buf;
    WorkerContext ctx = { "T", 0, NULL, NULL };
    int value = 0;

    CHECK(buffer_init(&buf, "A", 0, 0) != 0);
    CHECK(buffer_init(&buf, "A", 0, 3) == 0);
    CHECK(buffer_is_empty(&buf) && !buffer_is_full(&buf));
    for (int round = 0; round < 3; round++) {   /* dairesel dizinin başa dönmesini de sına */
        for (int i = 1; i <= 3; i++) {
            CHECK(buffer_push(&buf, &ctx, i * 10) == BUF_OK);
        }
        CHECK(buffer_is_full(&buf));
        for (int i = 1; i <= 3; i++) {
            CHECK(buffer_pop(&buf, &ctx, &value) == BUF_OK && value == i * 10);
        }
        CHECK(buffer_is_empty(&buf));
    }
    buffer_destroy(&buf);
    printf("[OK] FIFO sırası ve dolu/boş sınırları\n");
}

static void *stress_producer(void *arg) {
    StressArgs *a = arg;
    for (int i = 0; i < ITEMS_PER_PRODUCER; i++) {
        CHECK(buffer_push(a->buf, &a->ctx, a->first_item + i) == BUF_OK);
    }
    return NULL;
}

static void *stress_consumer(void *arg) {
    StressArgs *a = arg;
    for (int i = 0; i < TOTAL_ITEMS / CONSUMERS; i++) {
        /* Yapı taşlarıyla al: kritik bölgede yalnız olduğumuzu doğrudan sına */
        CHECK(buffer_reserve_item(a->buf, &a->ctx) == BUF_OK);
        CHECK(buffer_lock(a->buf, &a->ctx) == BUF_OK);
        if (atomic_fetch_add(&g_in_critical, 1) != 0) {
            atomic_fetch_add(&g_violations, 1);
        }
        int item = buffer_take_locked(a->buf, &a->ctx);
        atomic_fetch_sub(&g_in_critical, 1);
        buffer_unlock(a->buf, &a->ctx);
        buffer_signal_slot(a->buf);

        CHECK(item >= 0 && item < TOTAL_ITEMS);
        atomic_fetch_add(&g_seen[item], 1);
    }
    return NULL;
}

static void test_concurrent_stress(void) {
    BoundedBuffer buf;
    pthread_t threads[PRODUCERS + CONSUMERS];
    StressArgs args[PRODUCERS + CONSUMERS];
    CHECK(buffer_init(&buf, "A", 0, 7) == 0);

    for (int i = 0; i < PRODUCERS + CONSUMERS; i++) {
        bool is_producer = (i < PRODUCERS);
        args[i] = (StressArgs){ { is_producer ? "P" : "C", i, NULL, NULL }, &buf, i * ITEMS_PER_PRODUCER };
        CHECK(pthread_create(&threads[i], NULL, is_producer ? stress_producer : stress_consumer, &args[i]) == 0);
    }
    for (int i = 0; i < PRODUCERS + CONSUMERS; i++) {
        pthread_join(threads[i], NULL);
    }

    for (int i = 0; i < TOTAL_ITEMS; i++) {
        CHECK(atomic_load(&g_seen[i]) == 1);
    }
    CHECK(atomic_load(&g_violations) == 0);
    CHECK(buffer_is_empty(&buf));
    buffer_destroy(&buf);
    printf("[OK] %d üretici + %d tüketici: %d öğenin her biri tam bir kez tüketildi\n",
           PRODUCERS, CONSUMERS, TOTAL_ITEMS);
}

static void *blocked_popper(void *arg) {
    StressArgs *a = arg;
    int value;
    CHECK(buffer_pop(a->buf, &a->ctx, &value) == BUF_SHUTDOWN);
    return NULL;
}

static void test_shutdown_wakes_waiters(void) {
    BoundedBuffer buf;
    pthread_t t;
    CHECK(buffer_init(&buf, "A", 0, 2) == 0);
    StressArgs a = { { "C", 0, NULL, NULL }, &buf, 0 };
    CHECK(pthread_create(&t, NULL, blocked_popper, &a) == 0);
    sleep_ms(50);
    buffer_shutdown(&buf, 1);
    pthread_join(t, NULL);
    buffer_destroy(&buf);
    printf("[OK] Kapanış bekleyen iş parçacığını uyandırıyor\n");
}

int main(void) {
    CHECK(logger_init(NULL) == 0);
    logger_set_quiet(true);
    printf("=== TAMPON TESTLERİ ===\n");
    test_fifo_and_bounds();
    test_concurrent_stress();
    test_shutdown_wakes_waiters();
    printf("=== TAMPON TESTLERİ GEÇTİ ===\n\n");
    logger_close();
    return 0;
}
