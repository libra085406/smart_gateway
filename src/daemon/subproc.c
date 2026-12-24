#define _GNU_SOURCE // 暴露 GNU/Linux 扩展接口
#include "subproc.h"
#include "../config.h"
#include "../../thirdparty/log/log.h"
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <unistd.h>

// 默认编译兜底宏（正式配置在 ../config.h 中定义）
#ifndef GW_ENABLE_REBOOT
#define GW_ENABLE_REBOOT 0
#endif

/**
 * @brief 动态获取当前可执行文件的绝对路径
 * @note  通过读取内核伪文件 /proc/self/exe 符号链接，避免像原版一样写死路径，
 *        无论程序放在 build/arm64/gateway 还是 /usr/local/bin/gateway 都能准确自拉起
 */
static void get_self_exe_path(char *buf, size_t size)
{
    // readlink 不会自动追加 '\0'，需预留 1 字节手动补齐
    ssize_t len = readlink("/proc/self/exe", buf, size - 1);
    if (len > 0)
    {
        buf[len] = '\0';
        return;
    }
    // 读取失败时的兜底路径
    snprintf(buf, size, "/usr/local/bin/gateway");
}

SubProc_t *subproc_init(const char *cmd_arg)
{
    if (!cmd_arg)
    {
        return NULL;
    }

    SubProc_t *sp = (SubProc_t *)calloc(1, sizeof(SubProc_t));
    if (!sp)
    {
        return NULL;
    }

    sp->cmd_arg = cmd_arg;
    sp->pid = -1;
    sp->fail_count = 0;
    return sp;
}

int subproc_check_and_start(SubProc_t *sp)
{
    if (!sp)
    {
        return -1;
    }

    // 1. 若子进程此前已启动，使用 WNOHANG 非阻塞巡检其存活状态并回收僵尸进程
    if (sp->pid > 0)
    {
        int status = 0;
        pid_t ret = waitpid(sp->pid, &status, WNOHANG);
        if (ret == 0)
        {
            return 0; // 返回 0 表示子进程仍在正常运行，无需干预
        }

        // 子进程已终止，解析退出状态判断是否为异常崩溃
        if (ret == sp->pid)
        {
            // 仅当正常 return/exit 且退出码为 0 时视为正常退出（排除被信号杀死等异常）
            int normal_ok = WIFEXITED(status) && (WEXITSTATUS(status) == 0);
            if (!normal_ok)
            {
                sp->fail_count++;
                log_warn("子进程(%s) 异常退出，累计失败 %d 次", sp->cmd_arg, sp->fail_count);

                if (sp->fail_count > SUBPROC_MAX_FAIL_COUNT)
                {
                    log_error("子进程(%s) 异常退出超过上限(%d)", sp->cmd_arg, SUBPROC_MAX_FAIL_COUNT);
#if GW_ENABLE_REBOOT
                    sync(); // 重启前刷盘，防文件系统损坏
                    reboot(RB_AUTOBOOT);
#else
                    sp->fail_count = 0; // 调试模式不重启整机，重置计数后继续尝试拉起
#endif
                }
            }
        }
        sp->pid = -1;
    }

    // 2. 拉起新子进程（经典 fork + exec 组合）
    pid_t pid = fork();
    if (pid < 0)
    {
        log_error("fork 子进程(%s) 失败", sp->cmd_arg);
        return -1;
    }

    if (pid == 0)
    {
        // 子进程分支：替换为自身二进制，传入 "app" 或 "ota" 子命令
        char exe_path[PATH_MAX];
        get_self_exe_path(exe_path, sizeof(exe_path));
        char *argv[] = {exe_path, (char *)sp->cmd_arg, NULL};
        execv(exe_path, argv); // 使用 execv 继承当前环境变量（如动态库路径等）
        // execv 失败后必须用 _exit 立即退出，防止刷新父进程继承来的标准 I/O 缓冲区
        _exit(EXIT_FAILURE);
    }

    // 父进程分支：记录新子进程 PID
    sp->pid = pid;
    log_info("已拉起子进程(%s), pid=%d", sp->cmd_arg, sp->pid);
    return 0;
}

void subproc_stop(SubProc_t *sp)
{
    if (!sp)
    {
        return;
    }

    if (sp->pid > 0)
    {
        // 发送 SIGTERM 触发子进程的信号回调进行优雅资源清理，再阻塞 waitpid 回收 PCB
        kill(sp->pid, SIGTERM);
        waitpid(sp->pid, NULL, 0);
        sp->pid = -1;
    }
    free(sp);
}