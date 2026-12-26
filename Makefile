# Sakarya Üniversitesi - İşletim Sistemleri 2026-2027 Güz Dönem Projesi
#
#   make              os_sim programını derler
#   make test         birim ve bütünleştirme testlerini derleyip çalıştırır
#   make experiments  5 deneyi 60'ar saniye çalıştırır, çıktıları outputs/ altına yazar
#   make clean        derleme ürünlerini siler

CC      = gcc
CFLAGS  = -std=c11 -Wall -Wextra -O2 -g -Isrc -Isrc/common

# İşletim sistemine göre ayarlar (Linux/WSL ve Windows/MinGW)
ifeq ($(OS),Windows_NT)
    LDLIBS  = -lwinmm
    EXE     = .exe
    CLEAN   = cmd /C "del /Q *.exe 2>nul & exit 0"
    RUN     =
else
    CFLAGS += -D_XOPEN_SOURCE=700 -pthread
    LDLIBS  = -pthread
    EXE     =
    CLEAN   = rm -f $(TARGET) $(TESTS)
    RUN     = ./
endif

LIB_SRCS = src/common/config_parser.c src/common/utils.c \
           src/buffer.c src/producer.c src/consumer.c src/deadlock.c src/metrics.c
HEADERS  = $(wildcard src/*.h) $(wildcard src/common/*.h)

TARGET = os_sim$(EXE)
TESTS  = test_parser$(EXE) test_buffer$(EXE) test_deadlock$(EXE)

.PHONY: all test experiments clean

all: $(TARGET)

$(TARGET): $(LIB_SRCS) src/main.c $(HEADERS)
	$(CC) $(CFLAGS) $(LIB_SRCS) src/main.c -o $@ $(LDLIBS)

test_%$(EXE): tests/test_%.c $(LIB_SRCS) $(HEADERS)
	$(CC) $(CFLAGS) $(LIB_SRCS) $< -o $@ $(LDLIBS)

test: $(TESTS)
	$(RUN)test_parser$(EXE)
	$(RUN)test_buffer$(EXE)
	$(RUN)test_deadlock$(EXE)

experiments: $(TARGET)
	$(RUN)$(TARGET) configs/exp1_low_load.cfg outputs/exp1_tam_log.txt --quiet
	$(RUN)$(TARGET) configs/exp2_high_load.cfg outputs/exp2_tam_log.txt --quiet
	$(RUN)$(TARGET) configs/exp3_deadlock.cfg outputs/exp3_tam_log.txt --quiet
	$(RUN)$(TARGET) configs/exp4_bottleneck.cfg outputs/exp4_tam_log.txt --quiet
	$(RUN)$(TARGET) configs/exp5_circular.cfg outputs/exp5_tam_log.txt --quiet

clean:
	$(CLEAN)
