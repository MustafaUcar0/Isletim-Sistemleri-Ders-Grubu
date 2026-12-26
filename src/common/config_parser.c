/**
 * @file config_parser.c
 * @brief Yapılandırma dosyası ayrıştırıcısı gerçeklemesi.
 *
 * Ödev yönergesindeki tüm kuralları (tampon boyutları, çalışma süresi,
 * üretici/tüketici/zincirleme bağlantılar, ms cinsinden aralıklar, yorumlar
 * ve en az 3 iş parçacığı kuralı) denetler.
 */

#include "config_parser.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* -------------------------------------------------------------------------- */
/* Yardımcı İç Fonksiyonlar                                                   */
/* -------------------------------------------------------------------------- */

/**
 * @brief Satırdaki "//" yorum kısmını temizler ve baştaki/sondaki boşlukları kırpar.
 */
static char *strip_comment_and_trim(char *line) {
    /* "//" yorum başlangıcını bul ve satırı orada sonlandır */
    char *comment = strstr(line, "//");
    if (comment != NULL) {
        *comment = '\0';
    }

    /* Baştaki boşlukları atla */
    char *start = line;
    while (*start != '\0' && isspace((unsigned char)*start)) {
        start++;
    }

    /* Sondaki boşlukları (\r, \n, boşluk, sekme) temizle */
    size_t len = strlen(start);
    while (len > 0 && isspace((unsigned char)start[len - 1])) {
        start[len - 1] = '\0';
        len--;
    }

    return start;
}

/**
 * @brief Metnin tamamının pozitif veya sıfır bir tamsayı olup olmadığını denetler.
 */
static bool parse_non_negative_int(const char *str, int *out_val) {
    if (str == NULL || *str == '\0') {
        return false;
    }

    char *endptr = NULL;
    long val = strtol(str, &endptr, 10);
    if (*endptr != '\0' || val < 0 || val > 100000000L) {
        return false;
    }

    *out_val = (int)val;
    return true;
}

/**
 * @brief Tampon veya iş parçacığı adı geçerli karakterlerden mi oluşuyor kontrol eder.
 */
static bool is_valid_identifier(const char *str) {
    if (str == NULL || *str == '\0' || strlen(str) >= MAX_NAME_LEN) {
        return false;
    }
    for (size_t i = 0; str[i] != '\0'; i++) {
        unsigned char c = (unsigned char)str[i];
        if (!isalnum(c) && c != '_') {
            return false;
        }
    }
    return true;
}

/**
 * @brief Tampon tanımı satırını ayrıştırır (örn. "A[22]").
 */
static int parse_buffer_line(const char *line, int line_no, SystemConfig *cfg) {
    const char *lbracket = strchr(line, '[');
    const char *rbracket = strchr(line, ']');

    /* Köşeli parantez yerleşimi ve kapanış kontrolü */
    if (lbracket == NULL || rbracket == NULL || rbracket < lbracket || *(rbracket + 1) != '\0') {
        fprintf(stderr, "[HATA] Satır %d: Geçersiz tampon tanımı: '%s'\n", line_no, line);
        return -1;
    }

    if (cfg->buffer_count >= MAX_BUFFERS) {
        fprintf(stderr, "[HATA] Satır %d: Maksimum tampon sayısı (%d) aşıldı.\n", line_no, MAX_BUFFERS);
        return -1;
    }

    /* Tampon adını çıkar */
    size_t name_len = (size_t)(lbracket - line);
    if (name_len == 0 || name_len >= MAX_NAME_LEN) {
        fprintf(stderr, "[HATA] Satır %d: Geçersiz tampon adı uzunluğu.\n", line_no);
        return -1;
    }

    char name[MAX_NAME_LEN];
    memcpy(name, line, name_len);
    name[name_len] = '\0';

    /* "A [5]" gibi yazımlarda ad ile parantez arasındaki boşluğu temizle */
    char *trimmed_name = strip_comment_and_trim(name);
    memmove(name, trimmed_name, strlen(trimmed_name) + 1);

    if (!is_valid_identifier(name)) {
        fprintf(stderr, "[HATA] Satır %d: Geçersiz tampon adı: '%s'\n", line_no, name);
        return -1;
    }

    if (config_find_buffer(cfg, name) != INVALID_BUF_INDEX) {
        fprintf(stderr, "[HATA] Satır %d: '%s' tamponu birden fazla kez tanımlanmış.\n", line_no, name);
        return -1;
    }

    /* Kapasite değerini çıkar */
    size_t cap_len = (size_t)(rbracket - lbracket - 1);
    if (cap_len == 0 || cap_len >= 32) {
        fprintf(stderr, "[HATA] Satır %d: Tampon kapasitesi boş veya geçersiz.\n", line_no);
        return -1;
    }

    char cap_str[32];
    memcpy(cap_str, lbracket + 1, cap_len);
    cap_str[cap_len] = '\0';

    int capacity = 0;
    if (!parse_non_negative_int(strip_comment_and_trim(cap_str), &capacity) || capacity <= 0) {
        fprintf(stderr, "[HATA] Satır %d: Tampon kapasitesi pozitif tamsayı olmalıdır: '%s'\n",
                line_no, cap_str);
        return -1;
    }

    BufferConfig *buf = &cfg->buffers[cfg->buffer_count++];
    memcpy(buf->name, name, sizeof(name));
    buf->capacity = capacity;
    return 0;
}

