/**
 * @file test_deadlock.c
 * @brief Kilitlenme tespit modülünün testleri.
 *
 * İlk testler grafiği elle kurup sonucu denetler (zamanlamadan bağımsız);
 * son test gerçek iş parçacıklarıyla kilitlenme oluşturup çözülmesini sınar.
 */

#include "test_common.h"
#include "consumer.h"
#include "deadlock.h"
#include "common/utils.h"

#include <string.h>

/* Elle kurulan sistem: P1>A, P2>B, A>C1>B, B>C2>A (döngüden çıkış yok) */
enum { P1, P2, C1, C2, C3 };
enum { A, B };

static atomic_bool g_running = true;

static void add_thread(SystemConfig *cfg, const char *id, ThreadRole role, int in, int out) {
    ThreadConfig *t = &cfg->threads[cfg->thread_count++];
    snprintf(t->id, sizeof(t->id), "%s", id);
    t->role = role;
    t->input_buffer_idx = in;
    t->output_buffer_idx = out;
    t->interval_ms = 5;
}

static void make_config(SystemConfig *cfg, bool with_drain) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->buffer_count = 2;
    strcpy(cfg->buffers[A].name, "A");
    strcpy(cfg->buffers[B].name, "B");
    cfg->buffers[A].capacity = cfg->buffers[B].capacity = 2;
    add_thread(cfg, "P1", ROLE_PRODUCER, -1, A);
    add_thread(cfg, "P2", ROLE_PRODUCER, -1, B);
    add_thread(cfg, "C1", ROLE_CONSUMER_PRODUCER, A, B);
    add_thread(cfg, "C2", ROLE_CONSUMER_PRODUCER, B, A);
    if (with_drain) {
        add_thread(cfg, "C3", ROLE_CONSUMER, A, -1);
    }
}

static void test_mutex_cycle_counted_once(void) {
    SystemConfig cfg;
    DeadlockDetector dd;
    make_config(&cfg, false);
    CHECK(deadlock_init(&dd, &cfg, &g_running) == 0);

    /* Tek yönlü bekleme kilitlenme değildir */
    deadlock_report_acquire(&dd, C1, A);
    deadlock_report_acquire(&dd, C2, B);
    deadlock_report_wait(&dd, C1, B, STATE_WAITING_MUTEX);
    CHECK(deadlock_check_once(&dd) == 0);

    /* Karşı yön de beklemeye geçince döngü kapanır; tekrar sayılmamalıdır */
    deadlock_report_wait(&dd, C2, A, STATE_WAITING_MUTEX);
    CHECK(deadlock_check_once(&dd) == 1);
    for (int i = 0; i < 10; i++) {
        CHECK(deadlock_check_once(&dd) == 0);
    }
    CHECK(dd.deadlock_count == 1);

    /*
     * C2 geri çekilir, B kilidini P2 kapar ve A'yı ister. C1 hâlâ aynı
     * beklemededir ama döngü yenidir: ayrıca sayılmalıdır.
     */
    deadlock_report_release(&dd, C2, B);
    deadlock_report_running(&dd, C2);
    CHECK(deadlock_check_once(&dd) == 0);
    deadlock_report_acquire(&dd, P2, B);
    deadlock_report_wait(&dd, P2, A, STATE_WAITING_MUTEX);
    CHECK(deadlock_check_once(&dd) == 1);
    CHECK(dd.deadlock_count == 2);
    deadlock_destroy(&dd);
    printf("[OK] Mutex döngüsü bir kez sayılıyor, yeni döngü ayrıca sayılıyor\n");
}

