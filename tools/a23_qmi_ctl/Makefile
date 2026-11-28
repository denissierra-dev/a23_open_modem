# SPDX-License-Identifier: MIT
CC      = /home/denissierra/toolchains/aarch64-musl/bin/aarch64-linux-gcc
CFLAGS  := -std=gnu11 -static -O2 -Wall -Wextra -Werror -Iinclude
SRC     := src/main.c src/qrtr_client.c src/qmi_codec.c src/qmi_services.c
OUT     := build/a23_qmi_ctl

.PHONY: all clean
all: $(OUT)
$(OUT): $(SRC) $(wildcard include/*.h)
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(SRC)
clean:
	rm -rf build
