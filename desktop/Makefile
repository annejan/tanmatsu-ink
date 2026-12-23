# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: CC0-1.0
SRC = main.c $(wildcard ../src/*.c)
ink: $(SRC) $(wildcard ../src/*.h)
	$(CC) -O2 -g $(SAN) -ffast-math -fno-finite-math-only -Wall -Wextra -Wno-misleading-indentation -o $@ $(SRC) -lm -lpthread