static void test_buffer_deadlock(void) {
    SystemConfig cfg;
    DeadlockDetector dd;

    /* İki tampon da dolu, herkes yer bekliyor ve kimse tüketmiyor */
    make_config(&cfg, false);
    CHECK(deadlock_init(&dd, &cfg, &g_running) == 0);
    deadlock_report_wait(&dd, P1, A, STATE_WAITING_FULL);
    deadlock_report_wait(&dd, P2, B, STATE_WAITING_FULL);
    deadlock_report_wait(&dd, C1, B, STATE_WAITING_FULL);
    CHECK(deadlock_check_once(&dd) == 0);
    deadlock_report_wait(&dd, C2, A, STATE_WAITING_FULL);
    CHECK(deadlock_check_once(&dd) == 0);   /* ilk görülüş: yalnızca şüphe */
    CHECK(deadlock_check_once(&dd) == 1);   /* ikinci taramada doğrulandı */
    CHECK(deadlock_check_once(&dd) == 0);
    deadlock_destroy(&dd);

    /* Aynı durumda A'yı tüketen çalışan bir C3 varsa kilitlenme yoktur */
    make_config(&cfg, true);
    CHECK(deadlock_init(&dd, &cfg, &g_running) == 0);
    deadlock_report_wait(&dd, P1, A, STATE_WAITING_FULL);
    deadlock_report_wait(&dd, P2, B, STATE_WAITING_FULL);
    deadlock_report_wait(&dd, C1, B, STATE_WAITING_FULL);
    deadlock_report_wait(&dd, C2, A, STATE_WAITING_FULL);
    deadlock_report_running(&dd, C3);
    for (int i = 0; i < 5; i++) {
        CHECK(deadlock_check_once(&dd) == 0);
    }
    deadlock_destroy(&dd);
    printf("[OK] Tampon kilitlenmesi bulunuyor, kurtarıcı varken yanlış alarm yok\n");
}

/** @brief A>C1>B ile B>C2>A iş parçacıklarını gerçekten çalıştırır. */
static void run_real_deadlock(bool recovery) {
    SystemConfig cfg;
    DeadlockDetector dd;
    BoundedBuffer buffers[2];
    ThreadMetrics metrics[2];
    ConsumerArgs args[2];
    pthread_t threads[2];
    atomic_bool running = true;
    WorkerContext filler = { "DOLDUR", -1, NULL, NULL };

    make_config(&cfg, false);
    cfg.recovery_mode = recovery;
    memset(metrics, 0, sizeof(metrics));
    CHECK(deadlock_init(&dd, &cfg, &running) == 0);
    for (int b = 0; b < 2; b++) {
        CHECK(buffer_init(&buffers[b], cfg.buffers[b].name, b, 2) == 0);
        CHECK(buffer_push(&buffers[b], &filler, 1) == BUF_OK);
    }
    for (int i = 0; i < 2; i++) {
        args[i] = (ConsumerArgs){ { cfg.threads[C1 + i].id, C1 + i, &dd, &metrics[i] },
                                  &cfg.threads[C1 + i], &buffers[i], &buffers[1 - i], &running, true };
        CHECK(pthread_create(&threads[i], NULL, consumer_thread_func, &args[i]) == 0);
    }
    for (int i = 0; i < 20; i++) {
        sleep_ms(50);
        deadlock_check_once(&dd);
    }

    atomic_store(&running, false);
    for (int b = 0; b < 2; b++) {
        buffer_shutdown(&buffers[b], 2);
    }
    for (int i = 0; i < 2; i++) {
        pthread_join(threads[i], NULL);   /* kilitlenmiş olsa bile sonlanmalı */
    }

    uint64_t moved = metrics[0].items_consumed + metrics[1].items_consumed;
    if (recovery) {
        CHECK(dd.deadlock_count > 1 && dd.recovered_count > 0 && moved > 0);
    } else {
        CHECK(dd.deadlock_count == 1 && dd.recovered_count == 0);
    }
    CHECK(buffers[A].count + buffers[B].count == 2);   /* hiçbir öğe kaybolmadı */
    for (int b = 0; b < 2; b++) {
        buffer_destroy(&buffers[b]);
    }
    deadlock_destroy(&dd);
    printf("[OK] Gerçek kilitlenme (çözme %s): %llu tespit, %llu öğe aktarıldı\n",
           recovery ? "açık" : "kapalı", (unsigned long long)dd.deadlock_count,
           (unsigned long long)moved);
}

int main(void) {
    CHECK(logger_init(NULL) == 0);
    logger_set_quiet(true);
    printf("=== KİLİTLENME TESTLERİ ===\n");
    test_mutex_cycle_counted_once();
    test_buffer_deadlock();
    run_real_deadlock(true);
    run_real_deadlock(false);
    printf("=== KİLİTLENME TESTLERİ GEÇTİ ===\n\n");
    logger_close();
    return 0;
}
