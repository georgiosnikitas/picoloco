#pragma once

// Host stand-in for the Pico SDK header: functions stay where the compiler
// places them.
#define __not_in_flash_func(func_name) func_name
