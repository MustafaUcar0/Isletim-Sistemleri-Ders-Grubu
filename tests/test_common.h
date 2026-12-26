/**
 * @file test_common.h
 * @brief Testlerde kullanılan basit denetim makrosu.
 */

#ifndef TEST_COMMON_H
#define TEST_COMMON_H

#include <stdio.h>
#include <stdlib.h>

/** @brief Koşul sağlanmıyorsa yerini yazıp testi başarısız olarak bitirir. */
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "[BAŞARISIZ] %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            exit(EXIT_FAILURE);                                              \
        }                                                                    \
    } while (0)

#endif /* TEST_COMMON_H */
