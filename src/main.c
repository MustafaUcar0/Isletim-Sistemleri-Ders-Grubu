/**
 * @file main.c
 * @brief Çoklu iş parçacıklı üretici-tüketici ve kilitlenme tespit sistemi.
 *
 * Akış: yapılandırmayı oku -> tamponları kur -> iş parçacıklarını başlat ->
 * süre dolana kadar bekle -> kontrollü kapat -> ölçüm raporunu yaz.
 */

#include "buffer.h"
#include "consumer.h"
#include "deadlock.h"
#include "metrics.h"
#include "producer.h"
#include "common/config_parser.h"
#include "common/utils.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/** @brief Komut satırı seçenekleri. */
typedef struct {
    const char *config_path;
    const char *log_path;       /* NULL: yalnızca ekrana yaz */
    int duration_override;      /* 0: yapılandırmadaki süreyi kullan */
    bool force_deadlock_mode;
    bool disable_recovery;
    bool quiet;
} Options;

/** @brief Simülasyonun paylaşılan bütün nesneleri. */
typedef struct {
    SystemConfig config;
    BoundedBuffer buffers[MAX_BUFFERS];
    int buffers_ready;                    /* Başarıyla kurulan tampon sayısı */
    DeadlockDetector detector;
    SystemMetrics metrics;
    ProducerArgs producer_args[MAX_THREADS];
    ConsumerArgs consumer_args[MAX_THREADS];
    pthread_t workers[MAX_THREADS];
    int workers_started;                  /* Başarıyla başlatılan iş parçacığı sayısı */
    pthread_t monitor;
    atomic_bool running;
} Simulation;

/* Ctrl+C ile de düzgün kapanış yapılabilmesi için işaretlenir */
static volatile sig_atomic_t g_interrupted = 0;

static void handle_interrupt(int sig) {
    (void)sig;
    g_interrupted = 1;
}

static void print_usage(const char *program) {
    fprintf(stderr,
            "Kullanım: %s <yapılandırma.cfg> [log_dosyası.txt] [seçenekler]\n"
            "  --duration <sn>  Yapılandırmadaki süre yerine bu süreyi kullan\n"
            "  --deadlock       Zıt sırada kilitleme modunu aç (Deney 3)\n"
            "  --no-recovery    Kilitlenmeyi yalnızca tespit et, çözme\n"
            "  --quiet          Üretim/tüketim/kilit olaylarını yalnızca dosyaya yaz\n",
            program);
}

/** @brief Komut satırını okur. @return true geçerliyse. */
static bool parse_arguments(int argc, char *argv[], Options *opt) {
    memset(opt, 0, sizeof(*opt));
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--duration") == 0) {
            char *end = NULL;
            long value = (i + 1 < argc) ? strtol(argv[i + 1], &end, 10) : 0;
            if (end == NULL || *end != '\0' || value <= 0 || value > 86400) {
                fprintf(stderr, "[HATA] --duration için 1-86400 arası bir tamsayı gerekir.\n");
                return false;
            }
            opt->duration_override = (int)value;
            i++;
        } else if (strcmp(argv[i], "--deadlock") == 0) {
            opt->force_deadlock_mode = true;
        } else if (strcmp(argv[i], "--no-recovery") == 0) {
            opt->disable_recovery = true;
        } else if (strcmp(argv[i], "--quiet") == 0) {
            opt->quiet = true;
        } else if (strncmp(argv[i], "--", 2) == 0) {
            fprintf(stderr, "[HATA] Bilinmeyen seçenek: %s\n", argv[i]);
            return false;
        } else if (opt->config_path == NULL) {
            opt->config_path = argv[i];
        } else if (opt->log_path == NULL) {
            opt->log_path = argv[i];
        } else {
            fprintf(stderr, "[HATA] Fazla parametre: %s\n", argv[i]);
            return false;
        }
    }
    return opt->config_path != NULL;
}

/** @brief Yapılandırmadaki bütün tamponları kurar. */
static bool create_buffers(Simulation *sim) {
    for (int b = 0; b < sim->config.buffer_count; b++) {
        const BufferConfig *bc = &sim->config.buffers[b];
        if (buffer_init(&sim->buffers[b], bc->name, b, bc->capacity) != 0) {
            log_error("Tampon '%s' oluşturulamadı.", bc->name);
            return false;
        }
        sim->buffers_ready++;
    }
    return true;
}

/** @brief Tek bir üretici ya da tüketici iş parçacığını başlatır. */
static int start_worker(Simulation *sim, int i) {
    const ThreadConfig *tc = &sim->config.threads[i];
    WorkerContext ctx = { tc->id, i, &sim->detector, &sim->metrics.per_thread[i] };
    BoundedBuffer *input = (tc->input_buffer_idx >= 0) ? &sim->buffers[tc->input_buffer_idx] : NULL;
    BoundedBuffer *output = (tc->output_buffer_idx >= 0) ? &sim->buffers[tc->output_buffer_idx] : NULL;

    if (tc->role == ROLE_PRODUCER) {
        sim->producer_args[i] = (ProducerArgs){ ctx, tc, output, &sim->running };
        return pthread_create(&sim->workers[i], NULL, producer_thread_func, &sim->producer_args[i]);
    }
    sim->consumer_args[i] = (ConsumerArgs){ ctx, tc, input, output, &sim->running,
                                            sim->config.deadlock_mode };
    return pthread_create(&sim->workers[i], NULL, consumer_thread_func, &sim->consumer_args[i]);
}

