/**
 * @file utils.c
 * @brief İş parçacığı güvenli loglama ve taşınabilir zamanlama gerçeklemesi.
 *
 * Hem Linux/POSIX hem de Windows (MinGW) üzerinde derlenir.
 */

#include "utils.h"
#include "sync_compat.h"

#include <stdarg.h>
#include <stdlib.h>
#include <time.h>

static pthread_mutex_t g_log_lock;        /* Satırların birbirine karışmasını önler */
static FILE *g_log_file = NULL;
static bool g_logger_initialized = false; /* Yalnızca iş parçacıkları yokken değişir */
static bool g_quiet = false;
static double g_start_time_ms = 0.0;

/* ---- Zamanlama ---- */

double get_monotonic_ms(void) {
#ifdef _WIN32
    LARGE_INTEGER counter;
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart * 1000.0 / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
#endif
}

double get_elapsed_ms(void) {
    return g_logger_initialized ? (get_monotonic_ms() - g_start_time_ms) : 0.0;
}

void sleep_ms(int milliseconds) {
    if (milliseconds <= 0) {
        return;
    }
#ifdef _WIN32
    Sleep((DWORD)milliseconds);
#else
    struct timespec remaining;
    remaining.tv_sec = milliseconds / 1000;
    remaining.tv_nsec = (long)(milliseconds % 1000) * 1000000L;
    /* Uyku bir sinyalle bölünürse kalan süre kadar uyumaya devam et */
    while (nanosleep(&remaining, &remaining) != 0 && errno == EINTR) {
    }
#endif
}

/* ---- Loglama yaşam döngüsü ---- */

int logger_init(const char *log_filepath) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8); /* Türkçe karakterler konsolda doğru görünsün */
    timeBeginPeriod(1);          /* Sleep() çözünürlüğünü ~15 ms'den 1 ms'ye indir */
#endif
    if (log_filepath != NULL) {
        g_log_file = fopen(log_filepath, "w");
        if (g_log_file == NULL) {
            fprintf(stderr, "[HATA] Log dosyası açılamadı: '%s'\n", log_filepath);
            return -1;
        }
    }
    if (pthread_mutex_init(&g_log_lock, NULL) != 0) {
        if (g_log_file != NULL) {
            fclose(g_log_file);
            g_log_file = NULL;
        }
        return -1;
    }
    g_start_time_ms = get_monotonic_ms();
    g_logger_initialized = true;
    return 0;
}

void logger_set_quiet(bool quiet) {
    g_quiet = quiet;
}

FILE *logger_get_file(void) {
    return g_log_file;
}

void logger_close(void) {
    if (!g_logger_initialized) {
        return;
    }
    fflush(stdout);
    if (g_log_file != NULL) {
        fclose(g_log_file);
        g_log_file = NULL;
    }
    g_logger_initialized = false;
    pthread_mutex_destroy(&g_log_lock);
#ifdef _WIN32
    timeEndPeriod(1);
#endif
}

/* ---- Ortak yazma fonksiyonu ---- */

/**
 * @brief Bütün log satırlarının geçtiği tek nokta.
 *
 * Zaman damgası kilit alındıktan sonra okunur; böylece satırlar dosyada
 * her zaman artan zaman sırasıyla yer alır.
 *
 * @param tag    8 sütuna hizalanmış olay etiketi.
 * @param detail true ise sessiz modda ekrana yazılmayan ayrıntı olayıdır.
 */
static void write_line(const char *tag, bool detail, const char *fmt, va_list args) {
    char message[1024];
    vsnprintf(message, sizeof(message), fmt, args);

    if (!g_logger_initialized) {
        printf("[%s] %s\n", tag, message);
        return;
    }

    pthread_mutex_lock(&g_log_lock);
    double elapsed = get_elapsed_ms();
    if (!(detail && g_quiet)) {
        printf("[%9.2f ms] [%s] %s\n", elapsed, tag, message);
#ifdef _WIN32
        fflush(stdout); /* Windows konsolunda satır arabelleği yoktur */
#endif
    }
    if (g_log_file != NULL) {
        fprintf(g_log_file, "[%9.2f ms] [%s] %s\n", elapsed, tag, message);
    }
    pthread_mutex_unlock(&g_log_lock);
}

/** @brief Sessiz modda gizlenen ayrıntı olaylarını yazar. */
static void write_detail(const char *tag, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    write_line(tag, true, fmt, args);
    va_end(args);
}

/* ---- Olay loglama fonksiyonları ---- */

void log_produce(const char *thread_id, const char *buffer_name, int item_value, int current_count, int capacity) {
    write_detail("ÜRETİM  ", "İş parçacığı %s -> %s tamponuna %d değerini üretti (Doluluk: %d/%d)",
                 thread_id, buffer_name, item_value, current_count, capacity);
}

void log_consume(const char *thread_id, const char *buffer_name, int item_value, int current_count, int capacity) {
    write_detail("TÜKETİM ", "İş parçacığı %s <- %s tamponundan %d değerini tüketti (Doluluk: %d/%d)",
                 thread_id, buffer_name, item_value, current_count, capacity);
}

void log_lock_acquire(const char *thread_id, const char *resource_name) {
    write_detail("SENKRON ", "İş parçacığı %s, %s kilidini aldı", thread_id, resource_name);
}

void log_lock_release(const char *thread_id, const char *resource_name) {
    write_detail("SENKRON ", "İş parçacığı %s, %s kilidini bıraktı", thread_id, resource_name);
}

void log_wait(const char *thread_id, const char *resource_name, const char *reason) {
    write_detail("BEKLEME ", "İş parçacığı %s, %s için bekliyor (%s)", thread_id, resource_name, reason);
}

void log_blocked(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    write_line("BLOKE   ", false, fmt, args);
    va_end(args);
}

void log_deadlock(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    write_line("DEADLOCK", false, fmt, args);
    va_end(args);
}

void log_info(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    write_line("BİLGİ   ", false, fmt, args);
    va_end(args);
}

void log_error(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    write_line("HATA    ", false, fmt, args);
    va_end(args);
}
