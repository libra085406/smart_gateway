#ifndef __DAEMON_MAIN_H
#define __DAEMON_MAIN_H

/**
 * @brief 守护进程主入口（后台化 -> 重定向日志 -> 循环守护 app/ota 子进程）
 * @return 正常退出返回 0，后台化失败返回 -1
 */
int daemon_main_run(void);

#endif