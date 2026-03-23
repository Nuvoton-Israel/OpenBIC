#include "plat_vw_gpio.h"
#include "plat_isr.h"

vw_gpio plat_vw_gpio_cfg[] = {
	/* 0~63: VWGPSM */
	{ 12, VW_GPIO_ENABLE, VW_GPIO_OUTPUT, VW_GPIO_UNKNOWN, NULL },
	/* 64~127: VWGPMS */
	{ 127, VW_GPIO_ENABLE, VW_GPIO_INPUT, VW_GPIO_HIGH, ISR_POST_COMPLETE },
};

bool pal_load_vw_gpio_config(void)
{
	vw_gpio_init(plat_vw_gpio_cfg, ARRAY_SIZE(plat_vw_gpio_cfg));
	return true;
};
