include upgradeable_versions.mk

#
# address_standardizer
#
EXTENSION = address_standardizer
DATA_EXTENSION = address_standardizer_data_us
DATA_EXTENSION_BR = address_standardizer_data_br

#
# To set the version, edit the default in the control file
#
AS_VERSION = $(shell grep default $(EXTENSION).control | cut -f2 -d'=' | tr -d "' ")
UPGRADEABLE_FROM = $(filter-out $(AS_VERSION),$(UPGRADEABLE_VERSIONS))

#
# Use default PostgreSQL or change this to point to the
# install you are building against
#
PG_CONFIG = pg_config
PYTHON ?= python3

MODULE_big = $(EXTENSION)
DATA = $(DATA_EXTENSION).control $(DATA_EXTENSION_BR).control

DISTNAME = $(EXTENSION)-$(AS_VERSION)
DISTARCHIVE = $(DISTNAME).tar.gz

SRCS = $(wildcard src/*.c)
OBJS = $(SRCS:.c=.o)

DATA_built = \
	data/$(EXTENSION)--$(AS_VERSION).sql \
	data/$(EXTENSION)--$(AS_VERSION)--ANY.sql \
	data/$(EXTENSION)--ANY--$(AS_VERSION).sql \
	$(UPGRADEABLE_FROM:%=data/$(EXTENSION)--%--ANY.sql) \
	data/$(DATA_EXTENSION)--$(AS_VERSION).sql \
	data/$(DATA_EXTENSION)--$(AS_VERSION)--ANY.sql \
	data/$(DATA_EXTENSION)--ANY--$(AS_VERSION).sql \
	$(UPGRADEABLE_FROM:%=data/$(DATA_EXTENSION)--%--ANY.sql) \
	data/$(DATA_EXTENSION_BR)--$(AS_VERSION).sql \
	data/$(DATA_EXTENSION_BR)--$(AS_VERSION)--ANY.sql \
	data/$(DATA_EXTENSION_BR)--ANY--$(AS_VERSION).sql

REGRESS_OPTS = --inputdir=test --outputdir=test
REGRESS = \
	init-extensions \
	debug_standardize_address \
	parseaddress \
	standardize_address_1 \
	standardize_address_2 \
	standardize_address_br \
	security_bounds \
	upgrade

#PG_LIBS
#LIBS +=

PG_CPPFLAGS += -DAS_VERSION=\"$(AS_VERSION)\" -DPCRE_VERSION=2
#PG_CFLAGS +=
SHLIB_LINK += -lpcre2-8

EXTRA_CLEAN = \
	$(DATA_built) \
	data/$(EXTENSION)_core.sql \
	data/$(DATA_EXTENSION)_core.sql \
	data/$(DATA_EXTENSION_BR)_core.sql \
	test/rules_api_test \
	test/rules_api_test.exe \
	$(DISTARCHIVE)

ifdef DEBUG
COPT += -O0 -Werror -g
endif

all: $(DATA_built)

data:
	mkdir -p $@

data/$(EXTENSION)_core.sql: sql/01_types.sql sql/12_functions.sql | data
	cat $^ > $@

data/$(DATA_EXTENSION)_core.sql: sql/13_us_lex.sql sql/14_us_gaz.sql sql/15_us_rules.sql sql/16_data_extension.sql | data
	cat $^ > $@

data/$(DATA_EXTENSION_BR)_core.sql: sql/23_br_lex.sql sql/24_br_gaz.sql sql/25_br_rules.sql sql/26_br_data_extension.sql | data
	cat $^ > $@

data/$(EXTENSION)--$(AS_VERSION).sql: data/$(EXTENSION)_core.sql | data
	cat $^ > $@

data/$(EXTENSION)--ANY--$(AS_VERSION).sql: sql/11_upgrade_preflight.sql sql/12_functions.sql | data
	cat $^ > $@

data/%--ANY.sql: upgradeable_versions.mk | data
	printf '%s\n' '-- Just tag extension version as "ANY"' '-- Installed by $(EXTENSION) $(AS_VERSION)' > $@

data/$(DATA_EXTENSION)--$(AS_VERSION).sql: data/$(DATA_EXTENSION)_core.sql | data
	cat $^ > $@

data/$(DATA_EXTENSION)--ANY--$(AS_VERSION).sql: data/$(DATA_EXTENSION)_core.sql | data
	cat $^ > $@

data/$(DATA_EXTENSION_BR)--$(AS_VERSION).sql: data/$(DATA_EXTENSION_BR)_core.sql | data
	cat $^ > $@

data/$(DATA_EXTENSION_BR)--ANY--$(AS_VERSION).sql: data/$(DATA_EXTENSION_BR)_core.sql | data
	cat $^ > $@


.PHONY: dist check installcheck installcheck-latin1 test-rules-api test-br-data-generator
dist:
	git archive --prefix=$(DISTNAME)/ HEAD | gzip > $(DISTARCHIVE)


PGXS := $(shell $(PG_CONFIG) --pgxs)
include $(PGXS)


test-rules-api: test/rules_api_test
	./test/rules_api_test

test-br-data-generator:
	$(PYTHON) test/test_generate_br_data.py -q

# gettext() lives in libc on glibc/Linux; other ports with NLS need -lintl
ifeq ($(enable_nls),yes)
ifneq ($(PORTNAME),linux)
RULES_API_TEST_LIBS = -lintl
endif
endif

ifeq ($(PORTNAME),darwin)
RULES_API_TEST_LDFLAGS = -Wl,-dead_strip
else
RULES_API_TEST_LDFLAGS = -Wl,--gc-sections
endif

test/rules_api_test: test/rules_api_test.c src/gamma.c src/err_param.c \
		src/pagc_tools.c src/tokenize.c src/lexicon.c src/hash.c src/export.c \
		src/analyze.c src/pagc_api.h src/pagc_std_api.h src/gamma.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PG_CPPFLAGS) -DPAGC_STANDALONE \
		-ffunction-sections -Isrc -I$(shell $(PG_CONFIG) --includedir-server) \
		-o $@ $(filter %.c,$^) $(RULES_API_TEST_LDFLAGS) \
		-L$(shell $(PG_CONFIG) --pkglibdir) -lpgcommon -lpgport $(RULES_API_TEST_LIBS)

installcheck: test-rules-api

installcheck-latin1:
	sh tools/run-latin1-check.sh

# PGXS defines a placeholder check recipe. Override it only when requested.
ifneq (,$(filter check,$(MAKECMDGOALS)))
check: test-rules-api
	PG_CONFIG="$(PG_CONFIG)" MAKE="$(MAKE)" sh tools/run-check.sh
endif

.PHONY: check-cppcheck check-clang-tidy check-static-analysis
check-cppcheck:
	@if command -v cppcheck >/dev/null 2>&1 && command -v python3 >/dev/null 2>&1; then \
		./tools/check_cppcheck.sh; \
	else \
		echo "SKIP: cppcheck or python3 is not installed"; \
	fi

check-clang-tidy:
	@if command -v clang-tidy >/dev/null 2>&1 && command -v run-clang-tidy >/dev/null 2>&1 && command -v python3 >/dev/null 2>&1 && { [ -f compile_commands.json ] || command -v intercept-build >/dev/null 2>&1; }; then \
		./tools/check_clang_tidy.sh; \
	else \
		echo "SKIP: clang-tidy, run-clang-tidy, python3, or intercept-build (when compile_commands.json is absent) is not installed"; \
	fi

check-static-analysis: check-cppcheck check-clang-tidy

.PHONY: format
FORMAT_FILES = $(filter-out src/hash.c src/hash.h src/khash.h src/parseaddress-stcities.h src/parseaddress-countries.h,$(wildcard src/*.c src/*.h test/*.c))

format:
	clang-format -i $(FORMAT_FILES)
