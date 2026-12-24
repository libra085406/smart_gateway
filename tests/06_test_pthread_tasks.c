#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/time.h>
#include <pthread.h>

// 封装任务参数，比单纯传一个 int 更具扩展性
typedef struct
{
    int task_id;
    int value;
} TaskArg;

// 子线程函数：打印自身线程 ID，模拟耗时计算并返回结果
static void *worker_thread_func(void *arg)
{
    TaskArg *task = (TaskArg *)arg;
    printf("[子线程 tid=%d] 开始处理任务 #%d (输入=%d)\n",
           gettid(), task->task_id, task->value);

    // 模拟 1 秒的耗时操作（如 I/O 等待或远程调用）
    sleep(1);

    int *result = malloc(sizeof(int));
    if (result == NULL)
    {
        perror("malloc failed");
        return NULL;
    }
    *result = task->value * task->value;

    printf("[子线程 tid=%d] 完成任务 #%d (结果=%d)\n",
           gettid(), task->task_id, *result);

    return result;
}

int main(void)
{
    printf("[主线程 tid=%d] 启动，准备分发 %d 个并发任务...\n\n", gettid(), 5);

    TaskArg tasks[5] = {
        {1, 1}, {2, 2}, {3, 3}, {4, 4}, {5, 5}};
    pthread_t pts[5];

    struct timeval start_t, end_t;
    gettimeofday(&start_t, NULL);

    // 1. 批量创建子线程，实现并发执行
    for (int i = 0; i < 5; i++)
    {
        if (pthread_create(&pts[i], NULL, worker_thread_func, &tasks[i]) != 0)
        {
            perror("pthread_create failed");
            return 1;
        }
    }
    printf("[主线程 tid=%d] 任务已全部派发，等待子线程返回...\n\n", gettid());

    // 2. 等待子线程结束，直接汇总结果并释放内存
    int total_sum = 0;
    for (int i = 0; i < 5; i++)
    {
        void *ret_val = NULL;
        pthread_join(pts[i], &ret_val);

        if (ret_val != NULL)
        {
            total_sum += *(int *)ret_val;
            free(ret_val); // 释放子线程 malloc 的内存，消除内存泄漏
        }
    }

    gettimeofday(&end_t, NULL);
    double elapsed_sec = (end_t.tv_sec - start_t.tv_sec) +
                         (end_t.tv_usec - start_t.tv_usec) / 1000000.0;

    printf("\n[主线程 tid=%d] 全部执行完毕！\n", gettid());
    printf("汇总结果 sum = %d，总耗时 = %.3f 秒\n", total_sum, elapsed_sec);

    return 0;
}