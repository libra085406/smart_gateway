#define _GNU_SOURCE
#include "subproc.h"
#include "config.h"
#include "log/log.h"
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef GW_ENABLE_REBOOT
#define GW_ENABLE_REBOOT 0
#endif

static void get_self_exe_path(char *buf, size_t size)
{
    ssize_t len = readlink("/proc/self/exe", buf, size - 1);
    if (len > 0)
    {
        buf[len] = '\0';
        return;
    }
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

    if (sp->pid > 0)
    {
        int status = 0;
        pid_t ret = waitpid(sp->pid, &status, WNOHANG);
        if (ret == 0)
        {
            return 0; // 子进程仍在正常运行
        }

        // 子进程已退出，判断是否属于异常退出
        if (ret == sp->pid)
        {
            int normal_ok = WIFEXITED(status) && (WEXITSTATUS(status) == 0);
            if (!normal_ok)
            {
                sp->fail_count++;
                log_warn("子进程(%s) 异常退出，累计失败 %d 次", sp->cmd_arg, sp->fail_count);

                if (sp->fail_count > SUBPROC_MAX_FAIL_COUNT)
                {
                    log_error("子进程(%s) 异常退出超过上限(%d)", sp->cmd_arg, SUBPROC_MAX_FAIL_COUNT);
#if GW_ENABLE_REBOOT
                    sync();
                    reboot(RB_AUTOBOOT);
#else
                    sp->fail_count = 0; // 调试模式不重启整机，重置计数后继续尝试拉起
#endif
                }
            }
        }
        sp->pid = -1;
    }

    pid_t pid = fork();
    if (pid < 0)
    {
        log_error("fork 子进程(%s) 失败", sp->cmd_arg);
        return -1;
    }

    if (pid == 0)
    {
        char exe_path[PATH_MAX];
        get_self_exe_path(exe_path, sizeof(exe_path));
        char *argv[] = {exe_path, (char *)sp->cmd_arg, NULL};
        execv(exe_path, argv); // 保留当前环境变量拉起自身
        _exit(EXIT_FAILURE);
    }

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
        kill(sp->pid, SIGTERM);
        waitpid(sp->pid, NULL, 0);
        sp->pid = -1;
    }
    free(sp);
}