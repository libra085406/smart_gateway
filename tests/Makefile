log := ../thirdparty/log/log.h ../thirdparty/log/log.c
cJSON := ../thirdparty/cJSON/cJSON.h ../thirdparty/cJSON/cJSON.c
utils := ../src/base/utils.h ../src/base/utils.c
msg_codec := ../src/comm/msg_codec.h ../src/comm/msg_codec.c
mqtt_client := ../src/comm/mqtt_client.h ../src/comm/mqtt_client.c
thread_pool := ../src/base/thread_pool.h ../src/base/thread_pool.c
double_buf := ../src/base/double_buf.h ../src/base/double_buf.c
serial_port := ../src/comm/serial_port.h ../src/comm/serial_port.c
ble_mesh := ../src/comm/ble_mesh.h ../src/comm/ble_mesh.c
device_bridge := ../src/gateway/device_bridge.h ../src/gateway/device_bridge.c
gateway_app := ../src/gateway/gateway_app.h ../src/gateway/gateway_app.c
http_client := ../src/ota/http_client.h ../src/ota/http_client.c
ota_manager := ../src/ota/ota_manager.h ../src/ota/ota_manager.c
subproc := ../src/daemon/subproc.h ../src/daemon/subproc.c
daemon_main := ../src/daemon/daemon_main.h ../src/daemon/daemon_main.c

# 全量模块汇总
ALL_MODS := $(gateway_app) $(device_bridge) $(ble_mesh) $(serial_port) \
            $(double_buf) $(thread_pool) $(mqtt_client) $(msg_codec) \
            $(utils) $(cJSON) $(log) \
            $(http_client) $(ota_manager) $(subproc) $(daemon_main)

# [16 - 全模块守护联调] 对应教程 gateway_test：后台拉起 app + ota，不立刻 rm 防 /proc/self/exe 失效
daemon_test: 16_test_daemon.c $(ALL_MODS)
	- gcc $(filter %.c,$^) -DGW_DEVICE_FILE=\"$(DEV)\" -o $@ -lpaho-mqtt3c -lcurl -lcrypto
	- ./$@ daemon

# 仅向 daemon 父进程发 SIGTERM 验证父子联动优雅退出，再清理临时可执行文件
daemon_test_stop:
	- pkill -TERM -f 'daemon_test daemon'
	- sleep 1
	- rm -f ./daemon_test

ota_manager: 15_test_ota_manager.c $(log) $(cJSON) $(http_client) $(ota_manager)
	gcc $(filter %.c, $^) -o $@ -lcurl -lcrypto
	-./$@
	-rm -f ./$@

http_client: 14_test_http_client.c $(log) $(http_client)
	- gcc $^ -o $@ -l curl
	- ./$@
	- rm ./$@

# 真实蓝牙设备路径（作用于 12_ble_mesh 和 13_gateway_app）：
#   - 默认连真实 JDY-31：/dev/rfcomm0（电脑开机后 sudo rfcomm bind + chmod 666 一次即可）
#   - 无硬件临时模拟：命令行传参覆盖，例如 make gateway_app DEV=./gateway_serial
DEV ?= /dev/rfcomm0

# [13 - 上蓝牙] 完整网关主流程测试（通过 -D 在编译期覆盖 GW_DEVICE_FILE）
gateway_app: 13_test_gateway_app.c \
               $(gateway_app) $(device_bridge) $(ble_mesh) $(serial_port) \
               $(double_buf) $(thread_pool) $(mqtt_client) $(msg_codec) \
               $(utils) $(cJSON) $(log)
	- gcc $(filter %.c,$^) -DGW_DEVICE_FILE=\"$(DEV)\" -o $@ -l paho-mqtt3c
	- ./$@
	- rm ./$@

# [12 - 上蓝牙] 蓝牙协议钩子与串口联调（通过运行时参数 argv[1] 传入设备路径）
ble_mesh: 12_test_ble_mesh.c \
               $(device_bridge) $(ble_mesh) $(serial_port) \
               $(double_buf) $(thread_pool) $(mqtt_client) $(msg_codec) \
               $(utils) $(cJSON) $(log)
	- gcc $(filter %.c,$^) -o $@ -l paho-mqtt3c
	- ./$@ $(DEV)
	- rm ./$@

# [11 - 纯文件模拟] 仅测桥接层框架，不走蓝牙（代码内部固定打开本地模拟文件）
device_bridge: 11_test_device_bridge.c \
               $(device_bridge) $(ble_mesh) $(serial_port) \
               $(double_buf) $(thread_pool) $(mqtt_client) $(msg_codec) \
               $(utils) $(cJSON) $(log)
	- gcc $(filter %.c,$^) -o $@ -l paho-mqtt3c
	- ./$@
	- rm ./$@

double_buf: 10_test_double_buf.c $(log) $(double_buf)
	- gcc $^ -o $@
	- ./$@
	- rm ./$@

thread_pool: 09_test_thread_pool.c $(log) $(thread_pool)
	- gcc $^ -o $@
	- ./$@
	- rm ./$@

mqueue: 08_test_mqueue.c 
	- gcc $^ -o $@
	- ./$@
	- rm ./$@

mutex_lock: 07_test_mutex_lock.c
	- gcc $^ -o $@
	- ./$@
	- rm ./$@

pthread_task: 06_test_pthread_tasks.c 
	- gcc $^ -o $@
	- ./$@
	- rm ./$@

mqtt_client: 05_test_mqtt_client.c $(log) $(mqtt_client)
	- gcc $^ -o $@ -l paho-mqtt3c
	- ./$@
	- rm ./$@

msg_codec: 04_test_msg_codec.c $(log) $(utils) $(cJSON) $(msg_codec)
	- gcc $^ -o $@
	- ./$@
	- rm ./$@

test_utils: 03_test_utils.c $(log) $(utils)
	- gcc $^ -o $@
	- ./$@
	- rm ./$@

tset_cJSON: 02_test_cJSON.c $(cJSON) $(log)
	- gcc $^ -o $@
	- ./$@
	- rm ./$@

test_log: 01_test_log.c $(log)
	- gcc $^ -o $@
	- ./$@
	- rm ./$@