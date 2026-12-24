#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <mqueue.h>
#include <unistd.h>

static struct mq_attr attr;
static mqd_t mqd;
const char *mq_name = "/test_mqueue";

static void *first_thread(void *arg)
{
    printf("first thread 开始执行\n");
    // 发送 "hello"，不含末尾 '\0'
    if (mq_send(mqd, "hello", 5, 0) == -1) {
        perror("mq_send");
    }
    printf("first thread 执行完毕\n");
    return NULL;
}

static void *second_thread(void *arg)
{
    printf("second thread 开始执行\n");
    char buf[100] = {0};
    ssize_t len = mq_receive(mqd, buf, sizeof(buf), NULL);
    if (len == -1) {
        perror("mq_receive");
        return NULL;
    }
    // 手动加字符串结束符再打印
    buf[len] = '\0';
    printf("second thread 收到消息: %s, len = %ld\n", buf, len);
    printf("second thread 执行完毕\n");
    return NULL;
}

int main(void)
{
    attr.mq_maxmsg  = 10;
    attr.mq_msgsize = 100;

    // 把 attr 传给 mq_open，让队列按你指定参数创建
    mqd = mq_open(mq_name, O_CREAT | O_RDWR, 0644, &attr);
    if (mqd == (mqd_t)-1) {
        perror("mq_open");
        exit(EXIT_FAILURE);
    }

    pthread_t threads[2];
    int ret;

    ret = pthread_create(&threads[0], NULL, first_thread, NULL);
    if (ret != 0) {
        fprintf(stderr, "创建 First 线程失败 (err=%d)\n", ret);
        return 1;
    }

    ret = pthread_create(&threads[1], NULL, second_thread, NULL);
    if (ret != 0) {
        fprintf(stderr, "创建 Second 线程失败 (err=%d)\n", ret);
        return 1;
    }

    for (int i = 0; i < 2; i++) {
        pthread_join(threads[i], NULL);
    }

    mq_close(mqd);
    mq_unlink(mq_name);
    return 0;
}
