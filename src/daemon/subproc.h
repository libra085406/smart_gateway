#ifndef __SUBPROC_H
#define __SUBPROC_H

#include <sys/types.h>

// 子进程累计异常退出次数上限（超过后在正式模式下触发整机重启；当前不会在正常退出后清零）
#define SUBPROC_MAX_FAIL_COUNT 10

/**
 * @brief 被守护子进程控制块
 */
typedef struct
{
    pid_t pid;           // 子进程 PID（<=0 表示当前未运行）
    const char *cmd_arg; // 拉起自身时传入的子命令参数（如 "app"、"ota"）
    int fail_count;      // 非正常退出累计次数
} SubProc_t;

/**
 * @brief 创建并初始化一个子进程管理对象
 * @param cmd_arg 子命令参数字符串（如 "app" 或 "ota"）
 * @return 成功返回对象指针，失败返回 NULL
 */
SubProc_t *subproc_init(const char *cmd_arg);

/**
 * @brief 非阻塞巡检子进程状态；若未启动或已退出则回收并重新拉起
 * @param sp 子进程管理对象
 * @return 成功返回 0，失败返回 -1
 */
int subproc_check_and_start(SubProc_t *sp);

/**
 * @brief 向子进程发送 SIGTERM 通知其优雅退出，阻塞回收其 PCB 并释放管理对象
 * @param sp 子进程管理对象（允许为 NULL）
 */
void subproc_stop(SubProc_t *sp);

#endif