CC        := $(CROSS_COMPILE)gcc
HOST_ARCH := $(shell uname -m)
ARCH      ?= $(if $(filter aarch64,$(HOST_ARCH)),arm64,$(HOST_ARCH))
BUILD_DIR ?= build/$(ARCH)
TARGET    := $(BUILD_DIR)/gateway

# 可在命令行覆盖，例如：make deploy-arm64 PEER=root@192.168.10.168
PEER      ?= root@192.168.10.168

INC_DIRS  := src src/base src/comm src/gateway src/ota src/daemon thirdparty
CFLAGS    := -Wall -Wextra -g -O0 -pthread -MMD -MP $(addprefix -I,$(INC_DIRS))
ifdef SYSROOT
  CFLAGS += --sysroot=$(SYSROOT)
endif

LDLIBS    := -lpaho-mqtt3c -lcurl -lcrypto -pthread -lrt -lm

LIB_SRCS  := $(shell find src/base src/comm src/gateway src/ota src/daemon thirdparty -name "*.c" -type f)
LIB_OBJS  := $(patsubst %.c,$(BUILD_DIR)/%.o,$(LIB_SRCS))
MAIN_OBJ  := $(BUILD_DIR)/src/main.o
DEPS      := $(LIB_OBJS:.o=.d) $(MAIN_OBJ:.o=.d)

.PHONY: all arm64 clean deploy deploy-arm64 help

all: $(TARGET)

$(TARGET): $(MAIN_OBJ) $(LIB_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# 在 Debian x86_64 本机交叉编译 R76S 可执行的 ARM64 版本
arm64:
	$(MAKE) CROSS_COMPILE=aarch64-linux-gnu- ARCH=arm64 all

test_%: $(BUILD_DIR)/tests/test_%
	./$<

$(BUILD_DIR)/tests/test_%: tests/test_%.c $(LIB_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $< $(LIB_OBJS) -o $@ $(LDLIBS)

deploy: $(TARGET)
	scp $(TARGET) $(PEER):/usr/local/bin/gateway

deploy-arm64: arm64
	scp build/arm64/gateway $(PEER):/usr/local/bin/gateway

clean:
	rm -rf build build-arm64

help:
	@echo "make                       - 原生编译 build/$(ARCH)/gateway (自动识别本机架构)"
	@echo "make arm64                 - 交叉编译 build/arm64/gateway (R76S ARM64)"
	@echo "make test_<name>           - 编译并运行 tests/test_<name>.c"
	@echo "make deploy PEER=...       - 拷贝当前架构产物到目标板"
	@echo "make deploy-arm64 PEER=... - 交叉编译并拷贝 ARM64 产物到 R76S"
	@echo "make clean                 - 清理所有构建产物"

-include $(DEPS)