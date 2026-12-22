CFLAGS  ?= -O2 -g
WARN    := -std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror
INC     := -Iinclude -Itools
SAN     := -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all
ARM     := arm-none-eabi-

FIRMWARE := src/qrs.c src/hr.c
READER   := tools/wfdb.c
HEADERS  := $(wildcard include/*.h tools/*.h)
RECORDS  := $(shell cat data/RECORDS 2>/dev/null)

.PHONY: all test coverage lint data bench check size clean

all: build/bench build/monitor

build:
	mkdir -p $@

build/bench: tools/bench.c tools/score.c $(READER) $(FIRMWARE) $(HEADERS) | build
	$(CC) $(CFLAGS) $(WARN) $(INC) $(filter %.c,$^) -o $@

build/monitor: tools/monitor.c $(READER) $(FIRMWARE) $(HEADERS) | build
	$(CC) $(CFLAGS) $(WARN) $(INC) $(filter %.c,$^) -o $@

build/test: tests/test.c tools/score.c $(READER) $(FIRMWARE) $(HEADERS) | build
	$(CC) $(SAN) $(WARN) $(INC) $(filter %.c,$^) -o $@

# Unit tests, with memory and overflow errors made fatal.
test: build/test
	./build/test

coverage: | build
	rm -f build/cov*
	$(CC) -O0 --coverage $(WARN) $(INC) tests/test.c tools/score.c $(READER) $(FIRMWARE) -o build/cov
	./build/cov
	gcovr --root . --filter src/ build

lint:
	cppcheck --enable=warning,style,performance,portability --std=c11 \
	  --error-exitcode=1 --suppress=missingIncludeSystem --quiet $(INC) src tools

data:
	./scripts/fetch_mitdb.sh data

# Score every record; writes the table and the beat positions.
bench: build/bench
	./build/bench -d build/beats.txt data $(RECORDS) | tee build/mitdb.txt

# Fails if the scores differ from the published table.
check: bench
	diff results/mitdb.txt build/mitdb.txt

# Flash and RAM on a Cortex-M4, no floating point unit used.
size: | build
	$(ARM)gcc -Os -mcpu=cortex-m4 -mthumb -mfloat-abi=soft $(WARN) $(INC) -c src/qrs.c -o build/qrs.o
	$(ARM)gcc -Os -mcpu=cortex-m4 -mthumb -mfloat-abi=soft $(WARN) $(INC) -c src/hr.c -o build/hr.o
	$(ARM)gcc -Os -mcpu=cortex-m4 -mthumb -mfloat-abi=soft $(WARN) $(INC) -c scripts/ram.c -o build/ram.o
	$(ARM)size build/qrs.o build/hr.o
	@echo "state held in RAM:"
	@$(ARM)nm -S --radix=d build/ram.o
	@echo "library calls:"
	@$(ARM)nm -u build/qrs.o build/hr.o

clean:
	rm -rf build
