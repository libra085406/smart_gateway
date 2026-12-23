# ==============================================================================
# 1. 基础环境与路径配置
# ==============================================================================

# 编译器：如果外部传了 CROSS_COMPILE=aarch64-linux-gnu-，就变成交叉编译器；
# 没传的话 CROSS_COMPILE 为空，CC 就是普通的 gcc
CC        := $(CROSS_COMPILE)gcc

# 获取当前电脑的 CPU 架构（调用系统命令 uname -m，通常是 x86_64 或 aarch64）
HOST_ARCH := $(shell uname -m)

# 目标架构：如果本机是 aarch64 就改名叫 arm64，否则保持原样（如 x86_64）
# ?= 的意思是“只有命令行没传 ARCH 时，才用这个默认值”
ARCH      ?= $(if $(filter aarch64,$(HOST_ARCH)),arm64,$(HOST_ARCH))

# 编译产物存放目录（例如 build/x86_64 或 build/arm64）
BUILD_DIR ?= build/$(ARCH)

# 最终生成的可执行文件路径（例如 build/x86_64/gateway）
TARGET    := $(BUILD_DIR)/gateway

# 目标开发板 R76S 的固定 SSH 地址，可在命令行覆盖，例如：make deploy-arm64 PEER=root@192.168.10.168
PEER      ?= root@192.168.10.168

# ==============================================================================
# 2. 编译选项与链接库
# ==============================================================================

# 头文件搜索目录列表（写完这里，下面会自动给每个目录加上 -I）
INC_DIRS  := src src/base src/comm src/gateway src/ota src/daemon thirdparty

# 编译参数 CFLAGS：
#   -Wall -Wextra           : 开启更多编译警告，方便提前发现 Bug
#   -g -O0                  : 带调试信息(-g)、不优化(-O0)，方便用 gdb 调试
#   -pthread                : 开启多线程编译支持
#   -MMD -MP                : 自动生成 .d 依赖文件，改了 .h 头文件后也会自动重新编译相关 .c
#   $(addprefix -I,...)     : 批量在 INC_DIRS 每个目录前面加上 -I（告诉 gcc 去哪找头文件）
CFLAGS    := -Wall -Wextra -g -O0 -pthread -MMD -MP $(addprefix -I,$(INC_DIRS))

# 如果交叉编译时指定了 SYSROOT（目标板根文件系统路径），就把它加进编译参数
ifdef SYSROOT
  CFLAGS += --sysroot=$(SYSROOT)
endif

# 可选：通过命令行临时覆盖服务端 IP 或南向串口设备路径（改参编译建议加 -B 强制重编）
#   例1（本机走无线蓝牙）：make -B DEV=/dev/rfcomm0
#   例2（R76S 连电脑上的 MQTT/OTA）：make -B arm64 SERVER_IP=192.168.10.100
ifdef SERVER_IP
  CFLAGS += -DGW_SERVER_HOST=\"$(SERVER_IP)\"
endif
ifdef DEV
  CFLAGS += -DGW_DEVICE_FILE=\"$(DEV)\"
endif

# 链接的第三方/系统库：
#   -lpaho-mqtt3c : MQTT 客户端库
#   -lcurl        : HTTP 网络请求库（如 OTA 下载）
#   -lcrypto      : OpenSSL 加密/校验库
#   -pthread      : POSIX 线程库
#   -lrt          : POSIX 实时库（消息队列 mq_open/mq_send 等需要它）
#   -lm           : 数学库
LDLIBS    := -lpaho-mqtt3c -lcurl -lcrypto -pthread -lrt -lm

# ==============================================================================
# 3. 自动收集源文件与目标文件（不用手写一堆 .c）
# ==============================================================================

# 自动在指定目录下找出所有 .c 文件，存入 LIB_SRCS
LIB_SRCS  := $(shell find src/base src/comm src/gateway src/ota src/daemon thirdparty -name "*.c" -type f)

# 批量替换：把每个 xxx.c 的路径换成 build/$(ARCH)/xxx.o（作为中间目标文件）
LIB_OBJS  := $(patsubst %.c,$(BUILD_DIR)/%.o,$(LIB_SRCS))

