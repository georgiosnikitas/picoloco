#pragma once

// Host stand-in for the Pico SDK header: the constants the flash config store
// uses, with flash_range_* and XIP reads backed by tests/fakes/fake_flash.hpp.

#include <cstddef>
#include <cstdint>

#include "fakes/fake_flash.hpp"

#define FLASH_PAGE_SIZE (1u << 8)
#define FLASH_SECTOR_SIZE (1u << 12)
#define PICO_FLASH_SIZE_BYTES (4u * 1024u * 1024u)
#define XIP_BASE (::picoloco::tests::fake_flash().xip_base())

void flash_range_erase(std::uint32_t flash_offs, std::size_t count);
void flash_range_program(std::uint32_t flash_offs, const std::uint8_t* data, std::size_t count);
