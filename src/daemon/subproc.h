#ifndef __SUBPROC_H
#define __SUBPROC_H

#include <sys/types.h>

#define SUBPROC_MAX_FAIL_COUNT 10

typedef struct
{
    pid_t pid;            // 子进程 PID（<=0 表示未运行）
    const char *cmd_arg;  // 传给自身的子命令（如 "app"、"ota"）
    int fail_count;       // 异常退出累计次数
} SubProc_t;

SubProc_t *subproc_init(const char *cmd_arg);
int subproc_check_and_start(SubProc_t *sp);
void subproc_stop(SubProc_t *sp);

#endif