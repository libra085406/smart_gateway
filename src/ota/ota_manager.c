#define _POSIX_C_SOURCE 200809L
#include "ota_manager.h"
#include "cJSON/cJSON.h"
#include "config.h"
#include "http_client.h"
#include "log/log.h"
#include <openssl/evp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/reboot.h>
#include <unistd.h>

#ifndef GW_OTA_LOCAL_PATH
#define GW_OTA_LOCAL_PATH "/tmp/gateway.update"
#endif

#ifndef GW_ENABLE_REBOOT
#define GW_ENABLE_REBOOT 0
#endif

#define OTA_CHECK_INTERVAL_SEC (24 * 60 * 60)

static volatile sig_atomic_t is_running = 1;

static void on_stop_signal(int sig)
{
    (void)sig;
    is_running = 0;
}

static char *calc_file_sha1(const char *filepath)
{
    FILE *fp = fopen(filepath, "rb");
    if (!fp)
    {
        log_error("打开待校验文件失败: %s", filepath);
        return NULL;
    }

    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    if (!ctx)
    {
        fclose(fp);
        return NULL;
    }

    if (EVP_DigestInit_ex(ctx, EVP_sha1(), NULL) != 1)
    {
        EVP_MD_CTX_free(ctx);
        fclose(fp);
        return NULL;
    }

    unsigned char buf[32768];
    size_t n = 0;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0)
    {
        if (EVP_DigestUpdate(ctx, buf, n) != 1)
        {
            EVP_MD_CTX_free(ctx);
            fclose(fp);
            return NULL;
        }
    }

    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digest_len = 0;
    if (EVP_DigestFinal_ex(ctx, digest, &digest_len) != 1)
    {
        EVP_MD_CTX_free(ctx);
        fclose(fp);
        return NULL;
    }

    EVP_MD_CTX_free(ctx);
    fclose(fp);

    char *hex = (char *)malloc(digest_len * 2 + 1);
    if (!hex)
    {
        return NULL;
    }
    for (unsigned int i = 0; i < digest_len; i++)
    {
        sprintf(hex + i * 2, "%02x", digest[i]);
    }
    hex[digest_len * 2] = '\0';
    return hex;
}

static int is_remote_newer(int r_major, int r_minor, int r_patch)
{
    if (r_major != GW_VERSION_MAJOR) return r_major > GW_VERSION_MAJOR;
    if (r_minor != GW_VERSION_MINOR) return r_minor > GW_VERSION_MINOR;
    return r_patch > GW_VERSION_PATCH;
}

int ota_manager_check_once(void)
{
    char *json = http_client_get_json(GW_OTA_URL_FILEINFO);
    if (!json)
    {
        log_error("获取远程版本信息失败");
        return -1;
    }

    cJSON *root = cJSON_Parse(json);
    free(json);
    if (!root)
    {
        log_error("解析 fileinfo.json 失败");
        return -1;
    }

    cJSON *j_major = cJSON_GetObjectItem(root, "major");
    cJSON *j_minor = cJSON_GetObjectItem(root, "minor");
    cJSON *j_patch = cJSON_GetObjectItem(root, "patch");
    cJSON *j_sha1 = cJSON_GetObjectItem(root, "sha1");

    if (!cJSON_IsNumber(j_major) || !cJSON_IsNumber(j_minor) ||
        !cJSON_IsNumber(j_patch) || !cJSON_IsString(j_sha1))
    {
        log_error("fileinfo.json 缺少字段或格式错误 (需要 major/minor/patch/sha1)");
        cJSON_Delete(root);
        return -1;
    }

    int major = j_major->valueint;
    int minor = j_minor->valueint;
    int patch = j_patch->valueint;
    const char *remote_sha = j_sha1->valuestring; // 归 root 所有，严禁单独 free

    log_info("版本比对 -> 本地: %d.%d.%d | 线上: %d.%d.%d",
             GW_VERSION_MAJOR, GW_VERSION_MINOR, GW_VERSION_PATCH, major, minor, patch);

    if (!is_remote_newer(major, minor, patch))
    {
        log_info("当前已是最新版本，无需升级");
        cJSON_Delete(root);
        return 0;
    }

    log_info("发现新版本，开始下载固件到 %s ...", GW_OTA_LOCAL_PATH);
    if (http_client_download(GW_OTA_URL_DOWNLOAD, GW_OTA_LOCAL_PATH) != 0)
    {
        log_error("固件下载失败");
        cJSON_Delete(root);
        return -1;
    }

    char *local_sha = calc_file_sha1(GW_OTA_LOCAL_PATH);
    if (!local_sha)
    {
        unlink(GW_OTA_LOCAL_PATH);
        cJSON_Delete(root);
        return -1;
    }

    if (strcasecmp(remote_sha, local_sha) != 0)
    {
        log_error("SHA1 校验失败！已自动删除损坏固件 (远程=%s, 本地=%s)", remote_sha, local_sha);
        unlink(GW_OTA_LOCAL_PATH);
        free(local_sha);
        cJSON_Delete(root);
        return -1;
    }

    log_info("固件 SHA1 校验通过: %s", local_sha);
    free(local_sha);
    cJSON_Delete(root);

#if GW_ENABLE_REBOOT
    log_info("准备重启系统以应用新固件...");
    sync();
    reboot(RB_AUTOBOOT);
#else
    log_info("调试模式已关闭自动重启，新固件已就绪: %s", GW_OTA_LOCAL_PATH);
#endif
    return 0;
}

int ota_manager_run_loop(void)
{
    struct sigaction sa = {0};
    sa.sa_handler = on_stop_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    log_info("OTA 定时巡检服务已启动");
    while (is_running)
    {
        ota_manager_check_once();
        if (!is_running)
        {
            break;
        }
        log_info("等待 24 小时后再次检查更新...");
        sleep(OTA_CHECK_INTERVAL_SEC);
    }

    log_info("OTA 定时巡检服务已退出");
    return 0;
}

void ota_manager_print_version(void)
{
    printf("SmartGateway 版本: %d.%d.%d\n",
           GW_VERSION_MAJOR, GW_VERSION_MINOR, GW_VERSION_PATCH);
}