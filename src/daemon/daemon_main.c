#define _GNU_SOURCE // 暴露 daemon() 等非 POSIX 标准扩展函数
#include "daemon_main.h"
#include "subproc.h"
#include "../config.h"
#include "../../thirdparty/log/log.h"
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

// 默认编译兜底宏（正式配置在 ../config.h 中定义）
#ifndef GW_LOG_FILE
#define GW_LOG_FILE "/tmp/gateway.log"
#endif

#define SUBPROC_COUNT 2 // 守护的子进程数量：app 与 ota

static SubProc_t *sub_procs[SUBPROC_COUNT] = {NULL};
static const char *sub_args[SUBPROC_COUNT] = {"app", "ota"};
static volatile sig_atomic_t is_running = 1; // 信号安全运行标志位

static void on_stop_signal(int sig)
{
    (void)sig;
    is_running = 0;
}

/**
 * @brief 将标准输入重定向至 /dev/null，将标准输出和标准错误统一重定向到日志文件
 * @note  使用 dup2 原子替换 0/1/2 号文件描述符，比原版“先 close 再赌 open 分配最小 fd”更安全；
 *        此后 fork 出的 app 和 ota 子进程会自动继承这套重定向后的日志描述符
 */
static void redirect_stdio_to_log(void)
{
    int null_fd = open("/dev/null", O_RDWR);
    if (null_fd >= 0)
    {
        dup2(null_fd, STDIN_FILENO);
        if (null_fd > STDERR_FILENO)
        {
            close(null_fd); // 释放多余的临时描述符，防止 fd 泄漏
        }
    }

    int log_fd = open(GW_LOG_FILE, O_CREAT | O_WRONLY | O_APPEND, 0644);
    if (log_fd >= 0)
    {
        dup2(log_fd, STDOUT_FILENO);
        dup2(log_fd, STDERR_FILENO);
        if (log_fd > STDERR_FILENO)
        {
            close(log_fd);
        }
    }
}

int daemon_main_run(void)
{
    // 1. 进程后台化并脱离当前终端会话
    //    nochdir=0: 切换工作目录至 "/"，避免占用挂载点导致无法卸载
    //    noclose=1: 暂不关闭 0/1/2，紧接着由 redirect_stdio_to_log 接管重定向
    if (daemon(0, 1) != 0)
    {
        log_error("daemon() 后台化失败");
        return -1;
    }

    // 2. 接管标准输入输出到日志文件，并注册退出信号
    redirect_stdio_to_log();
    signal(SIGTERM, on_stop_signal);
    signal(SIGINT, on_stop_signal);

    // 3. 初始化待守护的子进程控制块（app、ota）
    for (int i = 0; i < SUBPROC_COUNT; i++)
    {
        sub_procs[i] = subproc_init(sub_args[i]);
    }

    log_info("SmartGateway 守护进程已启动 (log=%s)", GW_LOG_FILE);

    // 4. 看门狗主循环：每 3 秒巡检一次，挂了就自动拉起
    while (is_running)
    {
        for (int i = 0; i < SUBPROC_COUNT; i++)
        {
            subproc_check_and_start(sub_procs[i]);
        }
        sleep(3);
    }

    // 5. 收到退出信号后，依次通知并等待所有子进程安全退出
    log_info("守护进程收到退出信号，正在停止所有子进程...");
    for (int i = 0; i < SUBPROC_COUNT; i++)
    {
        subproc_stop(sub_procs[i]);
        sub_procs[i] = NULL;
    }

    return 0;
}