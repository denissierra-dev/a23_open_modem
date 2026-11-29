# SPDX-License-Identifier: MIT
CC      = /home/denissierra/toolchains/aarch64-musl/bin/aarch64-linux-gcc
CFLAGS  := -std=gnu11 -static -O2 -Wall -Wextra -Werror
SRC     := a23_ipa_init.c
OUT     := build/a23_ipa_init

.PHONY: all clean
all: $(OUT)
$(OUT): $(SRC)
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(SRC)
clean:
	rm -rf build
