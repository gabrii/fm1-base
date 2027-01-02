/* SPDX-License-Identifier: MPL-2.0 */
/* tests/sysex_app over Bluetooth too (fm1.toml ble_sysex): its commands, and 7 later: the same frame back at the next
 * frame of the screen, over the link it came on (plat_sysex_ble, plat_sysex_to_ble); expect ble: where the last frame
 * came from (1 Bluetooth) */
#pragma once
#define APP_BLE_STORE                    /* (no object of the platform's: nothing kept) */
#include "../sysex_app/app.h"
