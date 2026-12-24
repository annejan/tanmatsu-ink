# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: CC0-1.0
file(GLOB FILM "../src/*.c")
idf_component_register(
	SRCS "main.c" ${FILM}
	PRIV_REQUIRES esp_app_format esp_timer fatfs nvs_flash badge-bsp tpk_display tpk_audio tpk_badge_hid tpk_sdlog tpk_crashlog
	INCLUDE_DIRS "."
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-misleading-indentation)
set_source_files_properties(${FILM} PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math;-fno-finite-math-only")
