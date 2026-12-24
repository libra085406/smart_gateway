#include "../src/config.h"
#include "../src/gateway/device_bridge.h"
#include "../src/comm/ble_mesh.h"
#include <unistd.h>

int main(int argc, char *argv[])
{
    const char *dev_path = (argc > 1) ? argv[1] : GW_DEVICE_FILE;
    Device_t *device = device_bridge_init(dev_path);
    if (!device)
    {
        return -1;
    }

    ble_mesh_init(device);
    device_bridge_start();

    sleep(100);

    device_bridge_close();
    return 0;
}