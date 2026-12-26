/**
 * @file test_parser.c
 * @brief Yapılandırma ayrıştırıcısının testleri (geçerli ve hatalı girdiler).
 */

#include "test_common.h"
#include "common/config_parser.h"
#include "common/utils.h"

#include <string.h>

#define TEMP_CFG "test_gecici.cfg"

/* Hatalı girdilerin yalnızca sınanan satırdan etkilenmesi için geçerli gövde */
#define BODY "t:1\nP1>A\nP2>A\nA>C1\nP1:5\nP2:5\nC1:5\n"

/** @brief Metni geçici dosyaya yazıp ayrıştırır. */
static int parse_text(const char *text, SystemConfig *cfg) {
    FILE *fp = fopen(TEMP_CFG, "wb");
    CHECK(fp != NULL);
    fputs(text, fp);
    fclose(fp);
    int rc = config_parse_file(TEMP_CFG, cfg);
    remove(TEMP_CFG);
    return rc;
}

/** @brief Deney dosyasının boyut ve iş parçacığı sayılarını denetler. */
static void check_experiment(const char *path, int buffers, int capacity, int threads) {
    SystemConfig cfg;
    CHECK(config_parse_file(path, &cfg) == 0);
    CHECK(cfg.duration_sec == 60);
    CHECK(cfg.buffer_count == buffers);
    CHECK(cfg.buffers[0].capacity == capacity);
    CHECK(cfg.thread_count == threads);
    printf("[OK] %s\n", path);
}

static void test_assignment_sample(void) {
    SystemConfig cfg;
    CHECK(config_parse_file("configs/sample.cfg", &cfg) == 0);
    CHECK(cfg.buffer_count == 2 && cfg.duration_sec == 20 && cfg.thread_count == 6);
    CHECK(cfg.buffers[0].capacity == 22 && cfg.buffers[1].capacity == 12);
    const ThreadConfig *c3 = &cfg.threads[config_find_thread(&cfg, "C3")];
    CHECK(c3->role == ROLE_CONSUMER_PRODUCER);
    CHECK(c3->input_buffer_idx == 1 && c3->output_buffer_idx == 0 && c3->interval_ms == 2);
    printf("[OK] Ödev yönergesindeki örnek yapılandırma\n");
}

static void test_tolerated_input(void) {
    SystemConfig cfg;
    static char long_comment[1200];

    CHECK(parse_text("\xEF\xBB\xBF" "A[5]\n" BODY, &cfg) == 0);
    CHECK(parse_text("A [ 5 ]\n" BODY, &cfg) == 0 && cfg.buffers[0].capacity == 5);
    CHECK(parse_text("A[5]\r\nt:1\r\nP1 > A\r\nP2>A\r\nA>C1\r\nP1 : 5\r\nP2:5\r\nC1:5", &cfg) == 0);

    strcpy(long_comment, "A[5] //");
    memset(long_comment + 7, 'x', 600);
    strcpy(long_comment + 607, "\n" BODY);
    CHECK(parse_text(long_comment, &cfg) == 0);
    printf("[OK] BOM, boşluk, CRLF ve uzun yorum\n");
}

static void test_rejected_input(void) {
    SystemConfig cfg;
    const char *invalid[] = {
        "A[0]\n" BODY,                                       /* sıfır kapasite */
        "A[-3]\n" BODY,                                      /* negatif kapasite */
        "A[5]\nA[6]\n" BODY,                                 /* yinelenen tampon */
        "A[5]\n" BODY "P1:-2\n",                             /* negatif süre */
        "A[5]\n" BODY "X9:5\n",                              /* tanımsız iş parçacığı */
        "A[5]\n" BODY "P3>Z\n",                              /* tanımsız tampon */
        "A[5]\n" BODY "P1>A\n",                              /* yinelenen iş parçacığı */
        "A[5]\n" BODY "t>A\n",                               /* ayrılmış ad */
        "A[5]\n" BODY "anlamsiz\n",                          /* tanınmayan satır */
        "A[5]\nt:1\nP1>A\nA>C1\nP1:5\nC1:5\n",               /* 3'ten az iş parçacığı */
        "A[5]\nt:1\nP1>A\nP2>A\nA>C1\nP1:5\nP2:5\n",         /* C1 süresi yok */
        "A[5]\nP1>A\nP2>A\nA>C1\nP1:5\nP2:5\nC1:5\n",        /* t yok */
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        CHECK(parse_text(invalid[i], &cfg) != 0);
    }
    CHECK(config_parse_file("configs/olmayan_dosya.cfg", &cfg) != 0);
    printf("[OK] Hatalı girdiler reddedildi (yukarıdaki [HATA] satırları beklenen çıktıdır)\n");
}

int main(void) {
    CHECK(logger_init(NULL) == 0);
    printf("=== AYRIŞTIRICI TESTLERİ ===\n");
    test_assignment_sample();
    check_experiment("configs/exp1_low_load.cfg", 1, 6, 4);
    check_experiment("configs/exp2_high_load.cfg", 1, 20, 20);
    check_experiment("configs/exp3_deadlock.cfg", 2, 5, 9);
    check_experiment("configs/exp4_bottleneck.cfg", 1, 5, 14);
    check_experiment("configs/exp5_circular.cfg", 2, 5, 12);
    test_tolerated_input();
    test_rejected_input();
    printf("=== AYRIŞTIRICI TESTLERİ GEÇTİ ===\n\n");
    logger_close();
    return 0;
}
