CC ?= gcc
AR ?= ar
CFLAGS ?= -O3 -Wall -Wextra -Werror

BUILD_DIR ?= build-make
CJSON_OBJECT := $(BUILD_DIR)/cJSON.o
CORE_OBJECT := $(BUILD_DIR)/agemir_api.o
CORE_LIBRARY := $(BUILD_DIR)/libagemir_core.a
CLI := $(BUILD_DIR)/agemir
API_SMOKE := $(BUILD_DIR)/api-smoke
API_SIM_SMOKE := $(BUILD_DIR)/api-simulation-smoke
CORE_HEADERS := $(wildcard projectLibraries/*.h)
THIRD_PARTY_CFLAGS := -Ithird_party/cjson
LDLIBS_COMMON := -lcurl -lm

.PHONY: all cli core test-api clean

all: cli core

$(BUILD_DIR):
	mkdir -p $@

$(CJSON_OBJECT): third_party/cjson/cJSON.c third_party/cjson/cJSON.h | $(BUILD_DIR)
	$(CC) -O3 $(THIRD_PARTY_CFLAGS) -c $< -o $@

$(CLI): Agemir.c agemir_api.h $(CORE_HEADERS) $(CJSON_OBJECT) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(THIRD_PARTY_CFLAGS) -DOLLAMA_ENABLED=1 $< $(CJSON_OBJECT) $(LDLIBS_COMMON) -o $@

cli: $(CLI)

$(CORE_OBJECT): agemir_api.c agemir_api.h Agemir.c $(CORE_HEADERS) third_party/cjson/cJSON.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(THIRD_PARTY_CFLAGS) -DOLLAMA_ENABLED=1 -c $< -o $@

$(CORE_LIBRARY): $(CORE_OBJECT) $(CJSON_OBJECT)
	$(AR) rcs $@ $^

core: $(CORE_LIBRARY)

$(API_SMOKE): tests/api_smoke.c agemir_api.h $(CORE_OBJECT) $(CJSON_OBJECT) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $< $(CORE_OBJECT) $(CJSON_OBJECT) $(LDLIBS_COMMON) -o $@

$(API_SIM_SMOKE): tests/api_simulation_smoke.c agemir_api.c agemir_api.h Agemir.c $(CORE_HEADERS) $(CJSON_OBJECT) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(THIRD_PARTY_CFLAGS) -DOLLAMA_ENABLED=0 -pthread tests/api_simulation_smoke.c agemir_api.c $(CJSON_OBJECT) $(LDLIBS_COMMON) -o $@

test-api: $(API_SMOKE) $(API_SIM_SMOKE)
	tmp=$$(mktemp -d); cp -R resources $$tmp/resources; (cd $$tmp && $(abspath $(API_SMOKE)) && $(abspath $(API_SIM_SMOKE))); status=$$?; rm -rf $$tmp; exit $$status

clean:
	rm -rf $(BUILD_DIR)
