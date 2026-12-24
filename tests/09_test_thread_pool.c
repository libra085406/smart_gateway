#define _GNU_SOURCE // gettid() 在 Linux 下需要这个宏（在 unistd.h 拓展定义里）
#include "../src/base/thread_pool.h"
#include "../thirdparty/log/log.h"
#include <stdio.h>  // sprintf()
#include <stdlib.h> // malloc(), free()
#include <unistd.h>

static int task_func(void *arg)
{
    char *task_name = (char *)arg;

    log_debug("工作线程(tid=%d) 开始执行，参数：%s", gettid(), task_name);
    usleep(100 * 1000); // 模拟 100ms 耗时任务，便于在日志里观察多线程并发效果
    log_debug("工作线程(tid=%d) 执行完成，参数：%s", gettid(), task_name);

    // 内存所有权已转移给工作线程，用完必须在此释放
    free(task_name);
    return 0;
}

int main(void)
{
    // 1. 初始化 5 个工作线程的线程池
    if (thread_pool_init(5) != 0)
    {
        log_error("线程池初始化失败");
        return -1;
    }

    // 2. 提交 10 个异步任务
    for (int i = 0; i < 10; i++)
    {
        char *name = (char *)malloc(32);
        if (!name)
        {
            log_error("malloc 失败 (i=%d)", i);
            continue;
        }
        // 把 "task-00" ~ "task-09" 写进 name 这块内存里
        sprintf(name, "task-%02d", i);

        if (thread_pool_add_task(task_func, name) != 0)
        {
            log_error("提交任务失败：%s", name);
            free(name); // 提交失败时所有权未转移，需由主线程兜底释放
        }
    }

    // 3. 优雅销毁：毒丸与普通任务同优先级(1)，FIFO 会保证 10 个任务全部跑完后才退出
    log_debug("所有任务已提交，等待线程池优雅退出...");
    thread_pool_destroy();
    log_debug("线程池已安全销毁");

    return 0;
}