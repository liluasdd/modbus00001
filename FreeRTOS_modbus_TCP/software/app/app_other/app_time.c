#include "app_time.h"

extern u8 R_Flash_WB;

void app_time(void)
{
    if (R_Flash_WB)
        R_Flash_WB--;
}
