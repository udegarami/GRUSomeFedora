/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Focus detection pixels of the s5k3l6 in its 4160x3120 mode, found by comparing flat raw pictures */
#pragma once
#include <cstdint>
#include <utility>
#include <vector>
inline const std::vector<std::pair<uint8_t, uint8_t>> kFocusPixels3l6 = { { 8, 3 }, { 24, 3 }, { 36, 3 }, { 52, 3 }, { 8, 7 }, { 52, 7 }, { 20, 15 }, { 40, 15 }, { 4, 19 }, { 20, 19 }, { 40, 19 }, { 56, 19 }, { 4, 23 }, { 56, 23 }, { 4, 31 }, { 56, 31 }, { 4, 35 }, { 20, 35 }, { 40, 35 }, { 56, 35 }, { 20, 39 }, { 40, 39 }, { 8, 47 }, { 52, 47 }, { 8, 51 }, { 24, 51 }, { 36, 51 }, { 52, 51 }, { 24, 55 }, { 36, 55 }, { 24, 63 }, { 36, 63 } };
