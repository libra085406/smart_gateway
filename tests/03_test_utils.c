#include "../thirdparty/log/log.h"
#include "../src/base/utils.h"

int main(void)
{
    int64_t time = utils_get_time_ms();
    log_debug("time: %" PRId64, time);

    return 0;
}