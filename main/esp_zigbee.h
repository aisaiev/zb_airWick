#include "esp_zigbee_core.h"


/* Zigbee configuration */
#define INSTALLCODE_POLICY_ENABLE       false                                /* enable the install code policy for security */
#define ED_AGING_TIMEOUT                ESP_ZB_ED_AGING_TIMEOUT_64MIN        /* aging timeout of device */
#define ED_KEEP_ALIVE                   7500                                 /* 3000 millisecond */

/* Poll intervals. After joining and after every boot, poll the parent often for a while
 * so the coordinator's interview (descriptor requests, reads) reaches the device before
 * its indirect message timeout, then fall back to the battery-friendly long poll. */
#define LONG_POLL_INTERVAL_MS           7500
#define FAST_POLL_INTERVAL_MS           1000
#define FAST_POLL_DURATION_MS           120000

/* After a failed (re)join: check the real network state after REJOIN_CHECK_DELAY_MS; if
 * still off the network, restart the chip after a delay that doubles on each consecutive
 * failed restart, between these bounds. */
#define REJOIN_CHECK_DELAY_MS           15000
#define RESTART_DELAY_MIN_MS            60000
#define RESTART_DELAY_MAX_MS            (30 * 60 * 1000)



#define ESP_ZB_PRIMARY_CHANNEL_MASK     ESP_ZB_TRANSCEIVER_ALL_CHANNELS_MASK /* Zigbee primary channel mask use in the example */


/*!< The Zigbee zed device configuration */
#define ESP_ZB_ZED_CONFIG()                                         \
    {                                                               \
        .esp_zb_role = ESP_ZB_DEVICE_TYPE_ED,                       \
        .install_code_policy = INSTALLCODE_POLICY_ENABLE,           \
        .nwk_cfg.zed_cfg = {                                        \
            .ed_timeout = ED_AGING_TIMEOUT,                         \
            .keep_alive = ED_KEEP_ALIVE,                            \
        },                                                          \
    }

#define ESP_ZB_DEFAULT_RADIO_CONFIG()                           \
    {                                                           \
        .radio_mode = ZB_RADIO_MODE_NATIVE,                     \
    }

#define ESP_ZB_DEFAULT_HOST_CONFIG()                            \
    {                                                           \
        .host_connection_mode = ZB_HOST_CONNECTION_MODE_NONE,   \
    }

bool ZbGetStatus(void);
void ZbSetup(void);