# 主程序入口 main.c 对应的目标文件路径
MAIN_OBJ  := $(BUILD_DIR)/src/main.o

# 把所有 .o 后缀换成 .d，用来追踪头文件依赖关系
DEPS      := $(LIB_OBJS:.o=.d) $(MAIN_OBJ:.o=.d)

# ==============================================================================
# 4. 伪目标声明
#    告诉 make 这些名字只是“命令/动作”，不是磁盘上真实要生成的文件名
# ==============================================================================
.PHONY: all arm64 clean deploy deploy-arm64 help

# 默认目标：直接敲 make 时执行的就是它（构建最终可执行文件）
all: $(TARGET)

# 链接阶段：把 main.o 和所有模块的 .o 打包成最终的 gateway 可执行文件
#   $@ = 目标文件本身（这里就是 $(TARGET)）
#   $^ = 所有依赖文件（这里就是 $(MAIN_OBJ) $(LIB_OBJS)）
#   @mkdir ... 前面的 @ 表示“执行时不把这条命令打印在屏幕上”
$(TARGET): $(MAIN_OBJ) $(LIB_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

# 编译阶段（模式规则）：所有 .c 文件都按这条规则编译成对应的 .o 文件
#   %  = 通配符，代表匹配到的同一段文件路径
#   $< = 第一个依赖文件（这里就是对应的 .c 文件）
#   -c = 只编译不链接，生成 .o 文件（实现增量编译的关键）
$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# 在 x86_64 电脑上交叉编译 ARM64（R76S 开发板）版本
# $(MAKE) 会重新调用 make，覆盖 CROSS_COMPILE/ARCH，并透传命令行可能传入的 SERVER_IP 和 DEV
arm64:
	$(MAKE) CROSS_COMPILE=aarch64-linux-gnu- ARCH=arm64 \
		$(if $(SERVER_IP),SERVER_IP=$(SERVER_IP)) \
		$(if $(DEV),DEV=$(DEV)) all

# 快捷跑测试：敲 make test_xxx 时，自动编译并运行 build/$(ARCH)/tests/test_xxx
test_%: $(BUILD_DIR)/tests/test_%
	./$<

# 测试程序的编译规则：把 tests/test_xxx.c 和所有模块 .o 链接在一起
$(BUILD_DIR)/tests/test_%: tests/test_%.c $(LIB_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $< $(LIB_OBJS) -o $@ $(LDLIBS)

# 把当前架构编译出来的 gateway 通过 scp 拷贝到目标板
deploy: $(TARGET)
	scp $(TARGET) $(PEER):/usr/local/bin/gateway

# 先交叉编译 ARM64 版本，再通过 scp 拷贝到 R76S（默认 192.168.10.168）
deploy-arm64: arm64
	scp build/arm64/gateway $(PEER):/usr/local/bin/gateway

# 删除所有编译产物
clean:
	rm -rf build build-arm64

# 敲 make help 时在终端打印使用说明
help:
	@echo "make                                 - 原生编译 build/$(ARCH)/gateway (默认 127.0.0.1 + /dev/ttyUSB0)"
	@echo "make -B DEV=/dev/rfcomm0             - 本机强制重编并切换为蓝牙虚拟串口"
	@echo "make arm64                           - 交叉编译 R76S ARM64 版 (默认 192.168.10.168 + /dev/rfcomm0)"
	@echo "make -B arm64 SERVER_IP=<电脑IP>     - 交叉编译 R76S 版并指定电脑上的 MQTT/OTA 服务端 IP"
	@echo "make deploy-arm64                    - 交叉编译并推送至 R76S ($(PEER))"
	@echo "make test_<name>                     - 编译并运行 tests/test_<name>.c"
	@echo "make clean                           - 清理所有构建产物"

# 引入之前自动生成的 .d 头文件依赖规则
# 前面的减号 "-" 表示：首次编译还没有 .d 文件时，忽略报错继续往下跑
-include $(DEPS)