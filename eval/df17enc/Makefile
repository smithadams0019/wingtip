# Host build of the DF17 re-encoder and its tests. Output goes to ../../build/eval/.
CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -D_POSIX_C_SOURCE=200809L
LDLIBS  = -lm
OUT     = ../../build/eval

all: $(OUT)/trace2avr $(OUT)/test_df17

$(OUT):
	mkdir -p $@

$(OUT)/test_df17: test_df17.c df17.c df17.h | $(OUT)
	$(CC) $(CFLAGS) -o $@ test_df17.c df17.c $(LDLIBS)

$(OUT)/trace2avr: trace2avr.c df17.c df17.h | $(OUT)
	$(CC) $(CFLAGS) -o $@ trace2avr.c df17.c $(LDLIBS)

test: $(OUT)/test_df17
	$(OUT)/test_df17

clean:
	rm -f $(OUT)/trace2avr $(OUT)/test_df17

.PHONY: all test clean
