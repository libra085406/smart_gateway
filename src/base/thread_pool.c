#include "thread_pool.h"
#include "../../thirdparty/log/log.h"
#include <fcntl.h>
#include <mqueue.h>
#include <pthread.h>
#include <stdlib.h>

static int thread_num = 0;                         // 当前工作线程数量
static pthread_t *thread_pool = NULL;              // 工作线程 ID 数组
static mqd_t mq_fd = (mqd_t)-1;                    // POSIX 消息队列描述符
static const char *mq_name = "/smart_gw_pool_mq";  // POSIX 消息队列名称（必须以 '/' 开头）

/**
 * @brief 工作线程入口函数：循环从消息队列阻塞取任务并执行
 */
static void *worker_routine(void *arg)
{
    (void)arg; // 显式消除未使用参数警告
    PoolTask_t task;

    while (1)
    {
        // 队列为空时自动阻塞休眠，不占用 CPU
        ssize_t len = mq_receive(mq_fd, (char *)&task, sizeof(PoolTask_t), NULL);
        if (len == (ssize_t)sizeof(PoolTask_t))
        {
            if (task.task_func == NULL)
            {
                break; // 收到毒丸任务（Poison Pill），跳出循环安全退出，避免 pthread_cancel 导致资源泄漏或死锁
            }
            task.task_func(task.arg);
        }
    }
    return NULL;
}

int thread_pool_init(int worker_num)
{
    if (worker_num <= 0)
    {
        return -1;
    }

    // 清理上次程序异常崩溃可能残留在 /dev/mqueue 下的旧队列，确保新属性生效
    mq_unlink(mq_name);

    // 配置消息队列属性：最多缓存 10 个任务，每条消息大小为 PoolTask_t
    struct mq_attr attr = {0};
    attr.mq_maxmsg = 10;
    attr.mq_msgsize = sizeof(PoolTask_t);

    mq_fd = mq_open(mq_name, O_CREAT | O_RDWR, 0644, &attr);
    if (mq_fd == (mqd_t)-1)
    {
        log_error("mq_open 失败");
        return -1;
    }

    // 为工作线程 ID 数组分配内存
    thread_pool = (pthread_t *)malloc(sizeof(pthread_t) * (size_t)worker_num);
    if (!thread_pool)
    {
        log_error("malloc thread_pool 失败");
        mq_close(mq_fd);
        mq_unlink(mq_name);
        mq_fd = (mqd_t)-1;
        return -1;
    }

    // 启动指定数量的工作线程
    thread_num = worker_num;
    for (int i = 0; i < thread_num; i++)
    {
        pthread_create(&thread_pool[i], NULL, worker_routine, NULL);
    }

    log_debug("thread_pool_init 成功 (workers=%d)", thread_num);
    return 0;
}

void thread_pool_destroy(void)
{
    if (!thread_pool || mq_fd == (mqd_t)-1)
    {
        return;
    }

    // 向消息队列发送与线程数相等的“毒丸任务”，保证每个阻塞中的工作线程都能收到并退出
    PoolTask_t quit_task = {.task_func = NULL, .arg = NULL};
    for (int i = 0; i < thread_num; i++)
    {
        mq_send(mq_fd, (const char *)&quit_task, sizeof(PoolTask_t), 1);
    }

    // 阻塞等待所有工作线程执行完毕并回收线程资源
    for (int i = 0; i < thread_num; i++)
    {
        pthread_join(thread_pool[i], NULL);
    }

    // 释放线程数组并重置状态
    free(thread_pool);
    thread_pool = NULL;
    thread_num = 0;

    // 关闭描述符并从系统中删除消息队列对象
    mq_close(mq_fd);
    mq_unlink(mq_name);
    mq_fd = (mqd_t)-1;
}

int thread_pool_add_task(int (*task_func)(void *arg), void *arg)
{
    if (!task_func || mq_fd == (mqd_t)-1)
    {
        return -1;
    }

    PoolTask_t task = {
        .task_func = task_func,
        .arg = arg,
    };
    // 将任务结构体直接拷贝入 POSIX 消息队列（优先级设为 1）
    return mq_send(mq_fd, (const char *)&task, sizeof(PoolTask_t), 1);
}