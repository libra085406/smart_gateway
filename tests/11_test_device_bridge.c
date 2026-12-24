#include "../src/gateway/device_bridge.h"
#include <unistd.h>

int main(void)
{
    Device_t *device = device_bridge_init("./gateway_serial");
    if (!device)
    {
        return -1;
    }

    device_bridge_start();

    sleep(100);

    device_bridge_close();
    return 0;
}