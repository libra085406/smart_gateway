#ifndef __THREAD_POOL_H
#define __THREAD_POOL_H

/**
 * @brief 线程池任务结构体（通过 POSIX 消息队列在生产者和工作线程间传递）
 */
typedef struct
{
    int (*task_func)(void *arg); // 任务回调函数指针；为 NULL 时作为“毒丸”退出信号
    void *arg;                   // 传递给回调函数的参数指针
} PoolTask_t;

/**
 * @brief 初始化线程池并创建底层 POSIX 消息队列及工作线程
 * @param worker_num 工作线程数量（必须大于 0）
 * @return 成功返回 0，失败返回 -1
 */
int thread_pool_init(int worker_num);

/**
 * @brief 优雅销毁线程池（发送毒丸任务通知各线程退出，回收线程并清理消息队列）
 */
void thread_pool_destroy(void);

/**
 * @brief 向线程池提交一个异步任务
 * @param task_func 任务执行函数（不可为 NULL）
 * @param arg       传递给任务函数的参数
 * @return 成功返回 0，失败返回 -1
 */
int thread_pool_add_task(int (*task_func)(void *arg), void *arg);

#endif