/** @brief Süre dolana ya da Ctrl+C'ye basılana kadar bekler. */
static void wait_for_duration(int duration_sec) {
    double deadline = get_monotonic_ms() + duration_sec * 1000.0;
    double remaining = duration_sec * 1000.0;
    while (remaining > 0.0 && !g_interrupted) {
        sleep_ms(remaining > 100.0 ? 100 : (int)remaining + 1);
        remaining = deadline - get_monotonic_ms();
    }
}

/**
 * @brief Simülasyonu baştan sona yürütür.
 * @return Programın çıkış kodu.
 */
static int run_simulation(Simulation *sim) {
    int exit_code = EXIT_FAILURE;
    atomic_init(&sim->running, true);

    if (!create_buffers(sim)) {
        goto cleanup_buffers;
    }
    if (deadlock_init(&sim->detector, &sim->config, &sim->running) != 0) {
        log_error("Kilitlenme izleyici ilklendirilemedi.");
        goto cleanup_buffers;
    }
    metrics_init(&sim->metrics, &sim->config);

    CpuTimer timer;
    metrics_start(&timer);

    if (pthread_create(&sim->monitor, NULL, deadlock_monitor_thread_func, &sim->detector) != 0) {
        log_error("Kilitlenme izleyici iş parçacığı oluşturulamadı.");
        goto cleanup_detector;
    }

    bool all_started = true;
    for (int i = 0; i < sim->config.thread_count && all_started; i++) {
        if (start_worker(sim, i) == 0) {
            sim->workers_started++;
        } else {
            log_error("'%s' iş parçacığı oluşturulamadı.", sim->config.threads[i].id);
            all_started = false;
        }
    }

    if (all_started) {
        wait_for_duration(sim->config.duration_sec);
    }

    /*
     * Kontrollü kapanış: bayrak indirilir, semaforda bekleyenler uyandırılır.
     * Mutex bekleyenler (kilitlenmiş olanlar dahil) kapanış bayrağını kendileri
     * görüp vazgeçer; bu sayede bütün iş parçacıkları join ile toplanabilir.
     */
    metrics_stop(&sim->metrics, &timer);
    log_info("%s Sistem kapatılıyor...", g_interrupted ? "Kullanıcı durdurdu." : "Çalışma süresi doldu.");
    atomic_store(&sim->running, false);
    for (int b = 0; b < sim->config.buffer_count; b++) {
        buffer_shutdown(&sim->buffers[b], sim->config.thread_count);
    }
    for (int i = 0; i < sim->workers_started; i++) {
        pthread_join(sim->workers[i], NULL);
    }
    pthread_join(sim->monitor, NULL);

    /* Artık çalışan başka iş parçacığı yok: ölçümler kilitsiz okunabilir */
    metrics_collect(&sim->metrics, sim->buffers, sim->config.buffer_count);
    bool consistent = metrics_write_report(stdout, &sim->metrics, &sim->config, &sim->detector);
    if (logger_get_file() != NULL) {
        metrics_write_report(logger_get_file(), &sim->metrics, &sim->config, &sim->detector);
    }
    exit_code = (all_started && consistent) ? EXIT_SUCCESS : EXIT_FAILURE;

cleanup_detector:
    deadlock_destroy(&sim->detector);
cleanup_buffers:
    for (int b = 0; b < sim->buffers_ready; b++) {
        buffer_destroy(&sim->buffers[b]);
    }
    return exit_code;
}

int main(int argc, char *argv[]) {
    Options opt;
    if (!parse_arguments(argc, argv, &opt)) {
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    /* Yapı büyük olduğundan yığın yerine öbekte tutulur; calloc alanları sıfırlar */
    Simulation *sim = calloc(1, sizeof(*sim));
    if (sim == NULL) {
        fprintf(stderr, "[HATA] Bellek ayrılamadı.\n");
        return EXIT_FAILURE;
    }

    /* logger_init Windows konsolunu UTF-8'e aldığı için ayrıştırıcıdan önce çağrılır */
    if (logger_init(opt.log_path) != 0) {
        free(sim);
        return EXIT_FAILURE;
    }
    if (config_parse_file(opt.config_path, &sim->config) != 0) {
        logger_close();
        free(sim);
        return EXIT_FAILURE;
    }

    if (opt.duration_override > 0) {
        sim->config.duration_sec = opt.duration_override;
    }
    sim->config.deadlock_mode = sim->config.deadlock_mode || opt.force_deadlock_mode;
    sim->config.recovery_mode = sim->config.recovery_mode && !opt.disable_recovery;
    logger_set_quiet(opt.quiet);
    config_print_summary(&sim->config);

    signal(SIGINT, handle_interrupt);
    log_info("Sistem başlatılıyor (yapılandırma: %s, süre: %d sn)",
             opt.config_path, sim->config.duration_sec);

    int exit_code = run_simulation(sim);
    logger_close();
    free(sim);
    return exit_code;
}
