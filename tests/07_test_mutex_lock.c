#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>

#define THREAD_COUNT 10  // 线程数量
#define ITERATIONS 10000 // 每个线程累加次数

// 把共享数据和保护它的互斥锁封装在一起（工程里的常用写法）
typedef struct
{
    int counter;
    pthread_mutex_t mutex;
} SharedData;

static void *add_thread(void *arg)
{
    SharedData *data = (SharedData *)arg;

    for (int i = 0; i < ITERATIONS; i++)
    {
        // 进入临界区前加锁（其他线程会在这里等待）
        pthread_mutex_lock(&data->mutex);
        data->counter++;
        // 操作完立刻解锁（锁的粒度越小越好）
        pthread_mutex_unlock(&data->mutex);
    }

    return NULL;
}

int main(void)
{
    SharedData data = {
        .counter = 0,
        .mutex = PTHREAD_MUTEX_INITIALIZER};

    pthread_t threads[THREAD_COUNT];

    // 1. 创建线程
    for (int i = 0; i < THREAD_COUNT; i++)
    {
        int ret = pthread_create(&threads[i], NULL, add_thread, &data);
        if (ret != 0)
        {
            fprintf(stderr, "创建线程 %d 失败 (err=%d)\n", i, ret);
            pthread_mutex_destroy(&data.mutex);
            return 1;
        }
    }

    // 2. 等待所有线程执行完毕
    for (int i = 0; i < THREAD_COUNT; i++)
    {
        pthread_join(threads[i], NULL);
    }

    // 3. 对比预期值与实际值
    int expected = THREAD_COUNT * ITERATIONS;
    printf("预期结果：%d\n", expected);
    printf("实际结果：%d\n", data.counter);

    // 4. 销毁互斥锁
    pthread_mutex_destroy(&data.mutex);

    return 0;
}