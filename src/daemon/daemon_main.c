#define _GNU_SOURCE
#include "daemon_main.h"
#include "config.h"
#include "log/log.h"
#include "subproc.h"
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

#ifndef GW_LOG_FILE
#define GW_LOG_FILE "/tmp/gateway.log"
#endif

#define SUBPROC_COUNT 2

static SubProc_t *sub_procs[SUBPROC_COUNT] = {NULL};
static const char *sub_args[SUBPROC_COUNT] = {"app", "ota"};
static volatile sig_atomic_t is_running = 1;

static void on_stop_signal(int sig)
{
    (void)sig;
    is_running = 0;
}

static void redirect_stdio_to_log(void)
{
    int null_fd = open("/dev/null", O_RDWR);
    if (null_fd >= 0)
    {
        dup2(null_fd, STDIN_FILENO);
        if (null_fd > STDERR_FILENO)
        {
            close(null_fd);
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
    if (daemon(0, 1) != 0)
    {
        log_error("daemon() 后台化失败");
        return -1;
    }

    redirect_stdio_to_log();
    signal(SIGTERM, on_stop_signal);
    signal(SIGINT, on_stop_signal);

    for (int i = 0; i < SUBPROC_COUNT; i++)
    {
        sub_procs[i] = subproc_init(sub_args[i]);
    }

    log_info("SmartGateway 守护进程已启动 (log=%s)", GW_LOG_FILE);

    while (is_running)
    {
        for (int i = 0; i < SUBPROC_COUNT; i++)
        {
            subproc_check_and_start(sub_procs[i]);
        }
        sleep(3);
    }

    log_info("守护进程收到退出信号，正在停止所有子进程...");
    for (int i = 0; i < SUBPROC_COUNT; i++)
    {
        subproc_stop(sub_procs[i]);
        sub_procs[i] = NULL;
    }

    return 0;
}