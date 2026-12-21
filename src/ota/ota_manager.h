#ifndef __OTA_MANAGER_H
#define __OTA_MANAGER_H

/**
 * @brief 执行一次完整的远程版本检查、下载与 SHA1 校验
 * @return 0 正常（无需更新或更新包校验通过），-1 失败
 */
int ota_manager_check_once(void);

/**
 * @brief 定时巡检循环（供 daemon 拉起的 ota 子进程常驻运行）
 * @return 0 正常退出
 */
int ota_manager_run_loop(void);

/**
 * @brief 打印当前固件版本号
 */
void ota_manager_print_version(void);

#endif