#include "../src/ota/ota_manager.h"
#include "../thirdparty/log/log.h"
#include "../src/config.h"

int main(int argc, char const *argv[])
{
    ota_manager_print_version();

    ota_manager_check_once();
    
    return 0;
}
