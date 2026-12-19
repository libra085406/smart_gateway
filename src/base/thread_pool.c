#include "thread_pool.h"
#include "log/log.h"
#include <fcntl.h>
#include <mqueue.h>
#include <pthread.h>
#include <stdlib.h>

static int thread_num = 0;
static pthread_t *thread_pool = NULL;
static mqd_t mq_fd = (mqd_t)-1;
static const char *mq_name = "/smart_gw_pool_mq";

static void *worker_routine(void *arg)
{
    (void)arg;
    PoolTask_t task;

    while (1)
    {
        ssize_t len = mq_receive(mq_fd, (char *)&task, sizeof(PoolTask_t), NULL);
        if (len == (ssize_t)sizeof(PoolTask_t))
        {
            if (task.task_func == NULL)
            {
                break; // 收到毒丸任务，安全退出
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

    mq_unlink(mq_name); // 清理上次异常退出可能残留的旧队列

    struct mq_attr attr = {0};
    attr.mq_maxmsg = 10;
    attr.mq_msgsize = sizeof(PoolTask_t);

    mq_fd = mq_open(mq_name, O_CREAT | O_RDWR, 0644, &attr);
    if (mq_fd == (mqd_t)-1)
    {
        log_error("mq_open 失败");
        return -1;
    }

    thread_pool = (pthread_t *)malloc(sizeof(pthread_t) * (size_t)worker_num);
    if (!thread_pool)
    {
        log_error("malloc thread_pool 失败");
        mq_close(mq_fd);
        mq_unlink(mq_name);
        mq_fd = (mqd_t)-1;
        return -1;
    }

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

    PoolTask_t quit_task = {.task_func = NULL, .arg = NULL};
    for (int i = 0; i < thread_num; i++)
    {
        mq_send(mq_fd, (const char *)&quit_task, sizeof(PoolTask_t), 1);
    }

    for (int i = 0; i < thread_num; i++)
    {
        pthread_join(thread_pool[i], NULL);
    }

    free(thread_pool);
    thread_pool = NULL;
    thread_num = 0;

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
    return mq_send(mq_fd, (const char *)&task, sizeof(PoolTask_t), 1);
}