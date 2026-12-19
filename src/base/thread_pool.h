#ifndef __THREAD_POOL_H
#define __THREAD_POOL_H

typedef struct
{
    int (*task_func)(void *arg); // 任务回调（为 NULL 时表示退出信号）
    void *arg;                   // 回调参数
} PoolTask_t;

int thread_pool_init(int worker_num);
void thread_pool_destroy(void);
int thread_pool_add_task(int (*task_func)(void *arg), void *arg);

#endif