/**
 * @brief Bağlantı satırını ayrıştırır (örn. "P1>A", "A>C1", "B>C3>A").
 */
static int parse_connection_line(const char *line, int line_no, SystemConfig *cfg) {
    char copy[MAX_LINE_LEN];
    strncpy(copy, line, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';

    /* '>' ayırıcısına göre parçaları böl (en fazla 3 parça olabilir) */
    char *tokens[4] = {NULL, NULL, NULL, NULL};
    int count = 0;

    char *p = copy;
    while (p != NULL && count < 4) {
        char *gt = strchr(p, '>');
        if (gt != NULL) {
            *gt = '\0';
            tokens[count++] = p;
            p = gt + 1;
        } else {
            tokens[count++] = p;
            p = NULL;
        }
    }

    if (count != 2 && count != 3) {
        fprintf(stderr, "[HATA] Satır %d: Geçersiz bağlantı biçimi: '%s'\n", line_no, line);
        return -1;
    }

    /* Parçalardaki olası iç boşlukları kırp ve tanımlayıcı doğrula */
    for (int i = 0; i < count; i++) {
        tokens[i] = strip_comment_and_trim(tokens[i]);
        if (!is_valid_identifier(tokens[i])) {
            fprintf(stderr, "[HATA] Satır %d: Bağlantıda geçersiz kimlik: '%s'\n", line_no, tokens[i]);
            return -1;
        }
    }

    if (cfg->thread_count >= MAX_THREADS) {
        fprintf(stderr, "[HATA] Satır %d: Maksimum iş parçacığı sayısı (%d) aşıldı.\n",
                line_no, MAX_THREADS);
        return -1;
    }

    ThreadConfig new_th;
    memset(&new_th, 0, sizeof(new_th));
    new_th.input_buffer_idx = INVALID_BUF_INDEX;
    new_th.output_buffer_idx = INVALID_BUF_INDEX;

    if (count == 2) {
        /* 2 parçalı bağlantı: P1>A (Üretici) veya A>C1 (Tüketici) */
        int left_buf = config_find_buffer(cfg, tokens[0]);
        int right_buf = config_find_buffer(cfg, tokens[1]);

        if (left_buf == INVALID_BUF_INDEX && right_buf != INVALID_BUF_INDEX) {
            /* Üretici: P1>A */
            new_th.role = ROLE_PRODUCER;
            strncpy(new_th.id, tokens[0], MAX_NAME_LEN - 1);
            new_th.output_buffer_idx = right_buf;
        } else if (left_buf != INVALID_BUF_INDEX && right_buf == INVALID_BUF_INDEX) {
            /* Tüketici: A>C1 */
            new_th.role = ROLE_CONSUMER;
            strncpy(new_th.id, tokens[1], MAX_NAME_LEN - 1);
            new_th.input_buffer_idx = left_buf;
        } else if (left_buf != INVALID_BUF_INDEX && right_buf != INVALID_BUF_INDEX) {
            fprintf(stderr, "[HATA] Satır %d: İki tampon doğrudan bağlanamaz: '%s'\n", line_no, line);
            return -1;
        } else {
            fprintf(stderr, "[HATA] Satır %d: Tanımsız tampon referansı: '%s'\n", line_no, line);
            return -1;
        }
    } else {
        /* 3 parçalı bağlantı: B>C3>A (Tüketici-Üretici) */
        int in_buf = config_find_buffer(cfg, tokens[0]);
        int out_buf = config_find_buffer(cfg, tokens[2]);

        if (in_buf == INVALID_BUF_INDEX) {
            fprintf(stderr, "[HATA] Satır %d: Girdi tamponu '%s' tanımlı değil.\n", line_no, tokens[0]);
            return -1;
        }
        if (out_buf == INVALID_BUF_INDEX) {
            fprintf(stderr, "[HATA] Satır %d: Çıktı tamponu '%s' tanımlı değil.\n", line_no, tokens[2]);
            return -1;
        }
        if (config_find_buffer(cfg, tokens[1]) != INVALID_BUF_INDEX) {
            fprintf(stderr, "[HATA] Satır %d: İş parçacığı kimliği '%s' bir tampon adıyla çakışıyor.\n",
                    line_no, tokens[1]);
            return -1;
        }

        new_th.role = ROLE_CONSUMER_PRODUCER;
        strncpy(new_th.id, tokens[1], MAX_NAME_LEN - 1);
        new_th.input_buffer_idx = in_buf;
        new_th.output_buffer_idx = out_buf;
    }

    /* Ayar anahtarları iş parçacığı kimliği olarak kullanılamaz (t:20 ile karışır) */
    if (strcmp(new_th.id, "t") == 0 || strcmp(new_th.id, "deadlock") == 0 ||
        strcmp(new_th.id, "recovery") == 0) {
        fprintf(stderr, "[HATA] Satır %d: '%s' ayrılmış bir anahtardır, kimlik olamaz.\n",
                line_no, new_th.id);
        return -1;
    }

    if (config_find_thread(cfg, new_th.id) != -1) {
        fprintf(stderr, "[HATA] Satır %d: '%s' iş parçacığı birden fazla kez tanımlanmış.\n",
                line_no, new_th.id);
        return -1;
    }

    cfg->threads[cfg->thread_count++] = new_th;
    return 0;
}

/**
 * @brief 0/1 veya false/true değerini okur (deadlock ve recovery anahtarları için).
 */
static int parse_bool_value(const char *key, const char *val, int line_no, bool *out) {
    if (strcmp(val, "1") == 0 || strcmp(val, "true") == 0) {
        *out = true;
        return 0;
    }
    if (strcmp(val, "0") == 0 || strcmp(val, "false") == 0) {
        *out = false;
        return 0;
    }
    fprintf(stderr, "[HATA] Satır %d: %s değeri 0/1 veya false/true olmalıdır.\n", line_no, key);
    return -1;
}

/**
 * @brief İki nokta içeren satırları ayrıştırır (örn. "t:20", "P1:2", "deadlock:1").
 */
static int parse_colon_line(const char *line, int line_no, SystemConfig *cfg) {
    const char *colon = strchr(line, ':');
    if (colon == NULL || strchr(colon + 1, ':') != NULL) {
        fprintf(stderr, "[HATA] Satır %d: Geçersiz anahtar:değer biçimi: '%s'\n", line_no, line);
        return -1;
    }

    size_t key_len = (size_t)(colon - line);
    if (key_len == 0 || key_len >= MAX_NAME_LEN) {
        fprintf(stderr, "[HATA] Satır %d: Geçersiz anahtar uzunluğu.\n", line_no);
        return -1;
    }

    char key[MAX_NAME_LEN];
    memcpy(key, line, key_len);
    key[key_len] = '\0';

    char val_buf[64];
    strncpy(val_buf, colon + 1, sizeof(val_buf) - 1);
    val_buf[sizeof(val_buf) - 1] = '\0';

    char *trimmed_key = strip_comment_and_trim(key);
    char *trimmed_val = strip_comment_and_trim(val_buf);

    /* 1. Çalışma süresi tanımı: t:20 */
    if (strcmp(trimmed_key, "t") == 0) {
        int sec = 0;
        if (!parse_non_negative_int(trimmed_val, &sec) || sec <= 0) {
            fprintf(stderr, "[HATA] Satır %d: Çalışma süresi (t) pozitif tamsayı olmalıdır: '%s'\n",
                    line_no, trimmed_val);
            return -1;
        }
        cfg->duration_sec = sec;
        cfg->has_duration = true;
        return 0;
    }

    /* 2. İsteğe bağlı anahtarlar: deadlock:1 (yapay kilitlenme), recovery:0 (çözme kapalı) */
    if (strcmp(trimmed_key, "deadlock") == 0) {
        return parse_bool_value(trimmed_key, trimmed_val, line_no, &cfg->deadlock_mode);
    }
    if (strcmp(trimmed_key, "recovery") == 0) {
        return parse_bool_value(trimmed_key, trimmed_val, line_no, &cfg->recovery_mode);
    }

    /* 3. İş parçacığı zamanlama aralığı: P1:2, C1:3 vb. */
    int th_idx = config_find_thread(cfg, trimmed_key);
    if (th_idx < 0) {
        fprintf(stderr, "[HATA] Satır %d: Süresi verilen '%s' iş parçacığı önce tanımlanmalıdır.\n",
                line_no, trimmed_key);
        return -1;
    }

    int ms = 0;
    if (!parse_non_negative_int(trimmed_val, &ms)) {
        fprintf(stderr, "[HATA] Satır %d: '%s' için geçersiz süre (ms): '%s'\n",
                line_no, trimmed_key, trimmed_val);
        return -1;
    }

    cfg->threads[th_idx].interval_ms = ms;
    cfg->threads[th_idx].has_interval = true;
    return 0;
}

/**
 * @brief Dosya okunduktan sonra ödev gereksinimlerine göre bütünlük doğrulaması yapar.
 */
static int validate_config(const SystemConfig *cfg) {
    if (cfg->buffer_count == 0) {
        fprintf(stderr, "[HATA] Yapılandırma dosyasında en az bir tampon tanımlanmalıdır.\n");
        return -2;
    }

    if (!cfg->has_duration || cfg->duration_sec <= 0) {
        fprintf(stderr, "[HATA] Çalışma süresi (örn. t:60) tanımlanmamış.\n");
        return -2;
    }

    if (cfg->thread_count < MIN_THREADS) {
        fprintf(stderr, "[HATA] Ödev gereksinimi gereği en az %d iş parçacığı olmalıdır (bulunan: %d).\n",
                MIN_THREADS, cfg->thread_count);
        return -2;
    }

    for (int i = 0; i < cfg->thread_count; i++) {
        if (!cfg->threads[i].has_interval) {
            fprintf(stderr, "[HATA] '%s' iş parçacığı için çalışma aralığı (ms) tanımlanmamış.\n",
                    cfg->threads[i].id);
            return -2;
        }
    }

    /* Bağlantısı eksik tampon hata değildir ama sistemi tıkayabilir: kullanıcıyı uyar */
    for (int b = 0; b < cfg->buffer_count; b++) {
        bool has_producer = false;
        bool has_consumer = false;
        for (int i = 0; i < cfg->thread_count; i++) {
            has_producer |= (cfg->threads[i].output_buffer_idx == b);
            has_consumer |= (cfg->threads[i].input_buffer_idx == b);
        }
        if (!has_producer || !has_consumer) {
            fprintf(stderr, "[UYARI] '%s' tamponunun %s yok; bağlı iş parçacıkları kalıcı bekleyebilir.\n",
                    cfg->buffers[b].name, has_producer ? "tüketicisi" : "üreticisi");
        }
    }

    return 0;
}

/* -------------------------------------------------------------------------- */
/* Dışa Açık API Fonksiyonları                                                */
/* -------------------------------------------------------------------------- */

int config_find_buffer(const SystemConfig *config, const char *name) {
    if (config == NULL || name == NULL) {
        return INVALID_BUF_INDEX;
    }
    for (int i = 0; i < config->buffer_count; i++) {
        if (strcmp(config->buffers[i].name, name) == 0) {
            return i;
        }
    }
    return INVALID_BUF_INDEX;
}

int config_find_thread(const SystemConfig *config, const char *id) {
    if (config == NULL || id == NULL) {
        return -1;
    }
    for (int i = 0; i < config->thread_count; i++) {
        if (strcmp(config->threads[i].id, id) == 0) {
            return i;
        }
    }
    return -1;
}

int config_parse_file(const char *filepath, SystemConfig *config) {
    if (filepath == NULL || config == NULL) {
        fprintf(stderr, "[HATA] Geçersiz parametre: filepath veya config NULL.\n");
        return -1;
    }

    FILE *fp = fopen(filepath, "r");
    if (fp == NULL) {
        fprintf(stderr, "[HATA] Yapılandırma dosyası açılamadı: '%s'\n", filepath);
        return -1;
    }

    memset(config, 0, sizeof(SystemConfig));
    config->recovery_mode = true;

    char raw_line[MAX_LINE_LEN];
    int line_no = 0;
    int status = 0;

    while (fgets(raw_line, sizeof(raw_line), fp) != NULL) {
        line_no++;

        /* Not Defteri'nin dosya başına eklediği UTF-8 BOM işaretini atla */
        char *text = raw_line;
        if (line_no == 1 && strncmp(text, "\xEF\xBB\xBF", 3) == 0) {
            text += 3;
        }

        /* Satır arabelleğe sığmadıysa kalanını oku; yalnızca yorum taşıyorsa sorun yoktur */
        if (strchr(raw_line, '\n') == NULL && !feof(fp)) {
            int ch;
            while ((ch = fgetc(fp)) != EOF && ch != '\n') {
            }
            if (strstr(raw_line, "//") == NULL) {
                fprintf(stderr, "[HATA] Satır %d: Satır çok uzun (en fazla %d karakter).\n",
                        line_no, MAX_LINE_LEN - 2);
                fclose(fp);
                return -1;
            }
        }

        char *line = strip_comment_and_trim(text);

        /* Boş veya yalnızca yorum içeren satırları atla */
        if (*line == '\0') {
            continue;
        }

        if (strchr(line, '[') != NULL) {
            status = parse_buffer_line(line, line_no, config);
        } else if (strchr(line, '>') != NULL) {
            status = parse_connection_line(line, line_no, config);
        } else if (strchr(line, ':') != NULL) {
            status = parse_colon_line(line, line_no, config);
        } else {
            fprintf(stderr, "[HATA] Satır %d: Tanınmayan yapılandırma ifadesi: '%s'\n", line_no, line);
            status = -1;
        }

        if (status != 0) {
            fclose(fp);
            return status;
        }
    }

    fclose(fp);
    return validate_config(config);
}

const char *config_role_to_string(ThreadRole role) {
    switch (role) {
        case ROLE_PRODUCER:          return "Üretici";
        case ROLE_CONSUMER:          return "Tüketici";
        case ROLE_CONSUMER_PRODUCER: return "Tüketici-Üretici";
        default:                     return "Bilinmeyen";
    }
}

void config_print_summary(const SystemConfig *config) {
    if (config == NULL) {
        return;
    }

    printf("============================================================\n");
    printf("              YAPILANDIRMA ÖZETİ                            \n");
    printf("============================================================\n");
    printf("Çalışma Süresi : %d saniye\n", config->duration_sec);
    printf("Kilitlenme Modu: %s\n", config->deadlock_mode ? "Aktif (zıt sırada kilitleme)" : "Normal");
    printf("Kilitlenme Çözme: %s\n", config->recovery_mode ? "Açık (kurban geri çekilir)" : "Kapalı");

    printf("\nPaylaşılan Tamponlar (%d adet):\n", config->buffer_count);
    for (int i = 0; i < config->buffer_count; i++) {
        printf("  [%d] Tampon %-4s | Kapasite: %d\n",
               i, config->buffers[i].name, config->buffers[i].capacity);
    }

    printf("\nİş Parçacıkları (%d adet):\n", config->thread_count);
    for (int i = 0; i < config->thread_count; i++) {
        const ThreadConfig *th = &config->threads[i];
        const char *in_name = (th->input_buffer_idx != INVALID_BUF_INDEX)
                              ? config->buffers[th->input_buffer_idx].name : "-";
        const char *out_name = (th->output_buffer_idx != INVALID_BUF_INDEX)
                               ? config->buffers[th->output_buffer_idx].name : "-";
        printf("  [%2d] %-5s | Rol: %-17s | Girdi: %-3s | Çıktı: %-3s | Süre: %d ms\n",
               i, th->id, config_role_to_string(th->role), in_name, out_name, th->interval_ms);
    }
    printf("============================================================\n");
}
