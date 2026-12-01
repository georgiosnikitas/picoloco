#pragma once

// Host stand-in for the Pico SDK header, backed by tests/fakes/fake_flash.hpp.

#include <cstdint>

// The pico_error_codes values the tests use.
enum {
  PICO_OK = 0,
  PICO_ERROR_TIMEOUT = -2,
  PICO_ERROR_NOT_PERMITTED = -4,
};

int flash_safe_execute(void (*func)(void*), void* param, std::uint32_t enter_exit_timeout_ms);
