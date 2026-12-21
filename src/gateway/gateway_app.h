#ifndef __GATEWAY_APP_H
#define __GATEWAY_APP_H

/**
 * @brief 网关主业务进程入口（供 main.c 的 app 参数或 daemon 拉起的子进程调用）
 * @return 正常退出返回 0，初始化失败返回 -1
 */
int gateway_app_run(void);

#endif